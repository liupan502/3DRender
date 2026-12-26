#include <rhi/vulkan/vulkan_rhi.h>
#include <rhi/vulkan/vulkan_buffer.h>
#include <rhi/vulkan/vulkan_texture.h>
#include <rhi/vulkan/vulkan_shader_module.h>
#include <rhi/vulkan/vulkan_pipeline.h>
#include <rhi/vulkan/vulkan_render_target.h>
#include <rhi/vulkan/vulkan_descriptor.h>
#include <rhi/vulkan/vulkan_upload_manager.h>
#include <core/pipeline_cache.h>
#include <utils/log.h>
#include <core/device.h>
#include <core/physical_device.h>
#include <core/vk_common.h>
#include <core/command_pool.h>
#include <core/command_buffer.h>
#include <core/swapchain.h>
#include <core/image.h>
#include <vector>
#include <algorithm>

#include <platform/platform.h>

namespace rhi {

namespace {

VkFormat color_format_to_vk(ColorFormat fmt) {
    switch (fmt) {
        case ColorFormat::R8G8B8A8_UNORM:            return VK_FORMAT_R8G8B8A8_UNORM;
        case ColorFormat::R8G8B8A8_SRGB:             return VK_FORMAT_R8G8B8A8_SRGB;
        case ColorFormat::R8G8B8A8_SNORM:            return VK_FORMAT_R8G8B8A8_SNORM;
        case ColorFormat::R8G8B8A8_UINT:             return VK_FORMAT_R8G8B8A8_UINT;
        case ColorFormat::R8G8B8A8_SINT:             return VK_FORMAT_R8G8B8A8_SINT;
        case ColorFormat::R16G16B16A16_SFLOAT:       return VK_FORMAT_R16G16B16A16_SFLOAT;
        case ColorFormat::R32G32B32A32_SFLOAT:       return VK_FORMAT_R32G32B32A32_SFLOAT;
        case ColorFormat::R32G32_SFLOAT:             return VK_FORMAT_R32G32_SFLOAT;
        case ColorFormat::R32G32B32_SFLOAT:          return VK_FORMAT_R32G32B32_SFLOAT;
        case ColorFormat::R16G16_SFLOAT:             return VK_FORMAT_R16G16_SFLOAT;
        case ColorFormat::B10G11R11_UFLOAT_PACK32:   return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        case ColorFormat::D32_SFLOAT:                return VK_FORMAT_D32_SFLOAT;
        case ColorFormat::B8G8R8A8_SRGB:             return VK_FORMAT_B8G8R8A8_SRGB;
        case ColorFormat::R16G16B16A16_UINT:         return VK_FORMAT_R16G16B16A16_UINT;
        default:                                    return VK_FORMAT_UNDEFINED;
    }
}

ColorFormat vk_format_to_rhi_color(VkFormat fmt) {
    switch (fmt) {
        case VK_FORMAT_B8G8R8A8_SRGB: return ColorFormat::B8G8R8A8_SRGB;
        case VK_FORMAT_R8G8B8A8_SRGB: return ColorFormat::R8G8B8A8_SRGB;
        default:                      return ColorFormat::R8G8B8A8_SRGB;
    }
}

VkSampleCountFlagBits sample_count_to_vk(SampleCount sc) {
    switch (sc) {
        case SC_COUNT_1: return VK_SAMPLE_COUNT_1_BIT;
        case SC_COUNT_2: return VK_SAMPLE_COUNT_2_BIT;
        case SC_COUNT_4: return VK_SAMPLE_COUNT_4_BIT;
        case SC_COUNT_8: return VK_SAMPLE_COUNT_8_BIT;
        default:         return VK_SAMPLE_COUNT_1_BIT;
    }
}

VkAttachmentLoadOp load_op_to_vk(AttachmentLoadOp op) {
    switch (op) {
        case ALO_LOAD:      return VK_ATTACHMENT_LOAD_OP_LOAD;
        case ALO_CLEAR:     return VK_ATTACHMENT_LOAD_OP_CLEAR;
        case ALO_DONT_CARE: return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        default:            return VK_ATTACHMENT_LOAD_OP_LOAD;
    }
}

VkAttachmentStoreOp store_op_to_vk(AttachmentStoreOp op) {
    switch (op) {
        case ASO_STORE:     return VK_ATTACHMENT_STORE_OP_STORE;
        case ASO_DONT_CARE: return VK_ATTACHMENT_STORE_OP_DONT_CARE;
        default:            return VK_ATTACHMENT_STORE_OP_STORE;
    }
}

VkImageLayout texture_layout_to_vk(TextureLayout layout) {
    switch (layout) {
        case TextureLayout::ColorAttachment:        return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        case TextureLayout::DepthStencilAttachment: return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        case TextureLayout::ShaderReadOnly:         return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        case TextureLayout::TransferDst:            return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        case TextureLayout::TransferSrc:            return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        case TextureLayout::Present:                return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        default:                                    return VK_IMAGE_LAYOUT_UNDEFINED;
    }
}

TextureLayout default_final_layout(bool is_depth, bool is_swapchain) {
    if (is_swapchain) return TextureLayout::Present;
    if (is_depth) return TextureLayout::DepthStencilAttachment;
    return TextureLayout::ShaderReadOnly;
}

RenderPassKey::AttDesc make_attachment_key(const AttachmentInfo& info, bool is_depth,
                                           bool is_swapchain) {
    RenderPassKey::AttDesc desc;
    desc.fmt = info.fmt;
    desc.samples = info.samples;
    desc.load_op = info.load_op;
    desc.store_op = info.store_op;
    desc.initial_layout = info.initial_layout;
    desc.final_layout = info.final_layout != TextureLayout::Undefined
        ? info.final_layout : default_final_layout(is_depth, is_swapchain);
    return desc;
}

VkShaderStageFlags shader_stage_mask_to_vk(ShaderStageType stage) {
    const uint8_t mask = static_cast<uint8_t>(stage);
    VkShaderStageFlags flags = 0;
    if (mask & static_cast<uint8_t>(ShaderStageType::SST_VERTEX)) {
        flags |= VK_SHADER_STAGE_VERTEX_BIT;
    }
    if (mask & static_cast<uint8_t>(ShaderStageType::SST_FRAGMENT)) {
        flags |= VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    if (mask & static_cast<uint8_t>(ShaderStageType::SST_COMPUTE)) {
        flags |= VK_SHADER_STAGE_COMPUTE_BIT;
    }
    return flags != 0 ? flags : VK_SHADER_STAGE_ALL_GRAPHICS;
}

} // anonymous namespace

VulkanRHI::~VulkanRHI()
{
    destroy();
}

SwapchainInfo VulkanRHI::get_swapchain_info() const {
    SwapchainInfo info{};
    if (!_context || !_context->get_swapchain()) {
        return info;
    }
    auto swapchain = _context->get_swapchain();
    if (!swapchain->valid()) {
        return info;
    }
    auto extent = swapchain->get_display_size();
    info.width = extent.width;
    info.height = extent.height;
    info.image_count = static_cast<uint32_t>(swapchain->len());
    switch (swapchain->get_suitable_format()) {
        case VK_FORMAT_B8G8R8A8_SRGB:
            info.format = ColorFormat::B8G8R8A8_SRGB;
            break;
        case VK_FORMAT_R8G8B8A8_UNORM:
            info.format = ColorFormat::R8G8B8A8_UNORM;
            break;
        default:
            info.format = ColorFormat::R8G8B8A8_SRGB;
            break;
    }
    return info;
}

void VulkanRHI::wait_idle() {
    if (!_context || !_context->get_device()) {
        return;
    }
    vkDeviceWaitIdle(_context->get_device()->get_device());
}

void VulkanRHI::set_pipeline_cache_path(const std::string& path) {
    const bool initialized = _context && _context->get_device();
    if (initialized) {
        destroy_pipeline_cache();
    }
    _pipeline_cache_path = path;
    if (initialized) {
        create_pipeline_cache();
    }
}

void VulkanRHI::create_pipeline_cache() {
    if (!_context || !_context->get_device()) {
        return;
    }
    const VkDevice device = _context->get_device()->get_device();
    std::vector<uint8_t> initial_data;
    if (!_pipeline_cache_path.empty()) {
        std::string error;
        if (!zr::core::PipelineBlob::load(_pipeline_cache_path, initial_data, &error)) {
            if (error.find("not found") == std::string::npos) {
                LOGW("pipeline cache load skipped: %s", error.c_str());
            }
        }
    }

    VkPipelineCacheCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    ci.initialDataSize = initial_data.size();
    ci.pInitialData = initial_data.empty() ? nullptr : initial_data.data();

    VkResult result = vkCreatePipelineCache(device, &ci, nullptr, &_pipeline_cache);
    if (result != VK_SUCCESS && !initial_data.empty()) {
        // Corrupt or incompatible cache blob: start from an empty cache instead
        // of failing renderer initialization.
        ci.initialDataSize = 0;
        ci.pInitialData = nullptr;
        result = vkCreatePipelineCache(device, &ci, nullptr, &_pipeline_cache);
    }
    if (result != VK_SUCCESS) {
        _pipeline_cache = VK_NULL_HANDLE;
        LOGW("failed to create Vulkan pipeline cache: %d", static_cast<int>(result));
    }
}

void VulkanRHI::flush_pipeline_cache() {
    if (!_context || !_context->get_device() ||
        _pipeline_cache == VK_NULL_HANDLE || _pipeline_cache_path.empty()) {
        return;
    }
    const VkDevice device = _context->get_device()->get_device();
    size_t data_size = 0;
    VkResult result = vkGetPipelineCacheData(device, _pipeline_cache, &data_size, nullptr);
    if (result != VK_SUCCESS || data_size == 0) {
        return;
    }
    std::vector<uint8_t> data(data_size);
    result = vkGetPipelineCacheData(device, _pipeline_cache, &data_size, data.data());
    if (result != VK_SUCCESS || data_size == 0) {
        return;
    }
    std::string error;
    if (!zr::core::PipelineBlob::save(_pipeline_cache_path, data.data(), data_size, &error)) {
        LOGW("pipeline cache save failed: %s", error.c_str());
    }
}

void VulkanRHI::destroy_pipeline_cache() {
    if (_pipeline_cache != VK_NULL_HANDLE && _context && _context->get_device()) {
        flush_pipeline_cache();
        vkDestroyPipelineCache(_context->get_device()->get_device(), _pipeline_cache, nullptr);
    }
    _pipeline_cache = VK_NULL_HANDLE;
}

void VulkanRHI::create_frame_sync() {
    auto device = _context->get_device();
    const VkDevice vk_device = device->get_device();
    _frame_syncs.clear();
    _frame_syncs.resize(kMaxFramesInFlight);

    VkSemaphoreCreateInfo semaphore_ci{};
    semaphore_ci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fence_ci{};
    fence_ci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence_ci.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (auto& sync : _frame_syncs) {
        sync.cmd_buf = std::make_shared<zr::core::CommandBuffer>(device, device->get_cmd_pool());
        CALL_VK(vkCreateSemaphore(vk_device, &semaphore_ci, nullptr, &sync.image_available));
        CALL_VK(vkCreateFence(vk_device, &fence_ci, nullptr, &sync.in_flight));
    }
}

void VulkanRHI::destroy_frame_sync() {
    if (!_context || !_context->get_device()) {
        _frame_syncs.clear();
        return;
    }
    const VkDevice vk_device = _context->get_device()->get_device();
    _cmd_buf.reset();
    for (auto& sync : _frame_syncs) {
        sync.cmd_buf.reset();
        if (sync.image_available != VK_NULL_HANDLE) {
            vkDestroySemaphore(vk_device, sync.image_available, nullptr);
            sync.image_available = VK_NULL_HANDLE;
        }
        if (sync.in_flight != VK_NULL_HANDLE) {
            vkDestroyFence(vk_device, sync.in_flight, nullptr);
            sync.in_flight = VK_NULL_HANDLE;
        }
    }
    _frame_syncs.clear();
}

void VulkanRHI::create_render_finished_semaphores(uint32_t count) {
    destroy_render_finished_semaphores();
    if (!_context || !_context->get_device() || count == 0) {
        return;
    }
    const VkDevice vk_device = _context->get_device()->get_device();
    VkSemaphoreCreateInfo semaphore_ci{};
    semaphore_ci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    _render_finished_semaphores.resize(count, VK_NULL_HANDLE);
    for (auto& semaphore : _render_finished_semaphores) {
        CALL_VK(vkCreateSemaphore(vk_device, &semaphore_ci, nullptr, &semaphore));
    }
}

void VulkanRHI::destroy_render_finished_semaphores() {
    if (_context && _context->get_device()) {
        const VkDevice vk_device = _context->get_device()->get_device();
        for (auto& semaphore : _render_finished_semaphores) {
            if (semaphore != VK_NULL_HANDLE) {
                vkDestroySemaphore(vk_device, semaphore, nullptr);
            }
        }
    }
    _render_finished_semaphores.clear();
}

bool VulkanRHI::recreate_swapchain_internal() {
    if (!_context) {
        return false;
    }
    wait_idle();
    _context->flush_retired();
    // Destroy non-owning wrappers/views before the old swapchain is retired.
    _swapchain_textures.clear();
    if (!_context->recreate_swapchain({_desired_width, _desired_height})) {
        _swapchain_dirty = true;
        return false;
    }
    auto swapchain = _context->get_swapchain();
    create_render_finished_semaphores(static_cast<uint32_t>(swapchain->len()));
    ++_swapchain_generation;
    _desired_width = 0;
    _desired_height = 0;
    _swapchain_dirty = false;
    return true;
}

void VulkanRHI::request_swapchain_resize(uint32_t width, uint32_t height) {
    _desired_width = width;
    _desired_height = height;
    _swapchain_dirty = true;
}

bool VulkanRHI::begin_frame() {
    if (!_context || !_context->get_device() || _frame_syncs.empty()) {
        return false;
    }

    // Pending swapchain recreation is completed between frames. Skip this frame so
    // the owner can rebuild extent-dependent render graph resources first.
    if (_swapchain_dirty) {
        recreate_swapchain_internal();
        return false;
    }

    if (!_context->get_swapchain() || !_context->get_swapchain()->valid()) {
        _swapchain_dirty = true;
        return false;
    }

    const uint32_t slot = _frame_sequence % kMaxFramesInFlight;
    FrameSync& sync = _frame_syncs[slot];
    auto device = _context->get_device();
    const VkDevice vk_device = device->get_device();

    if (vkWaitForFences(vk_device, 1, &sync.in_flight, VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
        return false;
    }
    _context->set_retire_sequence(_frame_sequence);
    _context->collect_retired(_frame_sequence);

    uint32_t image_index = 0;
    for (;;) {
        VkResult acquire_result = _context->acquire_image(sync.image_available, &image_index);
        if (acquire_result == VK_SUCCESS) {
            break;
        }
        if (acquire_result == VK_SUBOPTIMAL_KHR) {
            _swapchain_dirty = true;
            break;
        }
        if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR) {
            // Let the renderer release graph resources attached to the old
            // swapchain before we recreate it on the next frame.
            _swapchain_dirty = true;
            return false;
        }
        return false;
    }

    _current_slot = slot;
    _current_image_index = image_index;
    _cmd_buf = sync.cmd_buf;
    _cmd_buf->reset();
    _cmd_buf->begin();
    if (_upload_manager) {
        _upload_manager->begin_frame(slot, _cmd_buf->get());
    }
    _frame_active = true;
    return true;
}

void VulkanRHI::end_frame() {
    if (!_frame_active || !_cmd_buf || !_context || !_context->get_device()) {
        return;
    }

    // Record/flush any uploads queued during the frame (for example lazily
    // created pass textures) before closing the graphics command buffer.
    if (_upload_manager) {
        _upload_manager->flush_uploads(false);
    }

    _cmd_buf->end();
    auto device = _context->get_device();
    const uint32_t slot = _current_slot;
    FrameSync& sync = _frame_syncs[slot];
    const VkDevice vk_device = device->get_device();
    CALL_VK(vkResetFences(vk_device, 1, &sync.in_flight));

    VkSemaphore signal_semaphore = VK_NULL_HANDLE;
    if (_current_image_index < _render_finished_semaphores.size()) {
        signal_semaphore = _render_finished_semaphores[_current_image_index];
    }

    std::vector<VkSemaphore> wait_semaphores;
    std::vector<VkPipelineStageFlags> wait_stages;
    wait_semaphores.push_back(sync.image_available);
    wait_stages.push_back(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    if (_upload_manager) {
        std::vector<VkSemaphore> upload_semaphores;
        _upload_manager->frame_wait_semaphores(slot, upload_semaphores);
        for (VkSemaphore semaphore : upload_semaphores) {
            wait_semaphores.push_back(semaphore);
            wait_stages.push_back(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        }
    }

    _context->submit(device->get_cmd_queue()->get(), _cmd_buf->get(),
                     wait_semaphores, wait_stages,
                     sync.in_flight, signal_semaphore);

    if (_upload_manager) {
        _upload_manager->end_frame(slot);
    }
    _frame_active = false;
    _cmd_buf = nullptr;
    ++_frame_sequence;
}

void VulkanRHI::present() {
    if (!_context || !_context->get_device() || !_context->get_swapchain() ||
        !_context->get_swapchain()->valid()) {
        return;
    }
    VkSemaphore wait_semaphore = VK_NULL_HANDLE;
    if (_current_image_index < _render_finished_semaphores.size()) {
        wait_semaphore = _render_finished_semaphores[_current_image_index];
    }
    VkResult result = _context->present(_context->get_queue()->get(),
                                        _current_image_index, wait_semaphore);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        _swapchain_dirty = true;
    }
}

void VulkanRHI::transition_texture(TextureRef texture,
                                   TextureLayout old_layout,
                                   TextureLayout new_layout) {
    if (!_frame_active || !_cmd_buf || !texture) {
        return;
    }
    auto vk_tex = std::static_pointer_cast<vulkan::VulkanTexture>(texture);

    VkPipelineStageFlags src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags dst_stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    switch (old_layout) {
        case TextureLayout::ColorAttachment:
            src_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            break;
        case TextureLayout::DepthStencilAttachment:
            src_stage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            break;
        case TextureLayout::ShaderReadOnly:
            src_stage = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            break;
        case TextureLayout::TransferDst:
        case TextureLayout::TransferSrc:
            src_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            break;
        default:
            // Swapchain present transitions must wait for image acquisition,
            // which is synchronized at COLOR_ATTACHMENT_OUTPUT by end_frame.
            src_stage = (new_layout == TextureLayout::Present)
                ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
            break;
    }
    switch (new_layout) {
        case TextureLayout::ColorAttachment:
            dst_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            break;
        case TextureLayout::DepthStencilAttachment:
            dst_stage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            break;
        case TextureLayout::ShaderReadOnly:
            dst_stage = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            break;
        case TextureLayout::TransferDst:
        case TextureLayout::TransferSrc:
            dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            break;
        default:
            dst_stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
            break;
    }

    vk_tex->set_layout(_cmd_buf->get(),
                       texture_layout_to_vk(old_layout),
                       texture_layout_to_vk(new_layout),
                       src_stage, dst_stage);
}

void VulkanRHI::init(const zr::platform::PlatformContext& context)
{
    _context = std::make_shared<zr::RenderContext>();
    _destroyed = false;
    _frame_active = false;
    _frame_sequence = 0;
    _current_slot = 0;
    _current_image_index = 0;
    _swapchain_generation = 1;
    _swapchain_textures.clear();
    _render_pass_cache.clear();
    _context->init(context);
    _image_cube_array_supported = false;
    if (_context->get_device() && _context->get_device()->get_gpu()) {
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(
            _context->get_device()->get_gpu()->get(), &features);
        _image_cube_array_supported = features.imageCubeArray == VK_TRUE;
    }
    create_frame_sync();
    create_pipeline_cache();
    _upload_manager = std::make_unique<vulkan::VulkanUploadManager>(_context);
    _upload_manager->init();
    auto swapchain = _context->get_swapchain();
    if (swapchain && swapchain->valid()) {
        create_render_finished_semaphores(static_cast<uint32_t>(swapchain->len()));
        _swapchain_dirty = false;
    } else {
        _swapchain_dirty = true;
    }
}

void VulkanRHI::destroy()
{
    if (_destroyed) {
        return;
    }
    if (_context && _context->get_device()) {
        vkDeviceWaitIdle(_context->get_device()->get_device());
        _context->flush_retired();
        destroy_pipeline_cache();
        if (_upload_manager) {
            _upload_manager->destroy();
            _upload_manager.reset();
        }
        destroy_render_finished_semaphores();
        destroy_frame_sync();
        const VkDevice device = _context->get_device()->get_device();
        for (auto& entry : _render_pass_cache) {
            if (entry.second != VK_NULL_HANDLE) {
                vkDestroyRenderPass(device, entry.second, nullptr);
            }
        }
    }
    _render_pass_cache.clear();
    _swapchain_textures.clear();
    _current_render_pass = VK_NULL_HANDLE;
    _context.reset();
    _destroyed = true;
}

BufferRef VulkanRHI::create_buffer(const BufferCreateInfo& info)
{
    return std::make_shared<vulkan::VulkanBuffer>(_context, info);
}

void VulkanRHI::update_buffer(BufferRef buf, void* data, uint32_t len, uint32_t offset)
{
    auto vk_buf = std::static_pointer_cast<vulkan::VulkanBuffer>(buf);
    if (!vk_buf) {
        return;
    }
    if (vk_buf->is_host_visible() || !_upload_manager) {
        vk_buf->update(static_cast<const uint8_t*>(data), len, offset);
        return;
    }
    _upload_manager->queue_buffer_upload(buf, data, len, offset);
    _upload_manager->flush_uploads(true);
}

void VulkanRHI::queue_update_buffer(BufferRef buf, const void* data,
                                    uint32_t len, uint32_t offset)
{
    if (!buf) {
        return;
    }
    if (_upload_manager) {
        _upload_manager->queue_buffer_upload(buf, data, len, offset);
        return;
    }
    auto vk_buf = std::static_pointer_cast<vulkan::VulkanBuffer>(buf);
    if (vk_buf && vk_buf->is_host_visible()) {
        vk_buf->update(static_cast<const uint8_t*>(data), len, offset);
    }
}

TextureRef VulkanRHI::create_texture(const TextureCreateInfo& info)
{
    return std::make_shared<vulkan::VulkanTexture>(_context, info);
}

TextureViewRef VulkanRHI::create_texture_view(const TextureViewCreateInfo& info)
{
    return std::make_shared<vulkan::VulkanTextureView>(_context, info);
}

void VulkanRHI::update_texture(TextureRef tex, void* data, uint32_t len, 
            uint32_t base_layer, uint32_t mip_level, bool generated_mip_map)
{
    if (!tex || !_upload_manager) {
        return;
    }
    _upload_manager->queue_texture_upload(tex, data, len, base_layer,
                                          mip_level, generated_mip_map);
    _upload_manager->flush_uploads(true);
}

void VulkanRHI::queue_update_texture(TextureRef tex, const void* data, uint32_t len,
            uint32_t base_layer, uint32_t mip_level, bool generated_mip_map)
{
    if (!tex || !_upload_manager) {
        return;
    }
    _upload_manager->queue_texture_upload(tex, data, len, base_layer,
                                          mip_level, generated_mip_map);
}

void VulkanRHI::flush_uploads(bool wait)
{
    if (_upload_manager) {
        _upload_manager->flush_uploads(wait);
    }
}

SampleStateRef VulkanRHI::create_sample_state(const SampleStateCreateInfo& info)
{
    return std::make_shared<vulkan::VulkanSampleState>(_context, info);
}

ShaderModuleRef VulkanRHI::create_shader_module(const ShaderModuleCreateInfo& info)
{
    return std::make_shared<vulkan::VulkanShaderModule>(_context, info);
}

GraphicsPipelineRef VulkanRHI::create_graphics_pipeline(const GraphicsPipelineCreateInfo& info) {
    return std::make_shared<vulkan::VulkanGraphicsPipeline>(_context, info);
}

RenderTargetRef VulkanRHI::create_render_target(const RenderTargetCreateInfo& info) {
    return std::make_shared<vulkan::VulkanRenderTarget>(
        _context, info, get_or_create_render_pass(info));
}

TextureRef VulkanRHI::get_swapchain_texture() {
    auto swapchain = _context->get_swapchain();
    if (!swapchain || !swapchain->valid()) {
        return nullptr;
    }
    auto& images = swapchain->get_display_images();
    if (_current_image_index >= images.size()) {
        return nullptr;
    }

    // Cache the wrapped texture per swapchain image index.
    if (_swapchain_textures.size() < images.size()) {
        _swapchain_textures.resize(images.size());
    }
    if (_swapchain_textures[_current_image_index]) {
        return _swapchain_textures[_current_image_index];
    }

    VkImage vk_image = *images[_current_image_index]->get();
    auto extent = swapchain->get_display_size();

    TextureCreateInfo ci;
    ci.width = static_cast<uint16_t>(extent.width);
    ci.height = static_cast<uint16_t>(extent.height);
    ci.depth = 1;
    ci.layer_num = 1;
    ci.mip_num = 1;
    ci.type = TextureType::Texture2D;
    ci.format = vk_format_to_rhi_color(swapchain->get_suitable_format());
    ci.flags = TextureCreateFlagBit::RenderTargetable | 0;

    auto tex = std::make_shared<vulkan::VulkanTexture>(_context, ci, vk_image);
    _swapchain_textures[_current_image_index] = tex;
    return tex;
}

DescriptorSetLayoutRef VulkanRHI::create_descriptor_set_layout(const DescriptorSetLayoutCreateInfo& ci) {
    auto device = _context->get_device();
    return std::make_shared<vulkan::VulkanDescriptorSetLayout>(device->get_device(), ci);
}

DescriptorSetRef VulkanRHI::create_descriptor_set(DescriptorSetLayoutRef layout) {
    auto vk_layout = std::static_pointer_cast<vulkan::VulkanDescriptorSetLayout>(layout);
    return std::make_shared<vulkan::VulkanDescriptorSet>(layout, vk_layout->allocate_set());
}

void VulkanRHI::update_desc_texture(DescriptorSetRef desc, SampleStateRef sampler, TextureRef tex, uint32_t binding_idx) {
    auto vk_desc = std::static_pointer_cast<vulkan::VulkanDescriptorSet>(desc);
    auto vk_sampler = std::static_pointer_cast<vulkan::VulkanSampleState>(sampler);
    auto vk_tex = std::static_pointer_cast<vulkan::VulkanTexture>(tex);
    if (!vk_desc || !vk_sampler || !vk_tex || vk_tex->get_image_view() == VK_NULL_HANDLE) {
        return;
    }

    VkDescriptorImageInfo img_info{};
    img_info.sampler = vk_sampler->get_vk_sampler();
    img_info.imageView = vk_tex->get_image_view();
    img_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = vk_desc->get();
    write.dstBinding = binding_idx;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &img_info;

    auto device = _context->get_device();
    vkUpdateDescriptorSets(device->get_device(), 1, &write, 0, nullptr);
}

void VulkanRHI::update_desc_texture_view(DescriptorSetRef desc, SampleStateRef sampler,
    TextureViewRef view, uint32_t binding_idx) {
    auto vk_desc = std::static_pointer_cast<vulkan::VulkanDescriptorSet>(desc);
    auto vk_sampler = std::static_pointer_cast<vulkan::VulkanSampleState>(sampler);
    auto vk_view = std::static_pointer_cast<vulkan::VulkanTextureView>(view);
    if (!vk_desc || !vk_sampler || !vk_view || vk_view->get_image_view() == VK_NULL_HANDLE) {
        return;
    }

    VkDescriptorImageInfo img_info{};
    img_info.sampler = vk_sampler->get_vk_sampler();
    img_info.imageView = vk_view->get_image_view();
    img_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = vk_desc->get();
    write.dstBinding = binding_idx;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &img_info;

    auto device = _context->get_device();
    vkUpdateDescriptorSets(device->get_device(), 1, &write, 0, nullptr);
}

void VulkanRHI::update_desc_buffer(DescriptorSetRef desc, BufferRef buf, uint32_t binding_idx,
    uint32_t dst_array_element, uint32_t offset, uint32_t len) {
    auto vk_desc = std::static_pointer_cast<vulkan::VulkanDescriptorSet>(desc);
    auto vk_buf = std::static_pointer_cast<vulkan::VulkanBuffer>(buf);

    VkDescriptorBufferInfo buffer_info{};
    buffer_info.buffer = vk_buf->get();
    buffer_info.offset = offset;
    buffer_info.range = len;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = vk_desc->get();
    write.dstBinding = binding_idx;
    write.dstArrayElement = dst_array_element;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.pBufferInfo = &buffer_info;

    auto device = _context->get_device();
    vkUpdateDescriptorSets(device->get_device(), 1, &write, 0, nullptr);
}

void VulkanRHI::begin_render_pass(RenderTargetRef rt, const RenderPassParams& params) {
    auto vk_rt = std::static_pointer_cast<vulkan::VulkanRenderTarget>(rt);
    const auto& rt_ci = vk_rt->get_ci();
    _current_render_pass = vk_rt->get_render_pass();
    _current_subpass = 0;

    VkRenderPassBeginInfo rp_begin{};
    rp_begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rp_begin.renderPass = _current_render_pass;
    rp_begin.framebuffer = vk_rt->get_framebuffer();
    rp_begin.renderArea.offset.x = params.vp.left;
    rp_begin.renderArea.offset.y = params.vp.top;
    rp_begin.renderArea.extent.width = params.vp.width;
    rp_begin.renderArea.extent.height = params.vp.height;

    uint32_t attachment_index = 0;
    for (size_t i = 0; i < rt_ci.color_attachments.size(); i++) {
        attachment_index++;
        if (i < rt_ci.resolve_attachments.size() &&
            rt_ci.resolve_attachments[i].first.fmt != ColorFormat::None) {
            attachment_index++;
        }
    }
    const uint32_t depth_attachment_index = attachment_index;
    if (rt_ci.depth_attachment.first.fmt != ColorFormat::None) {
        attachment_index++;
    }
    std::vector<VkClearValue> clear_values(attachment_index);
    attachment_index = 0;
    for (size_t i = 0; i < rt_ci.color_attachments.size(); i++) {
        clear_values[attachment_index].color.float32[0] = params.ci.color.r;
        clear_values[attachment_index].color.float32[1] = params.ci.color.g;
        clear_values[attachment_index].color.float32[2] = params.ci.color.b;
        clear_values[attachment_index].color.float32[3] = params.ci.color.a;
        attachment_index++;
        if (i < rt_ci.resolve_attachments.size() &&
            rt_ci.resolve_attachments[i].first.fmt != ColorFormat::None) {
            attachment_index++;
        }
    }
    if (rt_ci.depth_attachment.first.fmt != ColorFormat::None) {
        clear_values[depth_attachment_index].depthStencil.depth = params.ci.depth;
        clear_values[depth_attachment_index].depthStencil.stencil = params.ci.stencil;
    }
    rp_begin.clearValueCount = static_cast<uint32_t>(clear_values.size());
    rp_begin.pClearValues = clear_values.empty() ? nullptr : clear_values.data();

    vkCmdBeginRenderPass(_cmd_buf->get(), &rp_begin, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{};
    vp.x = static_cast<float>(params.vp.left);
    vp.y = static_cast<float>(params.vp.top);
    vp.width = static_cast<float>(params.vp.width);
    vp.height = static_cast<float>(params.vp.height);
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(_cmd_buf->get(), 0, 1, &vp);

    VkRect2D scissor{};
    scissor.offset.x = 0;
    scissor.offset.y = 0;
    scissor.extent.width = params.vp.width;
    scissor.extent.height = params.vp.height;
    vkCmdSetScissor(_cmd_buf->get(), 0, 1, &scissor);
}

void VulkanRHI::end_render_pass() {
    vkCmdEndRenderPass(_cmd_buf->get());
    _current_render_pass = VK_NULL_HANDLE;
}

VkRenderPass VulkanRHI::get_or_create_render_pass(const RenderTargetCreateInfo& rt_ci) {
    RenderPassKey key;
    for (const auto& color_att : rt_ci.color_attachments) {
        key.color_attachments.push_back(
            make_attachment_key(color_att.first, false, rt_ci.is_swapchain));
    }
    key.resolve_attachments.reserve(key.color_attachments.size());
    for (size_t i = 0; i < key.color_attachments.size(); ++i) {
        if (i < rt_ci.resolve_attachments.size() &&
            rt_ci.resolve_attachments[i].first.fmt != ColorFormat::None) {
            key.resolve_attachments.push_back(
                make_attachment_key(rt_ci.resolve_attachments[i].first, false, false));
        } else {
            key.resolve_attachments.push_back(RenderPassKey::AttDesc{});
        }
    }
    if (rt_ci.depth_attachment.first.fmt != ColorFormat::None) {
        key.depth_attachment = make_attachment_key(rt_ci.depth_attachment.first, true, false);
    }
    key.is_swapchain = rt_ci.is_swapchain;

    auto it = _render_pass_cache.find(key);
    if (it != _render_pass_cache.end()) {
        return it->second;
    }

    auto device = _context->get_device();

    std::vector<VkAttachmentDescription> attachments;
    std::vector<VkAttachmentReference> color_refs;
    std::vector<VkAttachmentReference> resolve_refs;
    VkAttachmentReference depth_ref{};
    bool has_depth = false;
    bool has_resolve = false;

    for (size_t i = 0; i < key.color_attachments.size(); ++i) {
        const auto& color_desc = key.color_attachments[i];
        VkAttachmentDescription color_attachment{};
        color_attachment.format = color_format_to_vk(color_desc.fmt);
        color_attachment.samples = sample_count_to_vk(color_desc.samples);
        color_attachment.loadOp = load_op_to_vk(color_desc.load_op);
        color_attachment.storeOp = store_op_to_vk(color_desc.store_op);
        color_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color_attachment.initialLayout = texture_layout_to_vk(color_desc.initial_layout);
        color_attachment.finalLayout = texture_layout_to_vk(color_desc.final_layout);
        attachments.push_back(color_attachment);

        VkAttachmentReference ref{};
        ref.attachment = static_cast<uint32_t>(attachments.size() - 1);
        ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color_refs.push_back(ref);

        const auto& resolve_desc = key.resolve_attachments[i];
        if (resolve_desc.fmt != ColorFormat::None) {
            has_resolve = true;
            VkAttachmentDescription resolve_attachment{};
            resolve_attachment.format = color_format_to_vk(resolve_desc.fmt);
            resolve_attachment.samples = VK_SAMPLE_COUNT_1_BIT;
            resolve_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            resolve_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            resolve_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            resolve_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            resolve_attachment.initialLayout =
                texture_layout_to_vk(resolve_desc.initial_layout);
            resolve_attachment.finalLayout =
                texture_layout_to_vk(resolve_desc.final_layout);
            attachments.push_back(resolve_attachment);

            VkAttachmentReference resolve_ref{};
            resolve_ref.attachment = static_cast<uint32_t>(attachments.size() - 1);
            resolve_ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            resolve_refs.push_back(resolve_ref);
        } else {
            VkAttachmentReference unused{};
            unused.attachment = VK_ATTACHMENT_UNUSED;
            unused.layout = VK_IMAGE_LAYOUT_UNDEFINED;
            resolve_refs.push_back(unused);
        }
    }

    if (key.depth_attachment.fmt != ColorFormat::None) {
        const auto& depth_desc = key.depth_attachment;
        VkAttachmentDescription depth_attachment{};
        depth_attachment.format = color_format_to_vk(depth_desc.fmt);
        depth_attachment.samples = sample_count_to_vk(depth_desc.samples);
        depth_attachment.loadOp = load_op_to_vk(depth_desc.load_op);
        depth_attachment.storeOp = store_op_to_vk(depth_desc.store_op);
        depth_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depth_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth_attachment.initialLayout = texture_layout_to_vk(depth_desc.initial_layout);
        depth_attachment.finalLayout = texture_layout_to_vk(depth_desc.final_layout);
        attachments.push_back(depth_attachment);

        depth_ref.attachment = static_cast<uint32_t>(attachments.size() - 1);
        depth_ref.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        has_depth = true;
    }

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = static_cast<uint32_t>(color_refs.size());
    subpass.pColorAttachments = color_refs.empty() ? nullptr : color_refs.data();
    subpass.pResolveAttachments = has_resolve ? resolve_refs.data() : nullptr;
    subpass.pDepthStencilAttachment = has_depth ? &depth_ref : nullptr;

    VkRenderPassCreateInfo rp_ci{};
    rp_ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rp_ci.attachmentCount = static_cast<uint32_t>(attachments.size());
    rp_ci.pAttachments = attachments.data();
    rp_ci.subpassCount = 1;
    rp_ci.pSubpasses = &subpass;
    rp_ci.dependencyCount = 0;
    rp_ci.pDependencies = nullptr;

    VkRenderPass render_pass = VK_NULL_HANDLE;
    CALL_VK(vkCreateRenderPass(device->get_device(), &rp_ci, nullptr, &render_pass));

    _render_pass_cache[key] = render_pass;
    return render_pass;
}

void VulkanRHI::draw(GraphicsPipelineRef pipeline, const RenderPrimitive& primitive, 
    uint32_t const indexOffset, uint32_t const indexCount, uint32_t const instanceCount) {

    auto vk_pipeline = std::static_pointer_cast<vulkan::VulkanGraphicsPipeline>(pipeline);
    VkPipeline vk_pipeline_handle = vk_pipeline->get_or_create(
        _current_render_pass, _current_subpass, _pipeline_cache);

    vkCmdBindPipeline(_cmd_buf->get(), VK_PIPELINE_BIND_POINT_GRAPHICS, vk_pipeline_handle);

    if (primitive.push_constant_data && primitive.push_constant_size > 0) {
        vkCmdPushConstants(_cmd_buf->get(), vk_pipeline->get_layout(),
            shader_stage_mask_to_vk(primitive.push_constant_stages),
            primitive.push_constant_offset, primitive.push_constant_size,
            primitive.push_constant_data);
    }

    if (primitive.desc_set) {
        auto vk_desc = std::static_pointer_cast<vulkan::VulkanDescriptorSet>(primitive.desc_set);
        VkDescriptorSet vk_desc_set = vk_desc->get();
        vkCmdBindDescriptorSets(_cmd_buf->get(), VK_PIPELINE_BIND_POINT_GRAPHICS,
            vk_pipeline->get_layout(), 0, 1, &vk_desc_set, 0, nullptr);
    }

    uint32_t max_binding = 0;
    for (const auto& vtx_buf : primitive.vtx_bufs) {
        if (vtx_buf.buffer && vtx_buf.binding > max_binding) {
            max_binding = vtx_buf.binding;
        }
    }

    std::vector<VkBuffer> buffers_by_binding(max_binding + 1, VK_NULL_HANDLE);
    for (const auto& vtx_buf : primitive.vtx_bufs) {
        if (!vtx_buf.buffer) {
            continue;
        }
        if (buffers_by_binding[vtx_buf.binding] != VK_NULL_HANDLE) {
            continue;
        }
        auto vk_vtx_buf = std::static_pointer_cast<vulkan::VulkanBuffer>(vtx_buf.buffer);
        buffers_by_binding[vtx_buf.binding] = vk_vtx_buf->get();
    }

    uint32_t i = 0;
    while (i < buffers_by_binding.size()) {
        if (buffers_by_binding[i] == VK_NULL_HANDLE) {
            ++i;
            continue;
        }

        uint32_t segment_first = i;
        std::vector<VkBuffer> segment_buffers;
        std::vector<VkDeviceSize> segment_offsets;
        while (i < buffers_by_binding.size() && buffers_by_binding[i] != VK_NULL_HANDLE) {
            segment_buffers.emplace_back(buffers_by_binding[i]);
            segment_offsets.emplace_back(0);
            ++i;
        }

        vkCmdBindVertexBuffers(_cmd_buf->get(), segment_first,
            static_cast<uint32_t>(segment_buffers.size()),
            segment_buffers.data(), segment_offsets.data());
    }

    auto vk_idx_buf = std::static_pointer_cast<vulkan::VulkanBuffer>(primitive.idx_buf);
    const VkIndexType vk_index_type = primitive.index_format == IndexFormat::UINT32
        ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
    vkCmdBindIndexBuffer(_cmd_buf->get(), vk_idx_buf->get(), 0, vk_index_type);

    vkCmdDrawIndexed(_cmd_buf->get(), indexCount, instanceCount, indexOffset, 0, 0);
}

} // namespace rhi
