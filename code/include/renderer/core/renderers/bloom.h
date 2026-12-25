#pragma once

#include <core/renderers/quad_renderer.h>

namespace zr {
    namespace core {
        class BloomDownSampleRenderer : public QuadRenderer {
            public:
            struct Parameters {
                float level;
                float threshold;
                float inv_highlight;
                Parameters() {
                    level = 0.0f;
                    threshold = 0.0f;
                    inv_highlight = 0.0f;
                };
            };

            public:
            virtual void declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) override;
            virtual CreatePipelineFunc get_pipeline_creator() const override;
            inline void set_parameters(const Parameters& params) {
                _params = params;
            }
            protected:
            virtual void prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) override;

            protected:
            Parameters _params;
            std::shared_ptr<UniformBuffer> _param_uniform_buf;

        };

        class BloomUpSampleRenderer : public QuadRenderer {
            public:
            struct Parameters {
                glm::vec4 resolution;
                float  level;

                Parameters() {
                    resolution = glm::vec4(0.0f);
                    level = 0.0f;
                };
            };

            public:
            virtual void declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) override;
            virtual CreatePipelineFunc get_pipeline_creator() const override;

            inline void set_parameters(const Parameters& params) {
                _params = params;
            }

            inline void set_pass_index(uint32_t pass_index) { _pass_index = pass_index; }
            inline void set_level_count(uint32_t level_count) { _level_count = level_count; }

            protected:
            virtual void prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) override;

            protected:
            Parameters _params;
            std::shared_ptr<UniformBuffer> _param_uniform_buf;
            uint32_t _pass_index{0};
            uint32_t _level_count{4};
        };
        
    };
};
