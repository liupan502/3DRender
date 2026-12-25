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

    std::vector<VkImageView> views;
    views.reserve(info.color_attachments.size() + info.resolve_attachments.size() + 2);
    for (size_t i = 0; i < info.color_attachments.size(); ++i) {
        const auto& color = info.color_attachments[i];
        if (!color.second) {
            return;
        }
        auto vk_color = std::static_pointer_cast<VulkanTexture>(color.second);
        views.push_back(vk_color->get_image_view());
        if (i < info.resolve_attachments.size() &&
            info.resolve_attachments[i].first.fmt != ColorFormat::None) {
            const auto& resolve = info.resolve_attachments[i];
            if (!resolve.second) {
                return;
            }
            auto vk_resolve = std::static_pointer_cast<VulkanTexture>(resolve.second);
            views.push_back(vk_resolve->get_image_view());
        }
    }
    if (info.depth_attachment.first.fmt != ColorFormat::None) {
        if (!info.depth_attachment.second) {
            return;
        }
        auto vk_depth = std::static_pointer_cast<VulkanTexture>(info.depth_attachment.second);
        views.push_back(vk_depth->get_image_view());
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
