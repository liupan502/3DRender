#pragma once
#include <core/pipeline_manager.h>
#include <core/fg/fg_render_pass.h>
#include <core/pipeline_manager.h>
#include <memory>
namespace zr{
    namespace sg{
        class Scene;
    };

    namespace core {
        class FgRenderPass;
        class CommandBuffer;
        class RenderCache;
        struct RenderFrameContext;

        typedef enum AAOption{
            AA_OPTION_NONE,
            AA_OPTION_MSAA,
            AA_OPTION_TAA,
            AA_OPTION_MAX
        } AAOption;

        struct CameraInfo {
            glm::mat4 view_mat;
            glm::mat4 proj_mat;
        };

        class RendererInterface{
        public:
            virtual void prepare_renderpass(const RenderFrameContext& ctx,
                                 FgRenderPass* renderpass, const PassResources& res) = 0;
            virtual void render_scene(const RenderFrameContext& ctx,
                        const PassResources& res) = 0;

            virtual CreatePipelineFunc get_pipeline_creator() = 0;

            inline void set_pipeline_mgr(std::shared_ptr<PipelineManager> mgr) {
                _pipeline_mgr = mgr;
            }

            void set_cmd_buf(std::shared_ptr<CommandBuffer> cmd_buf) { _cmd_buf = cmd_buf; }

            void set_rhi(rhi::RHI* rhi) { _rhi = rhi; }
            void set_render_cache(RenderCache* cache) { _render_cache = cache; }

            std::shared_ptr<PipelineManager> get_pipeline_mgr() {
                if (!_pipeline_mgr && _rhi) {
                    _pipeline_mgr = std::make_shared<PipelineManager>(*_rhi);
                    _pipeline_mgr->set_pipeline_create(get_pipeline_creator());
                }
                return _pipeline_mgr;
            }
            
            inline void set_viewport(rhi::Viewport viewport) { _viewport = viewport; }

            inline void set_aa_option(AAOption aa_option) { _aa_option = aa_option; }

            inline AAOption get_aa_option() const { return _aa_option; }

            inline void set_camera_info(CameraInfo* camera_info) { _camera_info = camera_info; }
        protected:
            rhi::RHI* _rhi{nullptr};
            RenderCache* _render_cache{nullptr};
            std::shared_ptr<PipelineManager> _pipeline_mgr {nullptr};
            std::shared_ptr<CommandBuffer> _cmd_buf {nullptr};
            rhi::Viewport _viewport;
            AAOption _aa_option{AA_OPTION_NONE};
            CameraInfo* _camera_info{nullptr};
        };
    }
}
