#include <renderer.h>

#include <core/render_cache.h>
#include <core/fg/frame_graph.h>
#include <core/fg/pipeline_profile.h>
#include <core/renderers/render_pass_module.h>
#include <engine/view.h>
#include <rhi/rhi.h>
#include <rhi/rhi_resource.h>
#include <scenegraph/components/camera.h>
#include <scenegraph/scene.h>

#include <glm/vec2.hpp>

#include <memory>
#include <utility>

using namespace zr;

struct Renderer::Impl {
    std::unique_ptr<rhi::RHI> rhi;
    std::unique_ptr<core::RenderCache> render_cache;
    std::shared_ptr<core::RenderGraph> graph;
    std::unique_ptr<core::RenderPipelineProfile> profile;

    core::CameraInfo camera_info;
    uint32_t sample_count{1};
    uint32_t graph_width{0};
    uint32_t graph_height{0};
    uint32_t graph_generation{0};
    uint32_t frame_id{0};
    bool initialized{false};

    void clear_graph() {
        if (graph) {
            graph->reset();
            graph.reset();
        }
    }

    void reset_for_rebuild() {
        clear_graph();
        if (render_cache) {
            render_cache->reset();
        }
        graph_width = 0;
        graph_height = 0;
    }

    bool rebuild_graph(uint32_t width, uint32_t height) {
        if (!rhi || !profile || width == 0 || height == 0) {
            return false;
        }
        rhi->wait_idle();
        reset_for_rebuild();
        graph = std::make_shared<core::RenderGraph>(*rhi);
        if (!render_cache) {
            render_cache = std::make_unique<core::RenderCache>(*rhi);
        }
        camera_info = core::CameraInfo{};

        core::PipelineProfileBuildContext ctx;
        ctx.swapchain_info = rhi->get_swapchain_info();
        ctx.sample_count = static_cast<rhi::SampleCount>(sample_count);
        profile->apply(*graph, ctx);

        graph->bake();
        if (!graph->compiled()) {
            clear_graph();
            return false;
        }
        graph_width = width;
        graph_height = height;
        graph_generation = rhi->swapchain_generation();
        return true;
    }
};

Renderer::Renderer() : _impl(std::make_unique<Impl>()) {}

Renderer::~Renderer() {
    shutdown();
}

bool Renderer::init(const NativeWindowHandle& window, const RendererConfig& config) {
    if (_impl->initialized) {
        shutdown();
    }
    _impl->sample_count = static_cast<uint32_t>(config.samples);
    _impl->frame_id = 0;

    _impl->profile = core::create_pipeline_profile(config.profile, core::PipelineProfileConfig{});
    if (!_impl->profile) {
        return false;
    }

    _impl->rhi = rhi::create_rhi();
    if (!_impl->rhi) {
        return false;
    }
    _impl->rhi->init(window.window);
    _impl->render_cache = std::make_unique<core::RenderCache>(*_impl->rhi);

    const auto swapchain_info = _impl->rhi->get_swapchain_info();
    if (swapchain_info.width > 0 && swapchain_info.height > 0) {
        if (!_impl->rebuild_graph(swapchain_info.width, swapchain_info.height)) {
            shutdown();
            return false;
        }
    }
    _impl->initialized = true;
    return true;
}

void Renderer::shutdown() {
    if (!_impl || !_impl->initialized) {
        if (_impl && (_impl->rhi || _impl->graph || _impl->render_cache)) {
            if (_impl->rhi) {
                _impl->rhi->wait_idle();
            }
            _impl->clear_graph();
            _impl->render_cache.reset();
            _impl->rhi.reset();
        }
        if (_impl) {
            _impl->profile.reset();
        }
        return;
    }
    if (_impl->rhi) {
        _impl->rhi->wait_idle();
    }
    _impl->clear_graph();
    _impl->render_cache.reset();
    _impl->rhi.reset();
    _impl->profile.reset();
    _impl->initialized = false;
}

FrameResult Renderer::render(engine::View& view) {
    if (!_impl || !_impl->initialized || !_impl->rhi) {
        return FrameResult::Failed;
    }
    auto scene = view.get_scene();
    if (!scene) {
        return FrameResult::Failed;
    }

    // Swapchain recreation must happen after graph/renderer resources holding
    // views of the old swapchain images have been released.
    if (_impl->rhi->swapchain_needs_recreate()) {
        if (_impl->graph) {
            _impl->rhi->wait_idle();
            _impl->clear_graph();
        }
        // begin_frame performs the actual recreate and returns false so the next
        // call can rebuild extent-dependent resources for the new swapchain.
        _impl->rhi->begin_frame();
        return FrameResult::Skipped;
    }

    const auto swapchain_info = _impl->rhi->get_swapchain_info();
    if (swapchain_info.width == 0 || swapchain_info.height == 0) {
        return FrameResult::Skipped;
    }

    if (!_impl->graph ||
        _impl->graph_width != swapchain_info.width ||
        _impl->graph_height != swapchain_info.height ||
        _impl->graph_generation != _impl->rhi->swapchain_generation()) {
        if (!_impl->rebuild_graph(swapchain_info.width, swapchain_info.height)) {
            return FrameResult::Failed;
        }
    }

    scene->update();
    scene->pre_frame();

    auto camera = std::dynamic_pointer_cast<sg::PerspectiveCamera>(scene->get_active_camera());
    if (!camera) {
        return FrameResult::Skipped;
    }

    const auto& viewport = view.get_viewport();
    const float aspect = (viewport.width > 0 && viewport.height > 0)
        ? static_cast<float>(viewport.width) / static_cast<float>(viewport.height)
        : static_cast<float>(swapchain_info.width) / static_cast<float>(swapchain_info.height);
    camera->set_aspect_ratio(aspect);
    _impl->camera_info.view_mat = camera->get_view();
    _impl->camera_info.proj_mat = camera->get_projection();

    if (!_impl->rhi->begin_frame()) {
        // A swapchain rebuild may have happened in begin_frame; the next render
        // call will observe the new generation/extent and rebuild graph resources.
        return FrameResult::Skipped;
    }

    _impl->render_cache->upload_scene(*scene);
    _impl->render_cache->update_scene(*scene);
    _impl->graph->execute(*scene, *_impl->render_cache,
                          &_impl->camera_info, _impl->frame_id);

    _impl->rhi->end_frame();
    _impl->rhi->present();
    ++_impl->frame_id;
    return FrameResult::Ok;
}

void Renderer::request_resize(uint32_t width, uint32_t height) {
    if (_impl && _impl->rhi) {
        _impl->rhi->request_swapchain_resize(width, height);
    }
}

void Renderer::wait_idle() {
    if (_impl && _impl->rhi) {
        _impl->rhi->wait_idle();
    }
}

rhi::RHI* Renderer::get_rhi() const {
    return _impl ? _impl->rhi.get() : nullptr;
}

rhi::SwapchainInfo Renderer::get_swapchain_info() const {
    if (!_impl || !_impl->rhi) {
        return {};
    }
    return _impl->rhi->get_swapchain_info();
}
