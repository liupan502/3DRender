#pragma once
#include <core/renderers/render_pass_module.h>
#include <core/descriptor.h>
#include <core/shader_layouts.h>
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

            void configure_output_pass(
                const std::string& input_resource,
                const std::string& output_resource = "output_pass_color_output",
                const std::string& output_image = "output_pass_color_output_img");

        protected:
            virtual void prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res);

            std::shared_ptr<Pipeline> acquire_pipeline(
                const RenderFrameContext& ctx, const PassResources& res,
                const std::string& shader_key,
                const std::string& fragment_spv_path,
                const shader_layouts::EngineShaderLayout& layout);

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
            std::vector<uint8_t> _push_constants;
            rhi::ShaderStageType _push_constant_stages{rhi::ShaderStageType::SST_NONE};
        };
    };
}
