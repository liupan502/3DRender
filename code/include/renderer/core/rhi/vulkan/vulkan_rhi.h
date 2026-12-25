#pragma once
#include "rhi/rhi.h"
#include <render_context.h>
#include <memory>
#include <map>
#include <vector>

namespace rhi { 

    struct RenderPassKey {
        struct AttDesc {
            ColorFormat fmt = ColorFormat::None;
            SampleCount samples = SampleCount::SC_COUNT_1;
            AttachmentLoadOp load_op = AttachmentLoadOp::ALO_LOAD;
            AttachmentStoreOp store_op = AttachmentStoreOp::ASO_STORE;

            bool operator<(const AttDesc& rhs) const {
                if (fmt != rhs.fmt) return fmt < rhs.fmt;
                if (samples != rhs.samples) return samples < rhs.samples;
                if (load_op != rhs.load_op) return load_op < rhs.load_op;
                return store_op < rhs.store_op;
            }
            bool operator==(const AttDesc& rhs) const {
                return fmt == rhs.fmt && samples == rhs.samples &&
                       load_op == rhs.load_op && store_op == rhs.store_op;
            }
        };

        std::vector<AttDesc> color_attachments;
        AttDesc depth_attachment;
        bool is_swapchain = false;

        bool operator<(const RenderPassKey& rhs) const {
            if (color_attachments != rhs.color_attachments)
                return color_attachments < rhs.color_attachments;
            if (depth_attachment < rhs.depth_attachment) return true;
            if (rhs.depth_attachment < depth_attachment) return false;
            return is_swapchain < rhs.is_swapchain;
        }
    };

    class VulkanRHI : public RHI {
    public:
        VulkanRHI() = default;
        ~VulkanRHI() override;
        void init(const void* window) override;
        void destroy() override;

        bool begin_frame() override;
        void end_frame() override;

        SwapchainInfo get_swapchain_info() const override;
        void wait_idle() override;

        BufferRef create_buffer(const BufferCreateInfo& info) override;

        void update_buffer(BufferRef buf, void* data, uint32_t len, uint32_t offset) override;

        TextureRef create_texture(const TextureCreateInfo& info) override;

        void update_texture(TextureRef tex, void* data, uint32_t len, 
            uint32_t base_layer, uint32_t mip_level, bool generated_mip_map) override;

        SampleStateRef create_sample_state(const SampleStateCreateInfo& info) override;
    
        ShaderModuleRef create_shader_module(const ShaderModuleCreateInfo& info) override;
        
        GraphicsPipelineRef create_graphics_pipeline(const GraphicsPipelineCreateInfo& info) override;
    
        RenderTargetRef create_render_target(const RenderTargetCreateInfo& info) override;

        TextureRef get_swapchain_texture() override;
    
        DescriptorSetLayoutRef create_descriptor_set_layout(const DescriptorSetLayoutCreateInfo& ci) override;

        DescriptorSetRef create_descriptor_set(DescriptorSetLayoutRef layout) override;

        void update_desc_texture(DescriptorSetRef desc, SampleStateRef sampler, TextureRef tex, uint32_t binding_idx) override;

        void begin_render_pass(RenderTargetRef rt, const RenderPassParams& params) override;

        void end_render_pass() override;

        void update_desc_buffer(DescriptorSetRef desc, BufferRef buf, uint32_t binding_idx,
            uint32_t dst_array_element, uint32_t offset, uint32_t len) override;

        void draw(GraphicsPipelineRef pipeline, const RenderPrimitive& primitive, 
            uint32_t const indexOffset, uint32_t const indexCount, uint32_t const instanceCount) override;

        void present() override;

        inline std::shared_ptr<zr::RenderContext> get_context() const { return _context; }

    private:
        uint32_t _current_image_index{0};
        bool _destroyed{false};
        VkRenderPass get_or_create_render_pass(const RenderTargetCreateInfo& rt_ci);
        VkFramebuffer get_or_create_framebuffer(VkRenderPass render_pass, const RenderTargetCreateInfo& rt_ci);

    private:
        std::shared_ptr<zr::RenderContext> _context;
        std::shared_ptr<zr::core::CommandBuffer> _cmd_buf{nullptr};
        VkRenderPass _current_render_pass{VK_NULL_HANDLE};
        uint32_t _current_subpass{0};
        Viewport _current_viewport{};
        std::map<RenderPassKey, VkRenderPass> _render_pass_cache;
        std::map<std::pair<VkRenderPass, std::vector<VkImageView>>, VkFramebuffer> _framebuffer_cache;
        std::vector<TextureRef> _swapchain_textures;
    };
}