#pragma once

#include <rhi/rhi_resource.h>
#include <rhi/rhi_definitions.h>
#include <memory>
#include <string>
namespace zr { namespace platform { struct PlatformContext; } }
namespace rhi
{
    using BufferRef = std::shared_ptr<Buffer>;
    using TextureRef = std::shared_ptr<Texture>;
    using SampleStateRef = std::shared_ptr<SampleState>;
    using ShaderModuleRef = std::shared_ptr<ShaderModule>;
    using GraphicsPipelineRef = std::shared_ptr<GraphicsPipeline>;
    using RenderTargetRef = std::shared_ptr<RenderTarget>;
    using DescriptorSetRef = std::shared_ptr<DescriptorSet>;
    using DescriptorSetLayoutRef = std::shared_ptr<DescriptorSetLayout>;

    constexpr uint32_t kMaxFramesInFlight = 2;
    constexpr uint32_t kDesktopSwapchainImageCount = 3;

    struct SwapchainInfo {
        uint32_t width = 0;
        uint32_t height = 0;
        ColorFormat format = ColorFormat::R8G8B8A8_SRGB;
        uint32_t image_count = 0;
    };

    class RHI {
    public:
        RHI() = default;
        virtual ~RHI() = default;

        virtual void init(const zr::platform::PlatformContext& context) = 0;
        /// Source-compatibility bootstrap for existing callers that pass a
        /// raw native window pointer (GLFWwindow* / ANativeWindow*).
        void init(const void* window);
        virtual void destroy() = 0;

        virtual bool begin_frame() = 0;
        virtual void end_frame() = 0;

        virtual SwapchainInfo get_swapchain_info() const = 0;
        virtual void wait_idle() = 0;

        /// Configure the persistent pipeline cache blob path. Must be called
        /// before init(); an empty path disables persistence.
        virtual void set_pipeline_cache_path(const std::string& path) = 0;
        virtual const std::string& pipeline_cache_path() const = 0;
        /// Persist the current pipeline cache blob to the configured path.
        /// Failures are graceful and only reported via diagnostics.
        virtual void flush_pipeline_cache() = 0;

        virtual uint32_t frames_in_flight() const = 0;
        virtual uint32_t current_frame_index() const = 0;
        virtual uint32_t current_image_index() const = 0;
        virtual uint32_t swapchain_generation() const = 0;
        virtual bool swapchain_needs_recreate() const = 0;
        virtual void request_swapchain_resize(uint32_t width, uint32_t height) = 0;
        /// True when the device supports cube array image views/sampling
        /// (VkPhysicalDeviceFeatures::imageCubeArray). Used to gate point
        /// shadow cube-array resources safely.
        virtual bool supports_image_cube_array() const = 0;
        virtual void transition_texture(TextureRef texture,
                                        TextureLayout old_layout,
                                        TextureLayout new_layout) = 0;

        virtual BufferRef create_buffer(const BufferCreateInfo& info) = 0;

        virtual void update_buffer(BufferRef buf, void* data, uint32_t len, uint32_t offset) = 0;
        /// Queue a buffer update on the batched upload path. Host-visible
        /// buffers are updated immediately; device-local buffers are staged
        /// and copied on the next upload flush.
        virtual void queue_update_buffer(BufferRef buf, const void* data,
            uint32_t len, uint32_t offset) = 0;

        virtual TextureRef create_texture(const TextureCreateInfo& info) = 0;

        virtual TextureViewRef create_texture_view(const TextureViewCreateInfo& info) = 0;

        virtual void update_texture(TextureRef tex, void* data, uint32_t len,
            uint32_t base_layer, uint32_t mip_level, bool generated_mip_map) = 0;
        /// Queue a texture upload on the batched upload path.
        virtual void queue_update_texture(TextureRef tex, const void* data, uint32_t len,
            uint32_t base_layer, uint32_t mip_level, bool generated_mip_map) = 0;
        /// Flush all queued uploads. When `wait` is true this is a synchronous
        /// compatibility barrier that waits for the upload work to complete.
        virtual void flush_uploads(bool wait) = 0;

        virtual SampleStateRef create_sample_state(const SampleStateCreateInfo& info) = 0;
        
        virtual ShaderModuleRef create_shader_module(const ShaderModuleCreateInfo& info) = 0;

        virtual GraphicsPipelineRef create_graphics_pipeline(const GraphicsPipelineCreateInfo& info) = 0;
    
        virtual RenderTargetRef create_render_target(const RenderTargetCreateInfo& info) = 0;

        virtual TextureRef get_swapchain_texture() = 0;

        virtual DescriptorSetLayoutRef create_descriptor_set_layout(const DescriptorSetLayoutCreateInfo& ci) = 0;

        virtual DescriptorSetRef create_descriptor_set(DescriptorSetLayoutRef layout) = 0;

        virtual void update_desc_buffer(DescriptorSetRef desc, BufferRef buf, uint32_t binding_idx,
            uint32_t dst_array_element, uint32_t offset, uint32_t len) = 0;
        
        virtual void update_desc_texture(DescriptorSetRef desc, SampleStateRef sampler, TextureRef tex, uint32_t binding_idx) = 0;

        virtual void update_desc_texture_view(DescriptorSetRef desc, SampleStateRef sampler,
            TextureViewRef view, uint32_t binding_idx) = 0;

        virtual void begin_render_pass(RenderTargetRef rt, const RenderPassParams& params) = 0;

        virtual void end_render_pass() = 0;

        virtual void draw(GraphicsPipelineRef pipeline, const RenderPrimitive& primitive, 
            uint32_t const indexOffset, uint32_t const indexCount, uint32_t const instanceCount) = 0;

        virtual void present() = 0;
    };

    std::unique_ptr<RHI> create_rhi();
}