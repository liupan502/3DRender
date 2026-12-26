#include <engine/view.h>
#include <scenegraph/components/camera.h>

namespace zr {
namespace engine {

void View::set_camera(std::shared_ptr<sg::Camera> camera) {
    _camera = camera;
}

std::shared_ptr<sg::Camera> View::get_camera() const {
    return _camera;
}

void View::set_scene(std::shared_ptr<sg::Scene> scene) {
    _scene = scene;
}

std::shared_ptr<sg::Scene> View::get_scene() const {
    return _scene;
}

void View::set_viewport(const rhi::Viewport& viewport) {
    _viewport = viewport;
}

void View::set_viewport(int32_t left, int32_t top, uint32_t width, uint32_t height) {
    _viewport.left = left;
    _viewport.top = top;
    _viewport.width = width;
    _viewport.height = height;
}

const rhi::Viewport& View::get_viewport() const {
    return _viewport;
}

uint32_t View::get_width() const {
    return _viewport.width;
}

uint32_t View::get_height() const {
    return _viewport.height;
}

float View::get_aspect_ratio() const {
    if (_viewport.height == 0) {
        return 1.0f;
    }
    return static_cast<float>(_viewport.width) / static_cast<float>(_viewport.height);
}

void View::set_render_target(rhi::RenderTargetRef target) {
    _render_target = target;
}

rhi::RenderTargetRef View::get_render_target() const {
    return _render_target;
}

void View::set_clear_color(const glm::vec4& color) {
    _clear_color = color;
}

const glm::vec4& View::get_clear_color() const {
    return _clear_color;
}

void View::set_exposure(float exposure) {
    _exposure = exposure;
}

float View::get_exposure() const {
    return _exposure;
}

void View::update() {
    if (!_camera) {
        return;
    }
    auto perspective_camera = std::dynamic_pointer_cast<sg::PerspectiveCamera>(_camera);
    if (perspective_camera) {
        perspective_camera->set_aspect_ratio(get_aspect_ratio());
    }
}

glm::mat4 View::get_view_matrix() const {
    if (!_camera) {
        return glm::mat4(1.0f);
    }
    return _camera->get_view();
}

glm::mat4 View::get_proj_matrix() const {
    if (!_camera) {
        return glm::mat4(1.0f);
    }
    return _camera->get_projection();
}

}
}
