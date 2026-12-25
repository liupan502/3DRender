#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <glm/mat4x4.hpp>

#include <rhi/rhi.h>
#include <core/render_cache.h>
#include <core/pipeline_manager.h>
#include <core/fg/fg_render_pass.h>

namespace zr {
    namespace sg {
        class Scene;
        class Camera;
    }

    namespace core {

        struct CameraInfo {
            glm::mat4 view_mat{1.0f};
            glm::mat4 proj_mat{1.0f};
        };

        enum class AAOption {
            None = 0,
            Msaa = 1,
            Taa = 2
        };

        struct PassDeclareContext {
            rhi::SwapchainInfo swapchain_info{};
            rhi::SampleCount sample_count{rhi::SampleCount::SC_COUNT_1};
        };

        class RenderPassModule {
        public:
            virtual ~RenderPassModule() = default;

            virtual void declare_pass(FgRenderPass& pass, const PassDeclareContext& ctx) = 0;
            virtual void prepare(const RenderFrameContext& ctx, FgRenderPass& pass,
                                 const PassResources& res) = 0;
            virtual void execute(const RenderFrameContext& ctx, FgRenderPass& pass,
                                 const PassResources& res) = 0;
            virtual CreatePipelineFunc get_pipeline_creator() const = 0;

            inline void set_aa_option(AAOption aa_option) { _aa_option = aa_option; }
            inline AAOption get_aa_option() const { return _aa_option; }

        protected:
            AAOption _aa_option{AAOption::None};
        };
    }
}
