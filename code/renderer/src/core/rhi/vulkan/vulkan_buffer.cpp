#include <rhi/vulkan/vulkan_buffer.h>
#include <core/device.h>
#include <cstring>
#include <cassert>

namespace rhi {
namespace vulkan {

VkBufferUsageFlags VulkanBuffer::buffer_usage_to_vk(BufferUsageFlags usage) {
    VkBufferUsageFlags vk_usage = 0;

    if (usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::VertexBuffer))
        vk_usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::IndexBuffer))
        vk_usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::UniformBuffer))
        vk_usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::StorageBuffer))
        vk_usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::IndirectBuffer))
        vk_usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if (usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::CopySrc))
        vk_usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::CopyDst))
        vk_usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;

    return vk_usage;
}

VulkanBuffer::VulkanBuffer(std::shared_ptr<zr::RenderContext> context,
                           const BufferCreateInfo& create_info)
    : _context(context) {
    _create_info = create_info;
    _usage_flags = create_info.usage;
    _is_valid = true;

    const bool static_flag =
        (create_info.usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::Static)) != 0;
    const bool dynamic_flag =
        (create_info.usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::Dynamic)) != 0;
    const bool uniform_flag =
        (create_info.usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::UniformBuffer)) != 0;
    const bool host_flag =
        (create_info.usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::HostVisible)) != 0;
    _readback =
        (create_info.usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::Readback)) != 0;
    _staging =
        (create_info.usage & static_cast<BufferUsageFlags>(BufferUsageFlagBit::Staging)) != 0;

    // Static buffers without explicit dynamic/host hints live in device-local
    // memory and are populated through the upload manager. Legacy buffers
    // without a Static hint retain the old mapped-memory behavior.
    _host_visible = dynamic_flag || uniform_flag || host_flag ||
                    _readback || _staging || !static_flag;

    VkBufferUsageFlags vk_usage = buffer_usage_to_vk(create_info.usage);
    if (!_host_visible) {
        vk_usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    }
    if (_readback) {
        vk_usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    }
    if (_staging) {
        vk_usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    }
    _vk_usage = vk_usage;

    create_handles(create_info.size, vk_usage);
}

VulkanBuffer::~VulkanBuffer() {
    if (!_context || !_context->get_device()) {
        _vk_buffers.clear();
        _vma_alloc = VK_NULL_HANDLE;
        return;
    }
    if (_mapped) {
        unmap();
    }
    const VmaAllocator allocator = _context->get_device()->get_vma_allocator();
    auto buffers = std::move(_vk_buffers);
    _vk_buffers.clear();
    const VmaAllocation allocation = _vma_alloc;
    _vma_alloc = VK_NULL_HANDLE;
    _context->defer_release([allocator, buffers = std::move(buffers), allocation]() {
        if (buffers.empty()) {
            if (allocation != VK_NULL_HANDLE) {
                // Allocation without a buffer handle should not happen, but
                // free what we can defensively.
                vmaFreeMemory(allocator, allocation);
            }
            return;
        }
        for (VkBuffer buffer : buffers) {
            if (buffer != VK_NULL_HANDLE || allocation != VK_NULL_HANDLE) {
                vmaDestroyBuffer(allocator, buffer, allocation);
            }
        }
    });
}

VkBuffer VulkanBuffer::get() const {
    return _vk_buffers.empty() ? VK_NULL_HANDLE : _vk_buffers[0];
}

void VulkanBuffer::create_handles(VkDeviceSize size, VkBufferUsageFlags usage) {
    auto device = _context->get_device();
    const VkDevice vk_device = device->get_device();
    const VmaAllocator allocator = device->get_vma_allocator();

    std::vector<uint32_t> queue_family_indices;
    bool concurrent = false;
    if (device->has_dedicated_transfer_queue() &&
        (usage & (VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)) != 0) {
        queue_family_indices.push_back(device->get_graphic_queue_family_idx());
        queue_family_indices.push_back(device->get_transfer_queue_family_idx());
        concurrent = true;
    }

    VkBufferCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    ci.usage = usage;
    ci.size = size > 0 ? size : 1;
    ci.sharingMode = concurrent ? VK_SHARING_MODE_CONCURRENT : VK_SHARING_MODE_EXCLUSIVE;
    ci.queueFamilyIndexCount = concurrent
        ? static_cast<uint32_t>(queue_family_indices.size()) : 0;
    ci.pQueueFamilyIndices = concurrent ? queue_family_indices.data() : nullptr;

    VmaAllocationCreateInfo alloc_ci{};
    alloc_ci.usage = _host_visible ? VMA_MEMORY_USAGE_AUTO
                                   : VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (_host_visible) {
        if (_readback) {
            alloc_ci.flags |= VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
        } else {
            alloc_ci.flags |= VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        }
    }

    VkBuffer vk_buf = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VmaAllocationInfo allocation_info{};
    VkResult ret = vmaCreateBuffer(allocator, &ci, &alloc_ci,
                                   &vk_buf, &allocation, &allocation_info);
    if (ret != VK_SUCCESS) {
        _is_valid = false;
        return;
    }
    _vk_buffers.emplace_back(vk_buf);
    _vma_alloc = allocation;
    _size = size;
    (void)vk_device;
}

bool VulkanBuffer::map() {
    if (_mapped) {
        return true;
    }
    if (!_host_visible || !_vma_alloc || !_context || !_context->get_device()) {
        return false;
    }
    auto device = _context->get_device();
    VkResult ret = vmaMapMemory(device->get_vma_allocator(), _vma_alloc, &_mapped_addr);
    if (ret == VK_SUCCESS) {
        _mapped = true;
    }
    return ret == VK_SUCCESS;
}

void VulkanBuffer::unmap() {
    if (!_mapped) {
        return;
    }
    if (_context && _context->get_device() && _vma_alloc) {
        vmaUnmapMemory(_context->get_device()->get_vma_allocator(), _vma_alloc);
    }
    _mapped = false;
    _mapped_addr = nullptr;
}

void VulkanBuffer::flush_range(size_t offset, size_t size) {
    if (!_context || !_context->get_device() || !_vma_alloc || size == 0) {
        return;
    }
    vmaFlushAllocation(_context->get_device()->get_vma_allocator(), _vma_alloc,
                       offset, size);
}

void VulkanBuffer::update(const uint8_t* data, size_t size, size_t offset, bool do_unmap) {
    if (!data || size == 0 || !_host_visible) {
        return;
    }
    if (!map()) {
        return;
    }
    const size_t copy_size = (offset + size <= static_cast<size_t>(_size))
        ? size : (offset < static_cast<size_t>(_size) ? static_cast<size_t>(_size) - offset : 0);
    if (copy_size == 0) {
        if (do_unmap) {
            unmap();
        }
        return;
    }
    memcpy(static_cast<char*>(_mapped_addr) + offset, data, copy_size);
    flush_range(offset, copy_size);
    if (do_unmap) {
        unmap();
    }
}

} // namespace vulkan
} // namespace rhi
