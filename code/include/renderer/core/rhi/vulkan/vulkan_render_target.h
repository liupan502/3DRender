#pragma once

#include <rhi/rhi_resource.h>
#include <render_context.h>
#include <vulkan/vulkan.h>

namespace rhi{
    namespace vulkan{
        class VulkanRenderTarget : public RenderTarget {
            public:
            VulkanRenderTarget(std::shared_ptr<zr::RenderContext> context,
                const RenderTargetCreateInfo& info,
                VkRenderPass render_pass);
            ~VulkanRenderTarget() override;

            inline const RenderTargetCreateInfo& get_ci() const { return _ci; }
            inline VkFramebuffer get_framebuffer() const { return _framebuffer; }
            inline VkRenderPass get_render_pass() const { return _render_pass; }

            private:
            std::shared_ptr<zr::RenderContext> _context;
            VkRenderPass _render_pass{VK_NULL_HANDLE};
            VkFramebuffer _framebuffer{VK_NULL_HANDLE};
        };
    };
};
