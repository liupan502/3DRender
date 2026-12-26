#include <core/fg/pipeline_profile.h>
#include <core/fg/frame_graph.h>
#include <core/renderers/render_pass_module.h>
#include <core/renderers/bloom.h>
#include <core/renderers/color_grading.h>
#include <core/renderers/light_renderer.h>
#include <core/renderers/quad_renderer.h>
#include <core/renderers/shadow_renderer.h>
#include <core/renderers/shadow_debug_renderer.h>

#include <glm/vec4.hpp>

using namespace zr::core;

namespace {

class DefaultPipelineProfile : public RenderPipelineProfile {
public:
    explicit DefaultPipelineProfile(PipelineProfileConfig config)
        : _config(std::move(config)) {
        _config.shadow_map_size =
            normalize_shadow_map_resolution(_config.shadow_map_size);
        _config.spot_shadow_map_size =
            normalize_shadow_map_resolution(_config.spot_shadow_map_size);
        _config.point_shadow_map_size =
            normalize_shadow_map_resolution(_config.point_shadow_map_size);
        _config.shadow_max_cascades =
            normalize_shadow_max_cascades(_config.shadow_max_cascades);
        _config.shadow_debug_mode =
            normalize_shadow_debug_mode(_config.shadow_debug_mode);
        _config.shadow_quality =
            normalize_shadow_quality(_config.shadow_quality);
    }

    const std::string& name() const override {
        return _name;
    }

    std::vector<PassModuleDescriptor> build_passes(
            const PipelineProfileBuildContext& ctx) const override {
        std::vector<PassModuleDescriptor> passes;
        // One pass per cascade layer; each writes its own layer of a fixed
        // 4-layer Texture2DArray shadow map.
        for (uint32_t cascade = 0; cascade < kMaxShadowCascades; ++cascade) {
            auto shadow_renderer = std::make_shared<ShadowRenderer>();
            shadow_renderer->set_shadow_type(ShadowLightType::Directional);
            shadow_renderer->set_shadow_map_size(_config.shadow_map_size);
            shadow_renderer->set_cascade_index(cascade);
            passes.push_back({
                "shadow_pass_" + std::to_string(cascade), false, shadow_renderer
            });
        }
        // Fixed-capacity spot shadow array (one pass per slot/layer).
        for (uint32_t slot = 0; slot < kMaxShadowedSpotLights; ++slot) {
            auto shadow_renderer = std::make_shared<ShadowRenderer>();
            shadow_renderer->set_shadow_type(ShadowLightType::Spot);
            shadow_renderer->set_shadow_map_size(_config.spot_shadow_map_size);
            shadow_renderer->set_spot_slot(slot);
            passes.push_back({
                "shadow_spot_pass_" + std::to_string(slot), false,
                shadow_renderer
            });
        }
        // Fixed-capacity point cube array (six face passes per cube slot).
        if (_config.enable_point_shadows) {
            for (uint32_t cube = 0; cube < kMaxShadowedPointLights; ++cube) {
                for (uint32_t face = 0; face < kPointShadowFaceCount; ++face) {
                    auto shadow_renderer = std::make_shared<ShadowRenderer>();
                    shadow_renderer->set_shadow_type(ShadowLightType::Point);
                    shadow_renderer->set_shadow_map_size(
                        _config.point_shadow_map_size);
                    shadow_renderer->set_point_slot(cube, face);
                    passes.push_back({
                        "shadow_point_pass_" + std::to_string(cube) + "_" +
                            std::to_string(face),
                        false, shadow_renderer
                    });
                }
            }
        }
        auto main_renderer = std::make_shared<LightRenderer>();
        main_renderer->set_spot_shadow_inputs(true);
        main_renderer->set_point_shadow_inputs(_config.enable_point_shadows);
        passes.push_back({"main_pass", false, main_renderer});

        const uint32_t levels = _config.bloom_downsample_levels;
        const uint32_t width = ctx.swapchain_info.width / 2;
        const uint32_t height = ctx.swapchain_info.height / 2;

        for (uint32_t i = 0; i < levels; ++i) {
            auto renderer = std::make_shared<BloomDownSampleRenderer>();
            BloomDownSampleRenderer::Parameters params{};
            params.level = static_cast<float>(i);
            params.inv_highlight = _config.bloom_inv_highlight;
            params.threshold = _config.bloom_threshold;
            renderer->set_parameters(params);
            passes.push_back({
                "bloom_down_sample_" + std::to_string(i),
                false,
                renderer
            });
        }

        for (uint32_t i = 0; i < levels; ++i) {
            const uint32_t target_level = levels - i - 1;
            auto renderer = std::make_shared<BloomUpSampleRenderer>();
            BloomUpSampleRenderer::Parameters params{};
            params.level = static_cast<float>(target_level);
            params.resolution[2] = 1.0f / static_cast<float>(width >> target_level);
            params.resolution[3] = 1.0f / static_cast<float>(height >> target_level);
            renderer->set_parameters(params);
            renderer->set_pass_index(i);
            renderer->set_level_count(levels);
            passes.push_back({
                "bloom_up_sample_" + std::to_string(i),
                false,
                renderer
            });
        }

        const std::string bloom_output = levels > 0
            ? "bloom_upsample_pass_color_output" + std::to_string(levels - 1)
            : "main_pass_color_output";
        const std::string grading_output = "color_grading_pass_output";

        if (_config.enable_color_grading) {
            auto renderer = std::make_shared<ColorGradingRenderer>();
            renderer->set_color_grading_path(_config.color_grading_path);
            renderer->set_bloom_input_resource(bloom_output);
            passes.push_back({"color_grading_pass", false, renderer});
        }

        std::string scene_output = _config.enable_color_grading
            ? grading_output : bloom_output;
        if (_config.shadow_debug_mode == ShadowDebugMode::AtlasPreview) {
            passes.push_back({
                "shadow_debug_pass", false, std::make_shared<ShadowDebugRenderer>()
            });
            scene_output = ShadowDebugRenderer::kShadowDebugColorResource;
        }

        auto output = std::make_shared<QuadRenderer>();
        output->configure_output_pass(scene_output);
        passes.push_back({"output_pass", true, output});

        return passes;
    }

private:
    std::string _name{"default"};
    PipelineProfileConfig _config;
};

} // namespace

void RenderPipelineProfile::apply(RenderGraph& graph,
                                  const PipelineProfileBuildContext& ctx) const {
    PassDeclareContext declare_ctx{ctx.swapchain_info, ctx.sample_count};
    for (auto& desc : build_passes(ctx)) {
        auto pass = graph.add_pass(desc.pass_name, desc.is_swapchain);
        pass->set_module(desc.module);
        if (desc.module) {
            desc.module->declare_pass(*pass, declare_ctx);
        }
    }
}

std::unique_ptr<RenderPipelineProfile> zr::core::create_pipeline_profile(
        const std::string& name, const PipelineProfileConfig& config) {
    if (name.empty() || name == "default") {
        return std::make_unique<DefaultPipelineProfile>(config);
    }
    return nullptr;
}
