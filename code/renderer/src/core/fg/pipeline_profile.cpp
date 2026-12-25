#include <core/fg/pipeline_profile.h>
#include <core/fg/frame_graph.h>
#include <core/renderers/render_pass_module.h>
#include <core/renderers/bloom.h>
#include <core/renderers/color_grading.h>
#include <core/renderers/light_renderer.h>
#include <core/renderers/quad_renderer.h>

#include <glm/vec4.hpp>

using namespace zr::core;

namespace {

class DefaultPipelineProfile : public RenderPipelineProfile {
public:
    explicit DefaultPipelineProfile(PipelineProfileConfig config) : _config(std::move(config)) {}

    const std::string& name() const override {
        return _name;
    }

    std::vector<PassModuleDescriptor> build_passes(
            const PipelineProfileBuildContext& ctx) const override {
        std::vector<PassModuleDescriptor> passes;
        passes.push_back({"main_pass", false, std::make_shared<LightRenderer>()});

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

        auto output = std::make_shared<QuadRenderer>();
        output->configure_output_pass(
            _config.enable_color_grading ? grading_output : bloom_output);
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
