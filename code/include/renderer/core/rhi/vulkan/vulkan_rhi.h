#pragma once
#include "rhi/rhi.h"
#include <rhi/vulkan/vulkan_upload_manager.h>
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
            TextureLayout initial_layout = TextureLayout::Undefined;
            TextureLayout final_layout = TextureLayout::Undefined;

            bool operator<(const AttDesc& rhs) const {
                if (fmt != rhs.fmt) return fmt < rhs.fmt;
                if (samples != rhs.samples) return samples < rhs.samples;
                if (load_op != rhs.load_op) return load_op < rhs.load_op;
                if (store_op != rhs.store_op) return store_op < rhs.store_op;
                if (initial_layout != rhs.initial_layout) return initial_layout < rhs.initial_layout;
                return final_layout < rhs.final_layout;
            }
            bool operator==(const AttDesc& rhs) const {
                return fmt == rhs.fmt && samples == rhs.samples &&
                       load_op == rhs.load_op && store_op == rhs.store_op &&
                       initial_layout == rhs.initial_layout &&
                       final_layout == rhs.final_layout;
            }
        };

        std::vector<AttDesc> color_attachments;
        std::vector<AttDesc> resolve_attachments;
        AttDesc depth_attachment;
        bool is_swapchain = false;

        bool operator<(const RenderPassKey& rhs) const {
            if (color_attachments != rhs.color_attachments)
                return color_attachments < rhs.color_attachments;
            if (resolve_attachments != rhs.resolve_attachments)
                return resolve_attachments < rhs.resolve_attachments;
            if (depth_attachment < rhs.depth_attachment) return true;
            if (rhs.depth_attachment < depth_attachment) return false;
            return is_swapchain < rhs.is_swapchain;
        }
    };

    class VulkanRHI : public RHI {
    public:
        VulkanRHI() = default;
        ~VulkanRHI() override;
        void init(const zr::platform::PlatformContext& context) override;
        void destroy() override;

        bool begin_frame() override;
        void end_frame() override;

        SwapchainInfo get_swapchain_info() const override;
        void wait_idle() override;

        void set_pipeline_cache_path(const std::string& path) override;
        const std::string& pipeline_cache_path() const override {
            return _pipeline_cache_path;
        }
        void flush_pipeline_cache() override;

        VkPipelineCache get_pipeline_cache() const { return _pipeline_cache; }

        uint32_t frames_in_flight() const override { return kMaxFramesInFlight; }
        uint32_t current_frame_index() const override { return _current_slot; }
        uint32_t current_image_index() const override { return _current_image_index; }
        uint32_t swapchain_generation() const override { return _swapchain_generation; }
        bool swapchain_needs_recreate() const override { return _swapchain_dirty; }
        void request_swapchain_resize(uint32_t width, uint32_t height) override;
        bool supports_image_cube_array() const override {
            return _image_cube_array_supported;
        }
        void transition_texture(TextureRef texture,
                                TextureLayout old_layout,
                                TextureLayout new_layout) override;

        BufferRef create_buffer(const BufferCreateInfo& info) override;

        void update_buffer(BufferRef buf, void* data, uint32_t len, uint32_t offset) override;
        void queue_update_buffer(BufferRef buf, const void* data,
            uint32_t len, uint32_t offset) override;

        TextureRef create_texture(const TextureCreateInfo& info) override;

        TextureViewRef create_texture_view(const TextureViewCreateInfo& info) override;

        void update_texture(TextureRef tex, void* data, uint32_t len, 
            uint32_t base_layer, uint32_t mip_level, bool generated_mip_map) override;
        void queue_update_texture(TextureRef tex, const void* data, uint32_t len,
            uint32_t base_layer, uint32_t mip_level, bool generated_mip_map) override;
        void flush_uploads(bool wait) override;

        SampleStateRef create_sample_state(const SampleStateCreateInfo& info) override;
    
        ShaderModuleRef create_shader_module(const ShaderModuleCreateInfo& info) override;
        
        GraphicsPipelineRef create_graphics_pipeline(const GraphicsPipelineCreateInfo& info) override;
    
        RenderTargetRef create_render_target(const RenderTargetCreateInfo& info) override;

        TextureRef get_swapchain_texture() override;
    
        DescriptorSetLayoutRef create_descriptor_set_layout(const DescriptorSetLayoutCreateInfo& ci) override;

        DescriptorSetRef create_descriptor_set(DescriptorSetLayoutRef layout) override;

        void update_desc_texture(DescriptorSetRef desc, SampleStateRef sampler, TextureRef tex, uint32_t binding_idx) override;

        void update_desc_texture_view(DescriptorSetRef desc, SampleStateRef sampler,
            TextureViewRef view, uint32_t binding_idx) override;

        void begin_render_pass(RenderTargetRef rt, const RenderPassParams& params) override;

        void end_render_pass() override;

        void update_desc_buffer(DescriptorSetRef desc, BufferRef buf, uint32_t binding_idx,
            uint32_t dst_array_element, uint32_t offset, uint32_t len) override;

        void draw(GraphicsPipelineRef pipeline, const RenderPrimitive& primitive, 
            uint32_t const indexOffset, uint32_t const indexCount, uint32_t const instanceCount) override;

        void present() override;

        inline std::shared_ptr<zr::RenderContext> get_context() const { return _context; }

    private:
        struct FrameSync {
            std::shared_ptr<zr::core::CommandBuffer> cmd_buf;
            VkSemaphore image_available{VK_NULL_HANDLE};
            VkFence in_flight{VK_NULL_HANDLE};
        };

        void create_frame_sync();
        void destroy_frame_sync();
        void create_render_finished_semaphores(uint32_t count);
        void destroy_render_finished_semaphores();
        bool recreate_swapchain_internal();
        VkRenderPass get_or_create_render_pass(const RenderTargetCreateInfo& rt_ci);
        void create_pipeline_cache();
        void destroy_pipeline_cache();

        std::shared_ptr<zr::RenderContext> _context;
        std::unique_ptr<vulkan::VulkanUploadManager> _upload_manager;
        std::string _pipeline_cache_path;
        VkPipelineCache _pipeline_cache{VK_NULL_HANDLE};
        std::vector<FrameSync> _frame_syncs;
        std::vector<VkSemaphore> _render_finished_semaphores;
        std::shared_ptr<zr::core::CommandBuffer> _cmd_buf{nullptr};
        VkRenderPass _current_render_pass{VK_NULL_HANDLE};
        uint32_t _current_subpass{0};
        Viewport _current_viewport{};
        std::map<RenderPassKey, VkRenderPass> _render_pass_cache;
        std::vector<TextureRef> _swapchain_textures;

        uint32_t _current_slot{0};
        uint32_t _current_image_index{0};
        uint32_t _frame_sequence{0};
        uint32_t _swapchain_generation{0};
        uint32_t _desired_width{0};
        uint32_t _desired_height{0};
        bool _swapchain_dirty{true};
        bool _frame_active{false};
        bool _destroyed{false};
        bool _image_cube_array_supported{false};
    };
}
