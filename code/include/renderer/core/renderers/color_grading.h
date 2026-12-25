#pragma once

#include <core/renderers/quad_renderer.h>

namespace zr
{
    namespace sg{
        class Texture;
    };
    namespace core {
        class ColorGradingRenderer : public QuadRenderer {
            public:
            virtual void declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) override;
            virtual CreatePipelineFunc get_pipeline_creator() const override;

            // dim_size should be 32;
            void set_color_grading_path(const std::string& path);
            void set_bloom_input_resource(const std::string& name) { _bloom_input = name; }

            protected:
            virtual void prepare_desc(const RenderFrameContext& ctx, FgRenderPass& render_pass, const PassResources& res) override;

            std::shared_ptr<sg::Texture> _color_grading_tex;

            std::string _color_grading_path;
            std::string _bloom_input{"bloom_upsample_pass_color_output3"};
        };
    };
} // namespace zr
