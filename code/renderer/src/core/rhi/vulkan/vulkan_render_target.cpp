#include <rhi/vulkan/vulkan_render_target.h>
#include <rhi/vulkan/vulkan_texture.h>
#include <core/device.h>
#include <core/vk_common.h>
#include <vector>

namespace rhi {
namespace vulkan {

VulkanRenderTarget::VulkanRenderTarget(std::shared_ptr<zr::RenderContext> context,
                                       const RenderTargetCreateInfo& info,
                                       VkRenderPass render_pass)
    : RenderTarget(info), _context(context), _render_pass(render_pass) {
    if (!_context || !_context->get_device() || _render_pass == VK_NULL_HANDLE) {
        return;
    }

    auto resolve_attachment_view = [&](const Attachment& attachment) -> VkImageView {
        if (!attachment.second) {
            return VK_NULL_HANDLE;
        }
        const auto& att_info = attachment.first;
        auto vk_tex = std::static_pointer_cast<VulkanTexture>(attachment.second);
        if (!vk_tex || vk_tex->get_image() == VK_NULL_HANDLE) {
            return VK_NULL_HANDLE;
        }
        if (att_info.view) {
            auto vk_view = std::static_pointer_cast<VulkanTextureView>(att_info.view);
            if (vk_view && vk_view->get_image_view() != VK_NULL_HANDLE) {
                _attachment_views.push_back(att_info.view);
                return vk_view->get_image_view();
            }
        }
        const bool plain_2d = vk_tex->get_texture_type() == TextureType::Texture2D &&
                              att_info.layer == 0 && att_info.level == 0 &&
                              vk_tex->get_array_layer_count() == 1;
        if (plain_2d) {
            return vk_tex->get_image_view();
        }
        TextureViewCreateInfo view_ci{};
        view_ci.texture = attachment.second;
        view_ci.base_mip_level = att_info.level;
        view_ci.mip_level_count = 1;
        view_ci.base_array_layer = att_info.layer;
        view_ci.array_layer_count = 1;
        auto view = std::make_shared<VulkanTextureView>(_context, view_ci);
        if (!view || view->get_image_view() == VK_NULL_HANDLE) {
            return VK_NULL_HANDLE;
        }
        _attachment_views.push_back(view);
        return view->get_image_view();
    };

    std::vector<VkImageView> views;
    views.reserve(info.color_attachments.size() + info.resolve_attachments.size() + 2);
    for (size_t i = 0; i < info.color_attachments.size(); ++i) {
        const auto& color = info.color_attachments[i];
        VkImageView color_view = resolve_attachment_view(color);
        if (color_view == VK_NULL_HANDLE) {
            return;
        }
        views.push_back(color_view);
        if (i < info.resolve_attachments.size() &&
            info.resolve_attachments[i].first.fmt != ColorFormat::None) {
            const auto& resolve = info.resolve_attachments[i];
            VkImageView resolve_view = resolve_attachment_view(resolve);
            if (resolve_view == VK_NULL_HANDLE) {
                return;
            }
            views.push_back(resolve_view);
        }
    }
    if (info.depth_attachment.first.fmt != ColorFormat::None) {
        VkImageView depth_view = resolve_attachment_view(info.depth_attachment);
        if (depth_view == VK_NULL_HANDLE) {
            return;
        }
        views.push_back(depth_view);
    }

    uint32_t width = 1;
    uint32_t height = 1;
    if (!info.color_attachments.empty()) {
        width = info.color_attachments[0].first.width;
        height = info.color_attachments[0].first.height;
    } else if (info.depth_attachment.first.fmt != ColorFormat::None) {
        width = info.depth_attachment.first.width;
        height = info.depth_attachment.first.height;
    }
    if (width == 0 || height == 0) {
        return;
    }

    VkFramebufferCreateInfo fb_ci{};
    fb_ci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fb_ci.renderPass = _render_pass;
    fb_ci.attachmentCount = static_cast<uint32_t>(views.size());
    fb_ci.pAttachments = views.data();
    fb_ci.width = width;
    fb_ci.height = height;
    fb_ci.layers = 1;

    const VkDevice device = _context->get_device()->get_device();
    CALL_VK(vkCreateFramebuffer(device, &fb_ci, nullptr, &_framebuffer));
}

VulkanRenderTarget::~VulkanRenderTarget() {
    if (_framebuffer != VK_NULL_HANDLE && _context && _context->get_device()) {
        const VkDevice vk_device = _context->get_device()->get_device();
        const VkFramebuffer framebuffer = _framebuffer;
        _framebuffer = VK_NULL_HANDLE;
        _context->defer_release([vk_device, framebuffer]() {
            vkDestroyFramebuffer(vk_device, framebuffer, nullptr);
        });
    }
}

} // namespace vulkan
} // namespace rhi
