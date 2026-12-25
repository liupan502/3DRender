#pragma once
#include <core/renderers/render_pass_module.h>
#include <core/descriptor.h>
#include <map>
#include <string>
#include <vector>
namespace zr {
    namespace sg {
        class Texture;
    };
    namespace core {
        class QuadRenderer : public RenderPassModule {
        public:
            virtual void declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) override;
            virtual void prepare(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) override;
            virtual void execute(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) override;
            virtual CreatePipelineFunc get_pipeline_creator() const override;

            void configure_output_pass(
                const std::string& input_resource,
                const std::string& output_resource = "output_pass_color_output",
                const std::string& output_image = "output_pass_color_output_img");

        protected:
            virtual void prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res);

            void reset_viewport(FgRenderPass& renderpass);
        protected:
            rhi::BufferRef _quad_rhi_buf;
            rhi::BufferRef _quad_rhi_idx_buf;
            std::shared_ptr<sg::Texture> _tex = nullptr;
            rhi::Viewport _viewport;
            bool _declare_output{false};
            std::string _input_resource;
            std::string _output_resource;
            std::string _output_image;
        };

        class QuadPipeline : public Pipeline {
            public:
            QuadPipeline(rhi::RHI& rhi, PipelineFeature feature,
                        const std::map<std::string, std::string>& shader_path_map,
                        const std::vector<rhi::DescriptorBindingInfo>& binding_infos);

            void create_color_blend_state();

            void create_vtx_input_state();

            void create_depth_stencil_state();

            void create_shader_stage();

            protected:
            std::map<std::string, std::string> _shader_path_map;
        };
    };
}
