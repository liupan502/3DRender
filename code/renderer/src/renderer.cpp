#include <renderer.h>

#include <core/render_cache.h>
#include <core/fg/frame_graph.h>
#include <core/renderers/bloom.h>
#include <core/renderers/color_grading.h>
#include <core/renderers/light_renderer.h>
#include <core/renderers/quad_renderer.h>
#include <core/renderers/renderer_interface.h>
#include <core/renderers/taa_renderer.h>
#include <engine/view.h>
#include <rhi/rhi.h>
#include <rhi/rhi_resource.h>
#include <scenegraph/components/camera.h>
#include <scenegraph/scene.h>

#include <glm/vec2.hpp>

#include <map>
#include <memory>
#include <string>
#include <sstream>
#include <utility>
#include <vector>

using namespace zr;

namespace {

struct ImplPassRegistry {
    std::map<std::string, std::vector<std::shared_ptr<core::RendererInterface>>> renderers;
};

} // namespace

struct Renderer::Impl {
    std::unique_ptr<rhi::RHI> rhi;
    std::unique_ptr<core::RenderCache> render_cache;
    std::shared_ptr<core::RenderGraph> graph;

    core::CameraInfo camera_info;
    ImplPassRegistry registry;
    uint32_t sample_count{1};
    uint32_t graph_width{0};
    uint32_t graph_height{0};
    uint32_t graph_generation{0};
    uint32_t frame_id{0};
    bool initialized{false};

    std::shared_ptr<core::LightRenderer> get_light_render() {
        auto it = registry.renderers.find("light_render");
        if (it == registry.renderers.end() || it->second.empty()) {
            return nullptr;
        }
        return std::dynamic_pointer_cast<core::LightRenderer>(it->second[0]);
    }

    void clear_graph() {
        registry.renderers.clear();
        if (graph) {
            graph->reset();
            graph.reset();
        }
    }

    void reset_for_rebuild() {
        registry.renderers.clear();
        if (graph) {
            graph->reset();
            graph.reset();
        }
        if (render_cache) {
            render_cache->reset();
        }
        graph_width = 0;
        graph_height = 0;
    }

    void add_main_pass(rhi::SampleCount samples) {
        auto main_pass = graph->add_pass("main_pass", false);
        core::FgRenderpassSetupData setup;
        setup.renderer_interface = std::make_shared<core::LightRenderer>();
        setup.renderer_interface->set_aa_option(core::AA_OPTION_TAA);
        setup.renderer_interface->set_camera_info(&camera_info);
        main_pass->set_setup_data(setup);
        registry.renderers["light_render"] = {setup.renderer_interface};

        const rhi::SwapchainInfo swapchain_info = rhi->get_swapchain_info();

        rhi::AttachmentInfo color_output_info{};
        color_output_info.fmt = rhi::ColorFormat::R8G8B8A8_SRGB;
        color_output_info.depth = 1;
        color_output_info.width = swapchain_info.width;
        color_output_info.height = swapchain_info.height;
        color_output_info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
        if (samples != rhi::SampleCount::SC_COUNT_1) {
            color_output_info.img_usage |= rhi::TextureCreateFlagBit::Memoryless;
        }
        color_output_info.layer = 0;
        color_output_info.level = 0;
        color_output_info.samples = samples;
        color_output_info.color_clear_val = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
        color_output_info.is_reused = false;
        color_output_info.img_name = "main_pass_color_output_img";

        std::string pass_name = "main_pass_color_output";
        if (samples != rhi::SampleCount::SC_COUNT_1) {
            pass_name = "tmp_main_pass_color_output";
        } else {
            color_output_info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
        }
        main_pass->add_color_output(pass_name, color_output_info);

        rhi::AttachmentInfo velocity_output_info{};
        velocity_output_info.fmt = rhi::ColorFormat::R16G16_SFLOAT;
        velocity_output_info.depth = 1;
        velocity_output_info.width = swapchain_info.width;
        velocity_output_info.height = swapchain_info.height;
        velocity_output_info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
        velocity_output_info.layer = 0;
        velocity_output_info.level = 0;
        velocity_output_info.samples = samples;
        velocity_output_info.color_clear_val = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);
        velocity_output_info.is_reused = false;
        velocity_output_info.img_name = "main_pass_velocity_output_img";
        velocity_output_info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
        main_pass->add_color_output("main_pass_velocity_output", velocity_output_info);

        if (samples != rhi::SampleCount::SC_COUNT_1) {
            auto resolved_output_info = color_output_info;
            resolved_output_info.samples = rhi::SampleCount::SC_COUNT_1;
            resolved_output_info.color_clear_val = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
            resolved_output_info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
            resolved_output_info.img_name = "main_pass_resloved_output_img";
            main_pass->add_reslove_output("main_pass_color_output", resolved_output_info);
        }

        auto depth_stencil_info = color_output_info;
        depth_stencil_info.fmt = rhi::ColorFormat::D32_SFLOAT;
        depth_stencil_info.img_usage = rhi::TextureCreateFlagBit::DepthStencilTargetable | 0;
        depth_stencil_info.depth_clear_val = 1.0f;
        depth_stencil_info.stencil_clear_val = 0;
        depth_stencil_info.store_op = rhi::AttachmentStoreOp::ASO_DONT_CARE;
        depth_stencil_info.img_name = "main_pass_depth_stencil_output_img";
        depth_stencil_info.is_reused = false;
        main_pass->add_depth_stencil_output("main_pass_depth_stencil_output",
                                            depth_stencil_info);
    }

    void add_bloom_pass() {
        constexpr uint8_t level = 4;
        const rhi::SwapchainInfo swapchain_info = rhi->get_swapchain_info();
        const uint16_t width = static_cast<uint16_t>(swapchain_info.width / 2);
        const uint16_t height = static_cast<uint16_t>(swapchain_info.height / 2);
        std::stringstream ss;

        for (uint8_t i = 0; i < level; i++) {
            ss.str("");
            ss << "bloom_down_sample_" << static_cast<int>(i);
            auto pass = graph->add_pass(ss.str());
            core::FgRenderpassSetupData setup;
            auto renderer = std::make_shared<core::BloomDownSampleRenderer>();
            core::BloomDownSampleRenderer::Parameters params{};
            params.level = i;
            params.inv_highlight = 0.05f;
            params.threshold = 1.0f;
            renderer->set_parameters(params);
            setup.renderer_interface = renderer;
            pass->set_setup_data(setup);

            rhi::AttachmentInfo info{};
            info.fmt = rhi::ColorFormat::B10G11R11_UFLOAT_PACK32;
            info.depth = 1;
            info.width = width >> i;
            info.height = height >> i;
            info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
            info.layer = 0;
            info.level = 0;
            info.samples = rhi::SampleCount::SC_COUNT_1;
            info.color_clear_val = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
            info.img_name = "bloom_downsample_pass_color_output_img" + std::to_string(i);
            ss.str("");
            ss << "bloom_downsample_pass_color_output" << std::to_string(i);
            pass->add_color_output(ss.str(), info);

            std::string sample_name;
            if (i == 0) {
                sample_name = "main_pass_color_output";
            } else {
                ss.str("");
                ss << "bloom_downsample_pass_color_output" << std::to_string(i - 1);
                sample_name = ss.str();
            }
            pass->add_texture_sample(sample_name);
        }

        for (uint8_t i = 0; i < level; i++) {
            ss.str("");
            ss << "bloom_up_sample_" << static_cast<int>(i);
            auto pass = graph->add_pass(ss.str());
            core::FgRenderpassSetupData setup;
            auto renderer = std::make_shared<core::BloomUpSampleRenderer>();
            core::BloomUpSampleRenderer::Parameters params{};
            params.level = (level - i - 1);
            params.resolution[2] = (1.0f / (width >> (level - i - 1)));
            params.resolution[3] = (1.0f / (height >> (level - i - 1)));
            renderer->set_parameters(params);
            setup.renderer_interface = renderer;
            pass->set_setup_data(setup);

            rhi::AttachmentInfo info{};
            info.fmt = rhi::ColorFormat::B10G11R11_UFLOAT_PACK32;
            info.depth = 1;
            info.width = width >> (level - i - 1);
            info.height = height >> (level - i - 1);
            info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
            info.layer = 0;
            info.level = 0;
            info.samples = rhi::SampleCount::SC_COUNT_1;
            info.color_clear_val = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
            info.img_name = "bloom_upsample_pass_color_output_img" + std::to_string(i);
            ss.str("");
            ss << "bloom_upsample_pass_color_output" << std::to_string(i);
            pass->add_color_output(ss.str(), info);

            std::string sample_name;
            if (i == 0) {
                sample_name = "bloom_downsample_pass_color_output3";
            } else {
                ss.str("");
                ss << "bloom_upsample_pass_color_output" << std::to_string(i - 1);
                sample_name = ss.str();
            }
            pass->add_texture_sample(sample_name);
        }
    }

    void add_color_grading_pass() {
        auto pass = graph->add_pass("color_grading_pass", false);
        core::FgRenderpassSetupData setup;
        auto renderer = std::make_shared<core::ColorGradingRenderer>();
        renderer->set_color_grading_path("shaders/color_grading.bin");
        setup.renderer_interface = renderer;
        pass->set_setup_data(setup);

        const rhi::SwapchainInfo swapchain_info = rhi->get_swapchain_info();
        rhi::AttachmentInfo info{};
        info.fmt = rhi::ColorFormat::R8G8B8A8_SRGB;
        info.depth = 1;
        info.width = swapchain_info.width;
        info.height = swapchain_info.height;
        info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
        info.layer = 0;
        info.level = 0;
        info.samples = rhi::SampleCount::SC_COUNT_1;
        info.color_clear_val = glm::vec4(1.0f, 0.0f, 1.0f, 1.0f);
        info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
        info.img_name = "color_grading_output_img";
        pass->add_color_output("color_grading_pass_output", info);

        pass->add_texture_sample("main_pass_color_output");
        pass->add_texture_sample("bloom_upsample_pass_color_output3");
    }

    void add_output_pass() {
        auto pass = graph->add_pass("output_pass", true);
        core::FgRenderpassSetupData setup;
        setup.renderer_interface = std::make_shared<core::QuadRenderer>();
        pass->set_setup_data(setup);
        pass->add_texture_sample("color_grading_pass_output");

        const rhi::SwapchainInfo swapchain_info = rhi->get_swapchain_info();
        rhi::AttachmentInfo info{};
        info.fmt = (swapchain_info.format == rhi::ColorFormat::B8G8R8A8_SRGB)
            ? rhi::ColorFormat::B8G8R8A8_SRGB
            : rhi::ColorFormat::R8G8B8A8_SRGB;
        info.depth = 1;
        info.width = swapchain_info.width;
        info.height = swapchain_info.height;
        info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
        info.layer = 0;
        info.level = 0;
        info.samples = rhi::SampleCount::SC_COUNT_1;
        info.color_clear_val = glm::vec4(1.0f, 0.0f, 1.0f, 1.0f);
        info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
        info.img_name = "output_pass_color_output_img";
        pass->add_color_output("output_pass_color_output", info);
    }

    bool rebuild_graph(uint32_t width, uint32_t height) {
        if (!rhi || width == 0 || height == 0) {
            return false;
        }
        rhi->wait_idle();
        reset_for_rebuild();
        graph = std::make_shared<core::RenderGraph>(*rhi);
        if (!render_cache) {
            render_cache = std::make_unique<core::RenderCache>(*rhi);
        }
        camera_info = core::CameraInfo{};

        add_main_pass(static_cast<rhi::SampleCount>(sample_count));
        add_bloom_pass();
        add_color_grading_pass();
        add_output_pass();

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

    void prepare_taa(sg::Scene& scene) {
        auto camera = scene.get_active_camera();
        if (!camera) {
            return;
        }
        camera_info.proj_mat = camera->get_projection();
        camera_info.view_mat = camera->get_view();

        auto taa = std::dynamic_pointer_cast<core::TaaRenderer>(
            [&]() -> std::shared_ptr<core::RendererInterface> {
                auto it = registry.renderers.find("taa_render");
                if (it == registry.renderers.end() || it->second.empty()) {
                    return nullptr;
                }
                return it->second[0];
            }());
        if (!taa) {
            return;
        }

        glm::vec2 jitter = core::TaaRenderer::halton(frame_id) - glm::vec2(0.5f);
        glm::vec2 size = 2.0f / glm::vec2(graph_width, graph_height);
        jitter *= size;
        camera_info.proj_mat[2].x -= jitter.x;
        camera_info.proj_mat[2].y -= jitter.y;
        taa->set_jitter(jitter);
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
        return;
    }
    if (_impl->rhi) {
        _impl->rhi->wait_idle();
    }
    _impl->clear_graph();
    _impl->render_cache.reset();
    _impl->rhi.reset();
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
    _impl->prepare_taa(*scene);

    if (!_impl->rhi->begin_frame()) {
        // A swapchain rebuild may have happened in begin_frame; the next render
        // call will observe the new generation/extent and rebuild graph resources.
        return FrameResult::Skipped;
    }

    _impl->render_cache->upload_scene(*scene);
    _impl->render_cache->update_scene(*scene);
    _impl->graph->execute(*scene, *_impl->render_cache);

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
