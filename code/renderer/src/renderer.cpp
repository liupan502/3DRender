#include <renderer.h>

#include <core/render_cache.h>
#include <core/asset_manager.h>
#include <platform/platform.h>
#include <platform/virtual_file_system.h>
#include <utils/file_helper.h>
#include <core/render_world.h>
#include <core/pipeline_cache.h>
#include <core/fg/frame_graph.h>
#include <core/fg/pipeline_profile.h>
#include <core/renderers/render_pass_module.h>
#include <engine/view.h>
#include <rhi/rhi.h>
#include <rhi/rhi_resource.h>
#include <scenegraph/components/camera.h>
#include <scenegraph/scene.h>
#include <utils/log.h>

#include <glm/vec2.hpp>

#include <memory>
#include <utility>

using namespace zr;

struct Renderer::Impl {
    std::unique_ptr<rhi::RHI> rhi;
    platform::PlatformContext platform_context;
    std::shared_ptr<platform::VirtualFileSystem> vfs;
    std::unique_ptr<platform::VirtualFileSystem::Scope> vfs_scope;
    std::unique_ptr<core::AssetManager> asset_manager;
    std::unique_ptr<core::PipelineCache> pipeline_cache;
    std::unique_ptr<core::RenderResourceRegistry> registry;
    std::shared_ptr<core::RenderGraph> graph;
    std::unique_ptr<core::RenderPipelineProfile> profile;

    core::RenderWorldExtractor extractor;
    core::RenderWorld render_world;

    core::CameraInfo camera_info;
    core::PipelineProfileConfig profile_config;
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
        if (registry) {
            registry->reset();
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
        if (pipeline_cache) {
            graph->set_pipeline_cache(pipeline_cache.get());
        }
        if (!registry) {
            registry = std::make_unique<core::RenderResourceRegistry>(*rhi);
        }
        if (registry) {
            registry->set_asset_manager(asset_manager.get());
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
    return init(platform::make_platform_context(window.window,
                                                window.asset_manager,
                                                config.asset_base_dir),
                config);
}

bool Renderer::init(const platform::PlatformContext& context,
                    const RendererConfig& config) {
    if (_impl->initialized) {
        shutdown();
    }
    _impl->sample_count = static_cast<uint32_t>(config.samples);
    _impl->frame_id = 0;

    platform::PlatformContext effective = context;
    if (effective.asset_root.empty()) {
        effective.asset_root = !config.asset_base_dir.empty()
            ? config.asset_base_dir
            : utils::FileHelper::assert_base_dir;
    }
    _impl->platform_context = effective;
    _impl->vfs = platform::VirtualFileSystem::create(
        effective.asset_manager, effective.asset_root);
    _impl->vfs_scope =
        std::make_unique<platform::VirtualFileSystem::Scope>(_impl->vfs);
    _impl->asset_manager = std::make_unique<core::AssetManager>(_impl->vfs);

    _impl->profile_config = core::PipelineProfileConfig{};
    const uint32_t shadow_map_size =
        core::normalize_shadow_map_resolution(config.shadow_map_size);
    const uint32_t spot_shadow_map_size =
        core::normalize_shadow_map_resolution(config.spot_shadow_map_size);
    const uint32_t point_shadow_map_size =
        core::normalize_shadow_map_resolution(config.point_shadow_map_size);
    if (shadow_map_size != config.shadow_map_size ||
        spot_shadow_map_size != config.spot_shadow_map_size ||
        point_shadow_map_size != config.point_shadow_map_size) {
        LOGW("shadow map resolution exceeds %u; clamping",
             core::kMaxShadowMapResolution);
    }
    const uint32_t shadow_max_cascades =
        core::normalize_shadow_max_cascades(config.shadow_max_cascades);
    const core::ShadowDebugMode shadow_debug_mode =
        core::normalize_shadow_debug_mode(config.shadow_debug_mode);
    if (shadow_debug_mode != config.shadow_debug_mode) {
        LOGW("invalid shadow debug mode; falling back to Off");
    }
    core::ShadowQuality shadow_quality =
        core::normalize_shadow_quality(config.shadow_quality);
    if (shadow_quality != config.shadow_quality) {
        LOGW("invalid shadow quality preset; falling back to PCF");
    }
    _impl->profile_config.shadow_map_size = shadow_map_size;
    _impl->profile_config.spot_shadow_map_size = spot_shadow_map_size;
    _impl->profile_config.point_shadow_map_size = point_shadow_map_size;
    _impl->profile_config.shadow_max_cascades = shadow_max_cascades;
    _impl->profile_config.shadow_debug_mode = shadow_debug_mode;
    _impl->profile_config.shadow_quality = shadow_quality;
    _impl->extractor.set_shadow_map_size(shadow_map_size);
    _impl->extractor.set_spot_shadow_map_size(spot_shadow_map_size);
    _impl->extractor.set_point_shadow_map_size(point_shadow_map_size);
    _impl->extractor.set_shadow_max_cascades(shadow_max_cascades);
    _impl->extractor.set_shadow_debug_mode(shadow_debug_mode);
    _impl->extractor.set_shadow_quality(shadow_quality);

    _impl->rhi = rhi::create_rhi();
    if (!_impl->rhi) {
        shutdown();
        return false;
    }
    _impl->rhi->set_pipeline_cache_path(config.pipeline_cache_path);
    _impl->rhi->init(_impl->platform_context);

    const bool point_shadows_supported =
        _impl->rhi->supports_image_cube_array();
    if (!point_shadows_supported) {
        LOGW("imageCubeArray unsupported; point light shadow passes and "
             "sampling disabled (material shaders still declare cube-array "
             "samplers; see docs/shadow-system.md)");
    }
    _impl->profile_config.enable_point_shadows = point_shadows_supported;
    _impl->extractor.set_point_shadows_enabled(point_shadows_supported);
    _impl->profile = core::create_pipeline_profile(config.profile, _impl->profile_config);
    if (!_impl->profile) {
        shutdown();
        return false;
    }

    _impl->pipeline_cache = std::make_unique<core::PipelineCache>(
        _impl->rhi.get(), _impl->vfs.get());
    _impl->registry = std::make_unique<core::RenderResourceRegistry>(*_impl->rhi);
    _impl->registry->set_asset_manager(_impl->asset_manager.get());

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
    if (!_impl) {
        return;
    }
    if (_impl->rhi) {
        _impl->rhi->wait_idle();
    }
    if (_impl->asset_manager) {
        _impl->asset_manager->release_all_gpu();
    }
    _impl->clear_graph();
    _impl->pipeline_cache.reset();
    _impl->registry.reset();
    if (_impl->asset_manager) {
        _impl->asset_manager->shutdown();
        _impl->asset_manager.reset();
    }
    _impl->rhi.reset();
    _impl->vfs_scope.reset();
    _impl->vfs.reset();
    _impl->platform_context = platform::PlatformContext{};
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

    // Scene lifecycle runs before extraction; the renderer never mutates scene
    // components from here on.
    scene->update();
    scene->pre_frame();

    std::shared_ptr<sg::Camera> camera = view.get_camera();
    if (!camera) {
        camera = scene->get_active_camera();
    }
    if (!camera) {
        return FrameResult::Skipped;
    }

    auto output_target = view.get_render_target();
    const rhi::Viewport requested_viewport = view.get_viewport();
    rhi::Viewport effective_viewport = requested_viewport;
    if (effective_viewport.width == 0 || effective_viewport.height == 0) {
        uint32_t fallback_width = swapchain_info.width;
        uint32_t fallback_height = swapchain_info.height;
        if (output_target) {
            const auto target_extent = output_target->get_extent();
            if (target_extent.width > 0 && target_extent.height > 0) {
                fallback_width = target_extent.width;
                fallback_height = target_extent.height;
            }
        }
        effective_viewport.left = 0;
        effective_viewport.top = 0;
        effective_viewport.width = fallback_width;
        effective_viewport.height = fallback_height;
    }

    _impl->extractor.extract(*scene, camera.get(), effective_viewport,
                             _impl->frame_id, _impl->render_world);
    _impl->render_world.clear_color = view.get_clear_color();
    _impl->render_world.exposure = view.get_exposure();
    _impl->camera_info.view_mat = _impl->render_world.camera.view_mat;
    _impl->camera_info.proj_mat = _impl->render_world.camera.proj_mat;

    if (!_impl->rhi->begin_frame()) {
        // A swapchain rebuild may have happened in begin_frame; the next render
        // call will observe the new generation/extent and rebuild graph resources.
        return FrameResult::Skipped;
    }

    _impl->registry->prepare(_impl->render_world);
    _impl->rhi->flush_uploads(false);

    rhi::Viewport output_viewport{};
    if (requested_viewport.width > 0 && requested_viewport.height > 0) {
        output_viewport = requested_viewport;
    }
    _impl->graph->execute(_impl->render_world, *_impl->registry,
                          &_impl->camera_info, _impl->frame_id,
                          output_viewport, output_target);
    _impl->registry->commit_frame(_impl->render_world);

    if (output_target) {
        // The final output did not touch the acquired swapchain image; move it
        // to present layout so presenting the frame stays validation-clean.
        if (auto swapchain_texture = _impl->rhi->get_swapchain_texture()) {
            _impl->rhi->transition_texture(swapchain_texture,
                                           rhi::TextureLayout::Undefined,
                                           rhi::TextureLayout::Present);
        }
    }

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

platform::VirtualFileSystem* Renderer::get_vfs() const {
    return _impl ? _impl->vfs.get() : nullptr;
}

core::AssetManager* Renderer::get_asset_manager() const {
    return _impl ? _impl->asset_manager.get() : nullptr;
}
