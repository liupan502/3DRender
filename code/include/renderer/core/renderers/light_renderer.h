#pragma once
#include <core/renderers/render_pass_module.h>
#include <scenegraph/components/camera.h>

namespace zr{

namespace core {
    
    class UniformBuffer;

    struct VelocityUniformBufferObject {
        glm::mat4 current_world_view_proj_mat;
        glm::mat4 pre_world_view_proj_mat;
    };

    class LightRenderer : public RenderPassModule {
        public:
        LightRenderer();
        virtual void declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) override;
        virtual void prepare(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) override;
        virtual void execute(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) override;
        bool resolve_clear_color(const RenderWorld& world, glm::vec4& clear_color) override;

        void set_spot_shadow_inputs(bool enabled) { _declare_spot_shadow_inputs = enabled; }
        void set_point_shadow_inputs(bool enabled) { _declare_point_shadow_inputs = enabled; }

        protected:
        UniformBufferObject create_uniform_buffer_obj(const RenderFrameContext& ctx,
                        const DrawItem& item);

        std::shared_ptr<Pipeline> get_pipeline(const RenderFrameContext& ctx,
                        const DrawItem& item, const LightInfo& light_info,
                        rhi::SampleCount sample_count, uint32_t color_attachment_count,
                        int cull_mode_override = -1,
                        const rhi::RenderTargetCreateInfo* render_target = nullptr);

        private:
        std::shared_ptr<UniformBuffer> _velocity_uniform_buf;
        std::shared_ptr<UniformBuffer> _light_counts_buf;
        rhi::SampleStateRef _shadow_sampler;
        rhi::SampleStateRef _shadow_raw_sampler;
        rhi::TextureRef _emissive_fallback_texture;
        rhi::SampleStateRef _emissive_fallback_sampler;
        rhi::TextureRef _occlusion_fallback_texture;
        rhi::SampleStateRef _occlusion_fallback_sampler;
        bool _declare_spot_shadow_inputs{true};
        bool _declare_point_shadow_inputs{true};

        glm::mat4 _pre_view_mat;
        glm::mat4 _pre_proj_mat;

        bool _is_first_frame = true;

        void try_init_uniform_buffers(rhi::RHI& rhi);

        void try_update_light_data(const RenderWorld& world, const DrawItem& item,
                                    const MaterialSnapshot& material_snapshot,
                                    const RenderFrameContext& ctx,
                                    std::shared_ptr<core::DescriptorSet> desc_set);
    };
};
};
