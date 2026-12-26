#pragma once

#include <memory>
#include <cstdint>

#define GLM_FORCE_RADIANS
#include <glm/glm.hpp>

#include <rhi/rhi.h>

namespace zr {
    namespace sg {
        class Camera;
        class PerspectiveCamera;
        class Scene;
    }

    namespace engine {

        class View {
        public:
            View() = default;
            virtual ~View() = default;

            void set_camera(std::shared_ptr<sg::Camera> camera);
            std::shared_ptr<sg::Camera> get_camera() const;

            void set_scene(std::shared_ptr<sg::Scene> scene);
            std::shared_ptr<sg::Scene> get_scene() const;

            void set_viewport(const rhi::Viewport& viewport);
            void set_viewport(int32_t left, int32_t top, uint32_t width, uint32_t height);
            const rhi::Viewport& get_viewport() const;

            uint32_t get_width() const;
            uint32_t get_height() const;
            float get_aspect_ratio() const;

            void set_render_target(rhi::RenderTargetRef target);
            rhi::RenderTargetRef get_render_target() const;

            void set_clear_color(const glm::vec4& color);
            const glm::vec4& get_clear_color() const;

            void set_exposure(float exposure);
            float get_exposure() const;

            // sync viewport aspect ratio into PerspectiveCamera
            void update();

            glm::mat4 get_view_matrix() const;
            glm::mat4 get_proj_matrix() const;

        private:
            std::shared_ptr<sg::Camera> _camera;
            std::shared_ptr<sg::Scene> _scene;
            rhi::Viewport _viewport{};
            rhi::RenderTargetRef _render_target;
            glm::vec4 _clear_color{1.0f, 1.0f, 1.0f, 1.0f};
            float _exposure{1.0f};
        };

    }
}
