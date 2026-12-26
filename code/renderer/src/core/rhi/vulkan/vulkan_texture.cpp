#include <rhi/vulkan/vulkan_texture.h>
#include <rhi/rhi_resource.h>
#include <core/device.h>
#include <core/vk_common.h>
#include <core/command_pool.h>
#include <core/command_buffer.h>
#include <algorithm>

#include <rhi/vulkan/vulkan_buffer.h>

namespace rhi {
namespace vulkan {

VkFormat VulkanTexture::color_format_to_vk(ColorFormat fmt) const {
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
        default:                                     return VK_FORMAT_UNDEFINED;
    }
}

static VkSampleCountFlagBits texture_sample_count_to_vk(SampleCount sc) {
    switch (sc) {
        case SampleCount::SC_COUNT_1: return VK_SAMPLE_COUNT_1_BIT;
        case SampleCount::SC_COUNT_2: return VK_SAMPLE_COUNT_2_BIT;
        case SampleCount::SC_COUNT_4: return VK_SAMPLE_COUNT_4_BIT;
        case SampleCount::SC_COUNT_8: return VK_SAMPLE_COUNT_8_BIT;
        default:                      return VK_SAMPLE_COUNT_1_BIT;
    }
}

VkImageType VulkanTexture::texture_type_to_vk_image_type(TextureType type) const {
    switch (type) {
        case TextureType::Texture2D:       return VK_IMAGE_TYPE_2D;
        case TextureType::Texture2DArray:  return VK_IMAGE_TYPE_2D;
        case TextureType::Texture3D:       return VK_IMAGE_TYPE_3D;
        case TextureType::TextureCube:     return VK_IMAGE_TYPE_2D;
        case TextureType::TextureCubeArray:return VK_IMAGE_TYPE_2D;
        default:                           return VK_IMAGE_TYPE_2D;
    }
}

VkImageUsageFlags VulkanTexture::texture_flags_to_vk_usage(TextureCreateFlags flags) const {
    VkImageUsageFlags usage = 0;
    if (flags & static_cast<TextureCreateFlags>(TextureCreateFlagBit::RenderTargetable))
        usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (flags & static_cast<TextureCreateFlags>(TextureCreateFlagBit::ResolveTargetable))
        usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (flags & static_cast<TextureCreateFlags>(TextureCreateFlagBit::DepthStencilTargetable))
        usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (flags & static_cast<TextureCreateFlags>(TextureCreateFlagBit::ShaderResource))
        usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (flags & static_cast<TextureCreateFlags>(TextureCreateFlagBit::CPUWritable))
        usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (flags & static_cast<TextureCreateFlags>(TextureCreateFlagBit::InputAttachmentRead))
        usage |= VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    if (flags & static_cast<TextureCreateFlags>(TextureCreateFlagBit::CpuReadable))
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    return usage;
}

VkImageLayout VulkanTexture::get_final_layout() const {
    if (_vk_usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
        return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    if (_vk_usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    if (_vk_usage & VK_IMAGE_USAGE_SAMPLED_BIT)
        return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    if (_vk_usage & VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT)
        return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
}

void VulkanTexture::create_image() {
    auto device = _context->get_device();

    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.tiling = _tiling;
    ci.flags = 0;
    ci.imageType = _img_type;
    ci.format = _vk_format;
    ci.extent = _extent;
    ci.mipLevels = _create_info.mip_num;
    ci.arrayLayers = _array_layer_count;
    ci.samples = _sample_count;
    ci.usage = _vk_usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.queueFamilyIndexCount = 0;
    ci.pQueueFamilyIndices = nullptr;

    std::vector<uint32_t> queue_family_indices;
    if (device->has_dedicated_transfer_queue() &&
        (_vk_usage & (VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) != 0) {
        queue_family_indices.push_back(device->get_graphic_queue_family_idx());
        queue_family_indices.push_back(device->get_transfer_queue_family_idx());
        ci.sharingMode = VK_SHARING_MODE_CONCURRENT;
        ci.queueFamilyIndexCount = static_cast<uint32_t>(queue_family_indices.size());
        ci.pQueueFamilyIndices = queue_family_indices.data();
    }

    if (_create_info.type == TextureType::TextureCube ||
        _create_info.type == TextureType::TextureCubeArray) {
        ci.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    }

    VmaAllocationCreateInfo alloc_info{};
    alloc_info.usage = VMA_MEMORY_USAGE_AUTO;

    vmaCreateImage(device->get_vma_allocator(), &ci, &alloc_info,
                   &_vk_image, &_vma_alloc, nullptr);
}

static VkImageAspectFlags format_to_aspect_mask(VkFormat fmt) {
    switch (fmt) {
        case VK_FORMAT_D32_SFLOAT:
            return VK_IMAGE_ASPECT_DEPTH_BIT;
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        case VK_FORMAT_D24_UNORM_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        default:
            return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

VkImageViewType VulkanTexture::texture_type_to_vk_image_view_type(TextureType type) const {
    switch (type) {
        case TextureType::Texture2D:       return VK_IMAGE_VIEW_TYPE_2D;
        case TextureType::Texture2DArray:  return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        case TextureType::Texture3D:       return VK_IMAGE_VIEW_TYPE_3D;
        case TextureType::TextureCube:     return VK_IMAGE_VIEW_TYPE_CUBE;
        case TextureType::TextureCubeArray:return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
        default:                           return VK_IMAGE_VIEW_TYPE_2D;
    }
}

VkImageView VulkanTexture::create_image_view_range(uint32_t base_mip_level,
                                                   uint32_t mip_level_count,
                                                   uint32_t base_array_layer,
                                                   uint32_t array_layer_count) const {
    auto device = _context->get_device();
    if (!device || _vk_image == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }
    const uint32_t max_mips = std::max<uint32_t>(1, _create_info.mip_num);
    const uint32_t max_layers = std::max<uint32_t>(1, _array_layer_count);
    if (base_mip_level >= max_mips || base_array_layer >= max_layers) {
        return VK_NULL_HANDLE;
    }
    if (mip_level_count == 0 || base_mip_level + mip_level_count > max_mips) {
        mip_level_count = max_mips - base_mip_level;
    }
    if (array_layer_count == 0 || base_array_layer + array_layer_count > max_layers) {
        array_layer_count = max_layers - base_array_layer;
    }

    VkImageViewType view_type = VK_IMAGE_VIEW_TYPE_2D;
    switch (_create_info.type) {
        case TextureType::Texture2D:
            view_type = VK_IMAGE_VIEW_TYPE_2D;
            array_layer_count = 1;
            break;
        case TextureType::Texture3D:
            view_type = VK_IMAGE_VIEW_TYPE_3D;
            break;
        case TextureType::Texture2DArray:
            view_type = array_layer_count == 1 ? VK_IMAGE_VIEW_TYPE_2D
                                               : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            break;
        case TextureType::TextureCube:
            if (array_layer_count == 1) {
                view_type = VK_IMAGE_VIEW_TYPE_2D;
            } else if (array_layer_count % 6 == 0 && base_array_layer % 6 == 0) {
                view_type = VK_IMAGE_VIEW_TYPE_CUBE;
            } else {
                view_type = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            }
            break;
        case TextureType::TextureCubeArray:
            if (array_layer_count == 1) {
                view_type = VK_IMAGE_VIEW_TYPE_2D;
            } else if (array_layer_count % 6 == 0 && base_array_layer % 6 == 0) {
                view_type = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
            } else {
                view_type = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            }
            break;
        default:
            view_type = VK_IMAGE_VIEW_TYPE_2D;
            break;
    }

    VkImageViewCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ci.image = _vk_image;
    ci.viewType = view_type;
    ci.format = _vk_format;
    ci.subresourceRange.aspectMask = format_to_aspect_mask(_vk_format);
    ci.subresourceRange.baseMipLevel = base_mip_level;
    ci.subresourceRange.levelCount = mip_level_count;
    ci.subresourceRange.baseArrayLayer = base_array_layer;
    ci.subresourceRange.layerCount = array_layer_count;
    ci.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
    ci.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
    ci.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
    ci.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;

    VkImageView view = VK_NULL_HANDLE;
    vkCreateImageView(device->get_device(), &ci, nullptr, &view);
    return view;
}

void VulkanTexture::create_image_view() {
    auto device = _context->get_device();

    VkImageViewCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ci.image = _vk_image;
    ci.viewType = texture_type_to_vk_image_view_type(_create_info.type);
    ci.format = _vk_format;
    ci.subresourceRange.aspectMask = format_to_aspect_mask(_vk_format);
    ci.subresourceRange.baseMipLevel = 0;
    ci.subresourceRange.levelCount = _create_info.mip_num;
    ci.subresourceRange.baseArrayLayer = 0;
    ci.subresourceRange.layerCount = _array_layer_count;
    ci.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
    ci.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
    ci.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
    ci.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;

    vkCreateImageView(device->get_device(), &ci, nullptr, &_vk_image_view);
}

VulkanTexture::VulkanTexture(std::shared_ptr<zr::RenderContext> context,
                             const TextureCreateInfo& create_info)
    : _context(context) {
    _create_info = create_info;

    const TextureResolution resolved = resolve_texture_resolution(create_info);
    _extent.width  = resolved.width;
    _extent.height = resolved.height;
    _extent.depth  = resolved.depth;
    _vk_format     = color_format_to_vk(create_info.format);
    _img_type      = texture_type_to_vk_image_type(create_info.type);
    _vk_usage      = texture_flags_to_vk_usage(create_info.flags);
    _sample_count  = texture_sample_count_to_vk(create_info.samples);
    _array_layer_count = resolved.array_layers;
    create_image();
    create_image_view();
}

VulkanTexture::VulkanTexture(std::shared_ptr<zr::RenderContext> context,
                             const TextureCreateInfo& create_info,
                             VkImage existing_image)
    : _context(context), _vk_image(existing_image), _owns_image(false) {
    _create_info = create_info;

    const TextureResolution resolved = resolve_texture_resolution(create_info);
    _extent.width  = resolved.width;
    _extent.height = resolved.height;
    _extent.depth  = resolved.depth;
    _vk_format     = color_format_to_vk(create_info.format);
    _img_type      = texture_type_to_vk_image_type(create_info.type);
    _vk_usage      = texture_flags_to_vk_usage(create_info.flags);
    _sample_count  = texture_sample_count_to_vk(create_info.samples);
    _array_layer_count = resolved.array_layers;

    create_image_view();
}

VulkanTexture::~VulkanTexture() {
    const VkImageView image_view = _vk_image_view;
    _vk_image_view = VK_NULL_HANDLE;
    const VkImage image = _vk_image;
    _vk_image = VK_NULL_HANDLE;
    const VmaAllocation allocation = _vma_alloc;
    _vma_alloc = VK_NULL_HANDLE;
    if (!_context || !_context->get_device()) {
        return;
    }
    const VkDevice vk_device = _context->get_device()->get_device();
    const VmaAllocator allocator = _context->get_device()->get_vma_allocator();
    if (!_owns_image) {
        if (image_view != VK_NULL_HANDLE) {
            vkDestroyImageView(vk_device, image_view, nullptr);
        }
        return;
    }
    _context->defer_release([vk_device, allocator, image_view, image, allocation]() {
        if (image_view != VK_NULL_HANDLE) {
            vkDestroyImageView(vk_device, image_view, nullptr);
        }
        if (image != VK_NULL_HANDLE && allocation != VK_NULL_HANDLE) {
            vmaDestroyImage(allocator, image, allocation);
        }
    });
}

void VulkanTexture::set_layout(VkCommandBuffer cmd_buf,
                               VkImageLayout old_layout, VkImageLayout new_layout,
                               VkPipelineStageFlags src_stages, VkPipelineStageFlags dst_stages) {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.pNext = nullptr;
    barrier.srcAccessMask = 0;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = _vk_image;

    VkImageSubresourceRange range{};
    range.aspectMask = format_to_aspect_mask(_vk_format);
    range.baseMipLevel = 0;
    range.levelCount = _create_info.mip_num;
    range.baseArrayLayer = 0;
    range.layerCount = _array_layer_count;
    barrier.subresourceRange = range;

    switch (old_layout) {
        case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
            barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            break;
        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
            barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            break;
        case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
            barrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_PREINITIALIZED:
            barrier.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
            break;
        default:
            break;
    }

    switch (new_layout) {
        case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            break;
        case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            break;
        case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
            barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
            barrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            break;
        case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
            barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
            break;
        default:
            break;
    }

    vkCmdPipelineBarrier(cmd_buf, src_stages, dst_stages, 0,
                         0, nullptr, 0, nullptr, 1, &barrier);
}

void VulkanTexture::transition_image_layout_internal(
        VkFormat fmt, VkImageLayout old_layout, VkImageLayout new_layout,
        VkCommandBuffer cmd_buf,
        uint16_t base_mip_level, uint16_t mip_level_count,
        uint8_t base_layer, uint16_t layer_count, bool transfer_only_queue) {

    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = _vk_image;
    barrier.subresourceRange.aspectMask = format_to_aspect_mask(fmt);
    barrier.subresourceRange.baseMipLevel = base_mip_level;
    barrier.subresourceRange.levelCount = mip_level_count;
    barrier.subresourceRange.baseArrayLayer = base_layer;
    barrier.subresourceRange.layerCount = layer_count;

    VkPipelineStageFlags src_pipe_stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    VkPipelineStageFlags dst_pipe_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;

    if (old_layout == VK_IMAGE_LAYOUT_UNDEFINED &&
        new_layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        if (transfer_only_queue) {
            // Transfer-safe batches only contain first-time uploads; still
            // order back-to-back transfer writes within the command buffer.
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            src_pipe_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        } else {
            // Graphics fallback can overwrite an image/subresource that may
            // still be read or written by an earlier submission.
            barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT |
                                    VK_ACCESS_MEMORY_WRITE_BIT;
            src_pipe_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        }
        dst_pipe_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_UNDEFINED &&
               new_layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) {
        bool has_stencil = (fmt == VK_FORMAT_D32_SFLOAT_S8_UINT || fmt == VK_FORMAT_D24_UNORM_S8_UINT);
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        if (has_stencil) {
            barrier.subresourceRange.aspectMask |= VK_IMAGE_ASPECT_STENCIL_BIT;
        }
        barrier.srcAccessMask = 0;
        barrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        src_pipe_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        dst_pipe_stage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
               new_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = transfer_only_queue ? 0 : VK_ACCESS_SHADER_READ_BIT;
        src_pipe_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dst_pipe_stage = transfer_only_queue ? VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT
                                             : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
               new_layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        src_pipe_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dst_pipe_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL &&
               new_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier.dstAccessMask = transfer_only_queue ? 0 : VK_ACCESS_SHADER_READ_BIT;
        src_pipe_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dst_pipe_stage = transfer_only_queue ? VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT
                                             : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    }

    vkCmdPipelineBarrier(cmd_buf, src_pipe_stage, dst_pipe_stage, 0,
                         0, nullptr, 0, nullptr, 1, &barrier);
}

void VulkanTexture::copy_buffer_to_image(
        VkBuffer buf, VkCommandBuffer cmd_buf,
        std::vector<VkBufferImageCopy> regions) {
    vkCmdCopyBufferToImage(cmd_buf, buf, _vk_image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           regions.size(), regions.data());
}

VkBufferImageCopy VulkanTexture::create_buffer_image_copy(
        uint8_t mip_level, uint8_t base_layer, VkDeviceSize buffer_offset) const {
    VkBufferImageCopy region{};
    region.bufferOffset = buffer_offset;
    region.bufferRowLength = 0;
    region.bufferImageHeight = 0;
    region.imageSubresource.aspectMask = format_to_aspect_mask(_vk_format);
    region.imageSubresource.mipLevel = mip_level;
    region.imageSubresource.baseArrayLayer = base_layer;
    region.imageSubresource.layerCount = 1;
    region.imageOffset = {0, 0, 0};
    region.imageExtent.width  = (_extent.width >> mip_level);
    region.imageExtent.height = (_extent.height >> mip_level);
    uint16_t depth = (_extent.depth >> mip_level) ? (_extent.depth >> mip_level) : 1;
    region.imageExtent.depth = depth;
    return region;
}

void VulkanTexture::record_upload(VkCommandBuffer cmd_buf,
                                  VkBuffer staging_buffer,
                                  VkDeviceSize staging_offset,
                                  uint8_t base_layer,
                                  uint8_t mip_level,
                                  bool generated_mip_map,
                                  bool transfer_only_queue) {
    const VkFormat fmt = get_vk_format();

    struct BlitParams {
        uint16_t base_layer;
        uint16_t mip_level;
        uint16_t width;
        uint16_t height;
        uint16_t depth;
    };

    VkImageLayout final_layout = get_final_layout();
    auto blit = [this, final_layout, transfer_only_queue](
                    const BlitParams& src_blit_params,
                    const BlitParams& dst_blit_params,
                    VkCommandBuffer cmd) {
        VkImageBlit vk_image_blit{};

        vk_image_blit.srcSubresource.layerCount = 1;
        vk_image_blit.srcSubresource.baseArrayLayer = src_blit_params.base_layer;
        vk_image_blit.srcSubresource.mipLevel = src_blit_params.mip_level;
        vk_image_blit.srcSubresource.aspectMask = format_to_aspect_mask(get_vk_format());
        vk_image_blit.srcOffsets[0].x = 0;
        vk_image_blit.srcOffsets[0].y = 0;
        vk_image_blit.srcOffsets[0].z = 0;
        vk_image_blit.srcOffsets[1].x = src_blit_params.width;
        vk_image_blit.srcOffsets[1].y = src_blit_params.height;
        vk_image_blit.srcOffsets[1].z = 1;

        vk_image_blit.dstSubresource.layerCount = 1;
        vk_image_blit.dstSubresource.baseArrayLayer = dst_blit_params.base_layer;
        vk_image_blit.dstSubresource.mipLevel = dst_blit_params.mip_level;
        vk_image_blit.dstSubresource.aspectMask = format_to_aspect_mask(get_vk_format());
        vk_image_blit.dstOffsets[0].x = 0;
        vk_image_blit.dstOffsets[0].y = 0;
        vk_image_blit.dstOffsets[0].z = 0;
        vk_image_blit.dstOffsets[1].x = dst_blit_params.width;
        vk_image_blit.dstOffsets[1].y = dst_blit_params.height;
        vk_image_blit.dstOffsets[1].z = 1;

        transition_image_layout_internal(get_vk_format(), VK_IMAGE_LAYOUT_UNDEFINED,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, cmd,
                            dst_blit_params.mip_level, 1,
                            vk_image_blit.dstSubresource.baseArrayLayer, 1,
                            transfer_only_queue);
        vkCmdBlitImage(cmd, _vk_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    _vk_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                    &vk_image_blit, VK_FILTER_LINEAR);
        transition_image_layout_internal(get_vk_format(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cmd,
                            dst_blit_params.mip_level, 1,
                            vk_image_blit.dstSubresource.baseArrayLayer, 1,
                            transfer_only_queue);
        // Source mip is no longer needed; move it to its final layout.
        transition_image_layout_internal(get_vk_format(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            final_layout, cmd, src_blit_params.mip_level, 1,
                            vk_image_blit.srcSubresource.baseArrayLayer, 1,
                            transfer_only_queue);
    };

    const int width = static_cast<int>(_extent.width);
    const int height = static_cast<int>(_extent.height);

    int num = 0;
    if (generated_mip_map && _create_info.mip_num > mip_level) {
        num = _create_info.mip_num - mip_level - 1;
    }

    transition_image_layout_internal(fmt, VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, cmd_buf, mip_level, 1,
            base_layer, 1, transfer_only_queue);
    auto region = create_buffer_image_copy(mip_level, base_layer, staging_offset);
    copy_buffer_to_image(staging_buffer, cmd_buf, {region});

    if (num > 0) {
        transition_image_layout_internal(fmt, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cmd_buf, mip_level, 1,
                base_layer, 1, transfer_only_queue);

        for (int i = 0; i < num; ++i) {
            int src_idx = i + mip_level;
            int dst_idx = src_idx + 1;
            const uint16_t src_w = static_cast<uint16_t>(std::max(1, width >> src_idx));
            const uint16_t src_h = static_cast<uint16_t>(std::max(1, height >> src_idx));
            const uint16_t dst_w = static_cast<uint16_t>(std::max(1, width >> dst_idx));
            const uint16_t dst_h = static_cast<uint16_t>(std::max(1, height >> dst_idx));
            BlitParams src_blit_params{base_layer, static_cast<uint16_t>(src_idx), src_w, src_h, 1};
            BlitParams dst_blit_params{base_layer, static_cast<uint16_t>(dst_idx), dst_w, dst_h, 1};
            blit(src_blit_params, dst_blit_params, cmd_buf);
        }

        transition_image_layout_internal(fmt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                final_layout, cmd_buf, static_cast<uint16_t>(mip_level + num), 1,
                base_layer, 1, transfer_only_queue);
    } else {
        transition_image_layout_internal(fmt, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                final_layout, cmd_buf, mip_level, 1, base_layer, 1,
                transfer_only_queue);
    }
}

void VulkanTexture::transition_image_layout(VkFormat fmt,
                                            VkImageLayout old_layout, VkImageLayout new_layout,
                                            uint8_t base_mip_level, uint8_t mip_level_count) {
    auto device = _context->get_device();
    auto fn = [&](std::shared_ptr<zr::core::CommandBuffer> cmd_buf) {
        transition_image_layout_internal(fmt, old_layout, new_layout,
                cmd_buf->get(), base_mip_level, mip_level_count, 0, 1, false);
    };
    device->get_cmd_pool()->execute_single_cmd(fn);
}

} // namespace vulkan
} // namespace rhi

// --- VulkanTextureView ---

namespace rhi {
namespace vulkan {

VulkanTextureView::VulkanTextureView(std::shared_ptr<zr::RenderContext> context,
                                     const rhi::TextureViewCreateInfo& create_info)
    : TextureView(create_info), _context(context) {
    if (!_context || !_context->get_device()) {
        return;
    }
    auto vk_tex = std::static_pointer_cast<VulkanTexture>(create_info.texture);
    if (!vk_tex || vk_tex->get_image() == VK_NULL_HANDLE) {
        return;
    }

    const uint32_t max_mips = std::max<uint32_t>(1, vk_tex->get_mip_num());
    const uint32_t max_layers = std::max<uint32_t>(1, vk_tex->get_array_layer_count());
    _base_mip_level = std::min(create_info.base_mip_level, max_mips - 1);
    uint32_t mip_count = create_info.mip_level_count == 0
        ? max_mips - _base_mip_level : create_info.mip_level_count;
    _mip_level_count = std::max<uint32_t>(
        1, std::min(mip_count, max_mips - _base_mip_level));
    _base_array_layer = std::min(create_info.base_array_layer, max_layers - 1);
    uint32_t layer_count = create_info.array_layer_count == 0
        ? max_layers - _base_array_layer : create_info.array_layer_count;
    _array_layer_count = std::max<uint32_t>(
        1, std::min(layer_count, max_layers - _base_array_layer));

    _extent = vk_tex->get_extent();
    _extent.depth = std::max<uint32_t>(1, _extent.depth >> _base_mip_level);

    const bool full_range = _base_mip_level == 0 &&
                            _mip_level_count == max_mips &&
                            _base_array_layer == 0 &&
                            _array_layer_count == max_layers;
    if (full_range) {
        // Reuse the texture's default view without claiming ownership.
        _vk_image_view = vk_tex->get_image_view();
        _owns_view = false;
        return;
    }

    _vk_image_view = vk_tex->create_image_view_range(
        _base_mip_level, _mip_level_count, _base_array_layer, _array_layer_count);
    _owns_view = true;
}

VulkanTextureView::~VulkanTextureView() {
    if (!_owns_view || _vk_image_view == VK_NULL_HANDLE ||
        !_context || !_context->get_device()) {
        _vk_image_view = VK_NULL_HANDLE;
        return;
    }
    const VkDevice vk_device = _context->get_device()->get_device();
    const VkImageView view = _vk_image_view;
    _vk_image_view = VK_NULL_HANDLE;
    _context->defer_release([vk_device, view]() {
        vkDestroyImageView(vk_device, view, nullptr);
    });
}

} // namespace vulkan
} // namespace rhi

// --- VulkanSampleState ---

namespace rhi {
namespace vulkan {

VkFilter VulkanSampleState::filter_type_to_vk(SamplerFilterType type) {
    switch (type) {
        case SamplerFilterType::SF_NEAREST:             return VK_FILTER_NEAREST;
        case SamplerFilterType::SF_LINEAR:              return VK_FILTER_LINEAR;
        case SamplerFilterType::SF_ANISOTROPIC_NEAREST: return VK_FILTER_NEAREST;
        case SamplerFilterType::SF_ANISOTROPIC_LINEAR:  return VK_FILTER_LINEAR;
        default:                                        return VK_FILTER_LINEAR;
    }
}

VkSamplerMipmapMode VulkanSampleState::mipmap_mode_to_vk(SamplerMipmapMode mode) {
    switch (mode) {
        case SamplerMipmapMode::SMM_NEAREST: return VK_SAMPLER_MIPMAP_MODE_NEAREST;
        case SamplerMipmapMode::SMM_LINEAR:  return VK_SAMPLER_MIPMAP_MODE_LINEAR;
        default:                             return VK_SAMPLER_MIPMAP_MODE_NEAREST;
    }
}

VkSamplerAddressMode VulkanSampleState::address_mode_to_vk(SamplerAddressMode mode) {
    switch (mode) {
        case SamplerAddressMode::SAM_REPEAT:        return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case SamplerAddressMode::SAM_MIRROR_REPEAT: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case SamplerAddressMode::SAM_CLAMP_EDGE:    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case SamplerAddressMode::SAM_CLAMP_BORDER:  return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        default:                                    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

VkCompareOp VulkanSampleState::compare_function_to_vk(SamplerCompareFunction scf) {
    switch (sampler_compare_function_to_compare_op(scf)) {
        case CompareOp::CO_NEVER:            return VK_COMPARE_OP_NEVER;
        case CompareOp::CO_LESS:             return VK_COMPARE_OP_LESS;
        case CompareOp::CO_EQUAL:            return VK_COMPARE_OP_EQUAL;
        case CompareOp::CO_LESS_OR_EQUAL:    return VK_COMPARE_OP_LESS_OR_EQUAL;
        case CompareOp::CO_GREATER:          return VK_COMPARE_OP_GREATER;
        case CompareOp::CO_NOT_EQUAL:        return VK_COMPARE_OP_NOT_EQUAL;
        case CompareOp::CO_GREATER_OR_EQUAL: return VK_COMPARE_OP_GREATER_OR_EQUAL;
        case CompareOp::CO_ALWAYS:           return VK_COMPARE_OP_ALWAYS;
        default:                             return VK_COMPARE_OP_NEVER;
    }
}

static VkBorderColor sampler_border_color_to_vk(SamplerBorderColor border) {
    switch (border) {
        case SBC_FLOAT_TRANSPARENT_BLACK: return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        case SBC_INT_OPAQUE_WHITE:        return VK_BORDER_COLOR_INT_OPAQUE_WHITE;
        case SBC_FLOAT_OPAQUE_WHITE:      return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        case SBC_FLOAT_OPAQUE_BLACK:      return VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        default:                          return VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    }
}

VulkanSampleState::VulkanSampleState(std::shared_ptr<zr::RenderContext> context,
                                     const SampleStateCreateInfo& create_info)
    : _context(context) {
    auto device = _context->get_device();

    bool anisotropy = (create_info.mag_filter_type == SamplerFilterType::SF_ANISOTROPIC_NEAREST ||
                       create_info.mag_filter_type == SamplerFilterType::SF_ANISOTROPIC_LINEAR || 
                       create_info.min_filter_type == SamplerFilterType::SF_ANISOTROPIC_NEAREST ||
                       create_info.min_filter_type == SamplerFilterType::SF_ANISOTROPIC_LINEAR
);

    VkSamplerCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    ci.magFilter = filter_type_to_vk(create_info.mag_filter_type);
    ci.minFilter = filter_type_to_vk(create_info.min_filter_type);
    ci.addressModeU = address_mode_to_vk(create_info.address_u);
    ci.addressModeV = address_mode_to_vk(create_info.address_v);
    ci.addressModeW = address_mode_to_vk(create_info.address_w);
    ci.mipLodBias = create_info.mip_bias;
    ci.anisotropyEnable = anisotropy ? VK_TRUE : VK_FALSE;
    ci.maxAnisotropy = anisotropy ? static_cast<float>(create_info.max_anisotropy) : 1.0f;
    const bool compare_enable = sampler_compare_enable(create_info.scf);
    ci.compareEnable = compare_enable ? VK_TRUE : VK_FALSE;
    ci.compareOp = compare_function_to_vk(create_info.scf);
    const float max_lod = create_info.max_mip_level > 0.0f
        ? create_info.max_mip_level : 0.0f;
    ci.minLod = create_info.min_mip_level > 0.0f
        ? std::min(create_info.min_mip_level, max_lod) : 0.0f;
    ci.maxLod = max_lod;
    ci.borderColor = sampler_border_color_to_vk(
        resolve_sampler_border_color(create_info.border_color, compare_enable));
    ci.unnormalizedCoordinates = VK_FALSE;

    ci.mipmapMode = mipmap_mode_to_vk(
        resolve_sampler_mipmap_mode(create_info.mipmap_mode, max_lod));
    
    vkCreateSampler(device->get_device(), &ci, nullptr, &_vk_sampler);
}

VulkanSampleState::~VulkanSampleState() {
    if (_vk_sampler != VK_NULL_HANDLE && _context && _context->get_device()) {
        const VkDevice vk_device = _context->get_device()->get_device();
        const VkSampler sampler = _vk_sampler;
        _vk_sampler = VK_NULL_HANDLE;
        _context->defer_release([vk_device, sampler]() {
            vkDestroySampler(vk_device, sampler, nullptr);
        });
    }
}

} // namespace vulkan
} // namespace rhi
