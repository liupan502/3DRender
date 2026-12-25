#include <rhi/vulkan/vulkan_upload_manager.h>

#include <core/command_buffer.h>
#include <core/device.h>
#include <core/vk_common.h>
#include <rhi/vulkan/vulkan_buffer.h>
#include <rhi/vulkan/vulkan_texture.h>

#include <algorithm>
#include <cstring>

namespace rhi {
namespace vulkan {

VulkanUploadManager::VulkanUploadManager(std::shared_ptr<zr::RenderContext> context)
    : _context(std::move(context)) {}

VulkanUploadManager::~VulkanUploadManager() {
    destroy();
}

bool VulkanUploadManager::has_dedicated_transfer_queue() const {
    return _has_dedicated_transfer;
}

bool VulkanUploadManager::init() {
    if (_initialized) {
        return true;
    }
    if (!_context || !_context->get_device()) {
        return false;
    }
    auto device = _context->get_device();
    const VkDevice vk_device = device->get_device();
    _has_dedicated_transfer = device->has_dedicated_transfer_queue();

    VkCommandPoolCreateInfo pool_ci{};
    pool_ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_ci.queueFamilyIndex = device->get_graphic_queue_family_idx();
    if (vkCreateCommandPool(vk_device, &pool_ci, nullptr, &_graphics_pool) != VK_SUCCESS) {
        return false;
    }
    if (_has_dedicated_transfer &&
        device->get_transfer_queue_family_idx() != device->get_graphic_queue_family_idx()) {
        pool_ci.queueFamilyIndex = device->get_transfer_queue_family_idx();
        if (vkCreateCommandPool(vk_device, &pool_ci, nullptr, &_transfer_pool) != VK_SUCCESS) {
            vkDestroyCommandPool(vk_device, _graphics_pool, nullptr);
            _graphics_pool = VK_NULL_HANDLE;
            return false;
        }
    } else {
        _has_dedicated_transfer = false;
    }

    _sync_cmd = allocate_command_buffer(_graphics_pool);
    if (_sync_cmd == VK_NULL_HANDLE) {
        destroy();
        return false;
    }

    VkFenceCreateInfo fence_ci{};
    fence_ci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (vkCreateFence(vk_device, &fence_ci, nullptr, &_sync_fence) != VK_SUCCESS ||
        vkCreateFence(vk_device, &fence_ci, nullptr, &_wait_fence) != VK_SUCCESS) {
        destroy();
        return false;
    }

    _frame_states.resize(kMaxFramesInFlight);
    _initialized = true;
    return true;
}

void VulkanUploadManager::destroy() {
    if (!_initialized && _graphics_pool == VK_NULL_HANDLE) {
        return;
    }
    _pending.clear();
    if (!_context || !_context->get_device()) {
        _initialized = false;
        return;
    }
    auto device = _context->get_device();
    const VkDevice vk_device = device->get_device();

    for (auto& state : _frame_states) {
        for (auto& batch : state.batches) {
            if (batch.semaphore != VK_NULL_HANDLE) {
                vkDestroySemaphore(vk_device, batch.semaphore, nullptr);
                batch.semaphore = VK_NULL_HANDLE;
            }
        }
        state.batches.clear();
        state.batches_used = 0;
        destroy_staging_ring(state.staging, false);
    }
    _frame_states.clear();
    destroy_staging_ring(_standalone_staging, false);

    if (_sync_fence != VK_NULL_HANDLE) {
        vkDestroyFence(vk_device, _sync_fence, nullptr);
        _sync_fence = VK_NULL_HANDLE;
    }
    if (_wait_fence != VK_NULL_HANDLE) {
        vkDestroyFence(vk_device, _wait_fence, nullptr);
        _wait_fence = VK_NULL_HANDLE;
    }
    if (_transfer_pool != VK_NULL_HANDLE && _transfer_pool != _graphics_pool) {
        vkDestroyCommandPool(vk_device, _transfer_pool, nullptr);
    }
    _transfer_pool = VK_NULL_HANDLE;
    if (_graphics_pool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(vk_device, _graphics_pool, nullptr);
    }
    _graphics_pool = VK_NULL_HANDLE;
    _sync_cmd = VK_NULL_HANDLE;
    _initialized = false;
    _active_frame = false;
}

bool VulkanUploadManager::create_staging_ring(VkDeviceSize capacity, StagingRing& out) {
    auto device = _context->get_device();
    const VkDevice vk_device = device->get_device();
    const VmaAllocator allocator = device->get_vma_allocator();

    VkBufferCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    ci.size = capacity;
    ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.queueFamilyIndexCount = 0;
    ci.pQueueFamilyIndices = nullptr;

    std::vector<uint32_t> queue_family_indices;
    if (_has_dedicated_transfer) {
        queue_family_indices.push_back(device->get_graphic_queue_family_idx());
        queue_family_indices.push_back(device->get_transfer_queue_family_idx());
        ci.sharingMode = VK_SHARING_MODE_CONCURRENT;
        ci.queueFamilyIndexCount = static_cast<uint32_t>(queue_family_indices.size());
        ci.pQueueFamilyIndices = queue_family_indices.data();
    }

    VmaAllocationCreateInfo alloc_ci{};
    alloc_ci.usage = VMA_MEMORY_USAGE_AUTO;
    alloc_ci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                     VMA_ALLOCATION_CREATE_MAPPED_BIT;

    VmaAllocationInfo allocation_info{};
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkResult ret = vmaCreateBuffer(allocator, &ci, &alloc_ci,
                                   &buffer, &allocation, &allocation_info);
    if (ret != VK_SUCCESS) {
        (void)vk_device;
        return false;
    }
    out.buffer = buffer;
    out.allocation = allocation;
    out.mapped = static_cast<uint8_t*>(allocation_info.pMappedData);
    out.capacity = capacity;
    out.used = 0;
    return out.mapped != nullptr;
}

void VulkanUploadManager::destroy_staging_ring(StagingRing& ring, bool defer) {
    if (ring.buffer == VK_NULL_HANDLE && ring.allocation == VK_NULL_HANDLE) {
        ring = StagingRing{};
        return;
    }
    if (!_context || !_context->get_device()) {
        ring = StagingRing{};
        return;
    }
    const VmaAllocator allocator = _context->get_device()->get_vma_allocator();
    const VkBuffer buffer = ring.buffer;
    const VmaAllocation allocation = ring.allocation;
    ring = StagingRing{};
    if (defer) {
        _context->defer_release([allocator, buffer, allocation]() {
            if (buffer != VK_NULL_HANDLE || allocation != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator, buffer, allocation);
            }
        });
    } else {
        if (buffer != VK_NULL_HANDLE || allocation != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator, buffer, allocation);
        }
    }
}

bool VulkanUploadManager::copy_to_staging(StagingRing& ring, const void* data,
                                          VkDeviceSize size, bool defer_old,
                                          VkBuffer& out_buffer, VkDeviceSize& out_offset) {
    if (!data || size == 0 || !_context || !_context->get_device()) {
        return false;
    }
    VkDeviceSize offset = (ring.used + kStagingAlignment - 1) &
                          ~(kStagingAlignment - 1);
    if (ring.buffer == VK_NULL_HANDLE || offset + size > ring.capacity) {
        VkDeviceSize new_capacity = std::max<VkDeviceSize>(kInitialStagingBytes,
                                                            ring.capacity * 2);
        if (new_capacity < size) {
            new_capacity = size;
        }
        StagingRing next;
        if (!create_staging_ring(new_capacity, next)) {
            destroy_staging_ring(next, false);
            return false;
        }
        destroy_staging_ring(ring, defer_old);
        ring = next;
        offset = 0;
        ++_staging_growth_count;
    }
    std::memcpy(ring.mapped + offset, data, static_cast<size_t>(size));
    const VmaAllocator allocator = _context->get_device()->get_vma_allocator();
    vmaFlushAllocation(allocator, ring.allocation, offset, size);
    ring.used = offset + size;
    out_buffer = ring.buffer;
    out_offset = offset;
    return true;
}

VkCommandBuffer VulkanUploadManager::allocate_command_buffer(VkCommandPool pool) {
    if (pool == VK_NULL_HANDLE || !_context || !_context->get_device()) {
        return VK_NULL_HANDLE;
    }
    const VkDevice vk_device = _context->get_device()->get_device();
    VkCommandBufferAllocateInfo alloc_info{};
    alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc_info.commandPool = pool;
    alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc_info.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(vk_device, &alloc_info, &cmd) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return cmd;
}

VulkanUploadManager::UploadBatch& VulkanUploadManager::acquire_transfer_batch(uint32_t slot) {
    auto& state = _frame_states[slot];
    if (state.batches_used >= state.batches.size()) {
        UploadBatch batch;
        batch.cmd = allocate_command_buffer(_transfer_pool);
        if (batch.cmd != VK_NULL_HANDLE) {
            VkSemaphoreCreateInfo sem_ci{};
            sem_ci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            vkCreateSemaphore(_context->get_device()->get_device(), &sem_ci,
                              nullptr, &batch.semaphore);
        }
        state.batches.push_back(batch);
    }
    return state.batches[state.batches_used++];
}

bool VulkanUploadManager::all_transfer_safe() const {
    for (const auto& record : _pending) {
        if (!record.transfer_safe) {
            return false;
        }
    }
    return true;
}

void VulkanUploadManager::record_pending(VkCommandBuffer cmd_buf, bool transfer_only) {
    bool has_buffer_upload = false;
    bool recorded_buffer_copy = false;
    for (const auto& record : _pending) {
        if (record.kind == PendingUpload::Kind::Buffer) {
            auto vk_buf = std::static_pointer_cast<VulkanBuffer>(record.buffer);
            if (!vk_buf || !vk_buf->is_valid() || vk_buf->get() == VK_NULL_HANDLE) {
                continue;
            }
            if (!recorded_buffer_copy && !transfer_only) {
                // Graphics fallback may overwrite a buffer referenced by an
                // earlier submission; order all prior accesses before the copy.
                VkMemoryBarrier leading{};
                leading.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                leading.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT |
                                        VK_ACCESS_MEMORY_WRITE_BIT;
                leading.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd_buf, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                     1, &leading, 0, nullptr, 0, nullptr);
            } else if (recorded_buffer_copy) {
                // Back-to-back copies into the same buffer/region must be
                // ordered (last upload wins) instead of racing as WAW.
                VkMemoryBarrier waw{};
                waw.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                waw.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                waw.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd_buf, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                     1, &waw, 0, nullptr, 0, nullptr);
            }
            VkBufferCopy region{};
            region.srcOffset = record.staging_offset;
            region.dstOffset = record.dst_offset;
            region.size = record.size;
            vkCmdCopyBuffer(cmd_buf, record.staging_buffer, vk_buf->get(), 1, &region);
            recorded_buffer_copy = true;
            has_buffer_upload = true;
        } else {
            auto vk_tex = std::static_pointer_cast<VulkanTexture>(record.texture);
            if (!vk_tex || vk_tex->get_image() == VK_NULL_HANDLE) {
                continue;
            }
            vk_tex->record_upload(cmd_buf, record.staging_buffer, record.staging_offset,
                                  record.base_layer, record.mip_level,
                                  record.generate_mipmap, transfer_only);
        }
    }

    if (has_buffer_upload) {
        VkMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        VkPipelineStageFlags src_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkPipelineStageFlags dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        if (transfer_only) {
            barrier.dstAccessMask = 0;
        } else {
            barrier.dstAccessMask =
                VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT |
                VK_ACCESS_INDEX_READ_BIT |
                VK_ACCESS_UNIFORM_READ_BIT |
                VK_ACCESS_SHADER_READ_BIT |
                VK_ACCESS_TRANSFER_READ_BIT |
                VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
            dst_stage =
                VK_PIPELINE_STAGE_VERTEX_INPUT_BIT |
                VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                VK_PIPELINE_STAGE_TRANSFER_BIT |
                VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
        }
        vkCmdPipelineBarrier(cmd_buf, src_stage, dst_stage, 0,
                             1, &barrier, 0, nullptr, 0, nullptr);
    }
}

void VulkanUploadManager::submit_transfer_batch(uint32_t slot, bool wait) {
    if (!_context || !_context->get_device() || _transfer_pool == VK_NULL_HANDLE) {
        return;
    }
    auto device = _context->get_device();
    const VkDevice vk_device = device->get_device();
    UploadBatch& batch = acquire_transfer_batch(slot);
    if (batch.cmd == VK_NULL_HANDLE || batch.semaphore == VK_NULL_HANDLE) {
        return;
    }

    vkResetCommandBuffer(batch.cmd, 0);
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(batch.cmd, &begin_info);
    record_pending(batch.cmd, true);
    vkEndCommandBuffer(batch.cmd);

    VkSubmitInfo submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &batch.cmd;
    submit_info.signalSemaphoreCount = 1;
    submit_info.pSignalSemaphores = &batch.semaphore;
    VkPipelineStageFlags dummy_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    submit_info.pWaitDstStageMask = &dummy_stage;

    VkFence fence = VK_NULL_HANDLE;
    if (wait) {
        vkResetFences(vk_device, 1, &_wait_fence);
        fence = _wait_fence;
    }
    VkResult result = vkQueueSubmit(device->get_transfer_queue()->get(),
                                    1, &submit_info, fence);
    if (result != VK_SUCCESS) {
        return;
    }
    if (wait) {
        vkWaitForFences(vk_device, 1, &_wait_fence, VK_TRUE, UINT64_MAX);
    }
    batch.submitted = true;
    ++_transfer_batch_count;
}

void VulkanUploadManager::submit_sync_graphics() {
    if (!_context || !_context->get_device() || _sync_cmd == VK_NULL_HANDLE) {
        return;
    }
    auto device = _context->get_device();
    const VkDevice vk_device = device->get_device();
    vkResetCommandBuffer(_sync_cmd, 0);
    VkCommandBufferBeginInfo begin_info{};
    begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(_sync_cmd, &begin_info);
    record_pending(_sync_cmd, false);
    vkEndCommandBuffer(_sync_cmd);

    vkResetFences(vk_device, 1, &_sync_fence);
    VkSubmitInfo submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &_sync_cmd;
    VkPipelineStageFlags dummy_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    submit_info.pWaitDstStageMask = &dummy_stage;
    if (vkQueueSubmit(device->get_cmd_queue()->get(), 1, &submit_info, _sync_fence) == VK_SUCCESS) {
        vkWaitForFences(vk_device, 1, &_sync_fence, VK_TRUE, UINT64_MAX);
    }
}

void VulkanUploadManager::queue_buffer_upload(const rhi::BufferRef& buffer, const void* data,
                                              uint32_t len, uint32_t offset) {
    if (!buffer || !data || len == 0) {
        return;
    }
    auto vk_buf = std::static_pointer_cast<VulkanBuffer>(buffer);
    if (!vk_buf || !vk_buf->is_valid()) {
        return;
    }
    if (vk_buf->is_host_visible()) {
        vk_buf->update(static_cast<const uint8_t*>(data), len, offset);
        return;
    }
    if (!_initialized) {
        return;
    }
    StagingRing& ring = _active_frame ? _frame_states[_active_slot].staging
                                      : _standalone_staging;
    VkBuffer staging_buffer = VK_NULL_HANDLE;
    VkDeviceSize staging_offset = 0;
    if (!copy_to_staging(ring, data, len, _active_frame,
                         staging_buffer, staging_offset)) {
        return;
    }

    PendingUpload record;
    record.kind = PendingUpload::Kind::Buffer;
    record.buffer = buffer;
    record.staging_buffer = staging_buffer;
    record.staging_offset = staging_offset;
    record.dst_offset = offset;
    record.size = len;
    const uint64_t last_serial = vk_buf->get_last_upload_serial();
    const bool first_in_flight_upload =
        last_serial == 0 || last_serial == _frame_serial;
    record.transfer_safe = _active_frame && first_in_flight_upload;
    vk_buf->set_last_upload_serial(_active_frame ? _frame_serial : kSyncUploadSerial);
    _pending.push_back(std::move(record));

    if (!_active_frame) {
        flush_uploads(false);
    }
}

void VulkanUploadManager::queue_texture_upload(const rhi::TextureRef& texture, const void* data,
                                               uint32_t len, uint8_t base_layer,
                                               uint8_t mip_level, bool generate_mipmap) {
    if (!texture || !data || len == 0) {
        return;
    }
    auto vk_tex = std::static_pointer_cast<VulkanTexture>(texture);
    if (!vk_tex || vk_tex->get_image() == VK_NULL_HANDLE) {
        return;
    }
    if (!_initialized) {
        return;
    }
    StagingRing& ring = _active_frame ? _frame_states[_active_slot].staging
                                      : _standalone_staging;
    VkBuffer staging_buffer = VK_NULL_HANDLE;
    VkDeviceSize staging_offset = 0;
    if (!copy_to_staging(ring, data, len, _active_frame,
                         staging_buffer, staging_offset)) {
        return;
    }

    PendingUpload record;
    record.kind = PendingUpload::Kind::Texture;
    record.texture = texture;
    record.staging_buffer = staging_buffer;
    record.staging_offset = staging_offset;
    record.base_layer = base_layer;
    record.mip_level = mip_level;
    record.generate_mipmap = generate_mipmap;
    const bool requires_graphics = generate_mipmap &&
        static_cast<int>(vk_tex->get_mip_num()) > static_cast<int>(mip_level) + 1;
    const uint64_t last_serial = vk_tex->get_last_upload_serial();
    const bool first_in_flight_upload =
        last_serial == 0 || last_serial == _frame_serial;
    record.transfer_safe = _active_frame && !requires_graphics &&
                           first_in_flight_upload;
    vk_tex->set_last_upload_serial(_active_frame ? _frame_serial : kSyncUploadSerial);
    _pending.push_back(std::move(record));

    if (!_active_frame) {
        flush_uploads(false);
    }
}

void VulkanUploadManager::flush_uploads(bool wait) {
    if (!_initialized || _pending.empty()) {
        return;
    }
    const uint64_t record_count = static_cast<uint64_t>(_pending.size());
    const bool can_transfer = _has_dedicated_transfer && _active_frame &&
        _frame_cmd_buf != VK_NULL_HANDLE && all_transfer_safe();

    if (can_transfer) {
        submit_transfer_batch(_active_slot, wait);
    } else if (_active_frame && _frame_cmd_buf != VK_NULL_HANDLE && !wait) {
        record_pending(_frame_cmd_buf, false);
        ++_graphics_fallback_count;
    } else {
        submit_sync_graphics();
        ++_graphics_fallback_count;
    }
    _total_records += record_count;
    _pending.clear();
}

void VulkanUploadManager::begin_frame(uint32_t slot, VkCommandBuffer frame_cmd_buf) {
    ++_frame_serial;
    _active_frame = true;
    _active_slot = slot;
    _frame_cmd_buf = frame_cmd_buf;
    if (slot < _frame_states.size()) {
        _frame_states[slot].staging.used = 0;
        _frame_states[slot].batches_used = 0;
    }
}

void VulkanUploadManager::end_frame(uint32_t slot) {
    (void)slot;
    _active_frame = false;
    _active_slot = 0;
    _frame_cmd_buf = VK_NULL_HANDLE;
}

void VulkanUploadManager::frame_wait_semaphores(uint32_t slot,
                                                 std::vector<VkSemaphore>& out) const {
    if (slot >= _frame_states.size()) {
        return;
    }
    const auto& state = _frame_states[slot];
    const uint32_t count = std::min<uint32_t>(state.batches_used,
                                              static_cast<uint32_t>(state.batches.size()));
    for (uint32_t i = 0; i < count; ++i) {
        const auto& batch = state.batches[i];
        if (batch.submitted && batch.semaphore != VK_NULL_HANDLE) {
            out.push_back(batch.semaphore);
        }
    }
}

} // namespace vulkan
} // namespace rhi
