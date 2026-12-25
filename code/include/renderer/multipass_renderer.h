#pragma once
#include <core/fg/frame_graph.h>
#include <rhi/rhi_definitions.h>
#include <rhi/rhi_resource.h>
#include <vector>
#include <memory>
#include <render_context.h>
#include <scenegraph/scene_graph.h>
#include <core/renderers/renderer_interface.h>
#include <engine/view.h>

#ifdef PLATFORM_ANDROID
#include <android/asset_manager.h>
#include <android/native_window.h>
#elif  PLATFORM_GLFW
#include <GLFW/glfw3.h>
#endif

namespace rhi {
    class RHI;
}
namespace zr {
    namespace core {
        class LightRenderer;
        class TaaRenderer;
        class RenderCache;
    }
    class MultiPassRenderer {
        public:
            MultiPassRenderer();
            virtual ~MultiPassRenderer();
            #ifdef PLATFORM_ANDROID
            bool init(AAssetManager* asset_mgr, ANativeWindow* window,
                    rhi::SampleCount sample_count = rhi::SampleCount::SC_COUNT_8);
            #elif  PLATFORM_GLFW
            bool init(GLFWwindow* window,
                    rhi::SampleCount sample_count = rhi::SampleCount::SC_COUNT_8);
            #endif
            
            // Device* device();
            virtual void render_scene(std::shared_ptr<engine::View> view);

            void set_viewport(int offset_x, int offset_y, uint16_t width, uint16_t height);

            void wait_idle();

            rhi::RHI* get_rhi() const { return _rhi.get(); }
            inline std::weak_ptr<RenderContext> getRenderContext() const { return _context; };

        protected:
            virtual bool init_internel(rhi::SampleCount sample_count);

            void prepare_taa(sg::Scene& scene);
        protected:
            void add_main_pass();
            void add_taa_pass();
            void add_bloom_pass();
            void add_color_grading_pass();
            void add_output_pass();

            // sky rendering
            void add_transmittance_pass();
            void add_sky_view_pass();

            std::shared_ptr<core::LightRenderer> get_light_render();
            std::shared_ptr<core::TaaRenderer> get_taa_render();
            

        protected:    
            std::shared_ptr<core::FrameGraph> _fg;
            std::shared_ptr<RenderContext> _context;
            std::unique_ptr<rhi::RHI> _rhi;
            std::unique_ptr<core::RenderCache> _render_cache;
            uint32_t _active_frame{0};
            rhi::SampleCount _sample_count;
            uint32_t _frame_id{0};

            // taa
            core::CameraInfo _camera_info;

            rhi::Viewport _viewport;

            std::map<std::string, std::vector<std::shared_ptr<core::RendererInterface>>> _render_map;
    };
}
