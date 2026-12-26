#include <core/renderers/color_grading.h>
#include <core/fg/fg_render_pass.h>
#include <core/pipeline_cache.h>
#include <scenegraph/components/material.h>
#include <core/pipeline.h>
#include <core/render_cache.h>
#include <scenegraph/components/texture.h>
#include <cstring>
using namespace zr::core;

void ColorGradingRenderer::declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) {
    const rhi::SwapchainInfo& swapchain_info = ctx.swapchain_info;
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
    renderpass.add_color_output("color_grading_pass_output", info);

    renderpass.add_texture_sample("main_pass_color_output");
    renderpass.add_texture_sample(_bloom_input);
}

void ColorGradingRenderer::prepare_desc(const RenderFrameContext& ctx, FgRenderPass& render_pass,
                                        const PassResources& res) {
    auto& state = render_pass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = acquire_pipeline(
            ctx, res, "color_grading", "shaders/spv/color_grading.frag.spv",
            shader_layouts::color_grading());
        if (state.pipeline) {
            state.descriptor_set = state.pipeline->get_available_desc_set();
        }
    }
    if (!state.descriptor_set) {
        return;
    }

    if (_color_grading_path.size() > 0 && !_color_grading_tex) {
        _color_grading_tex = std::make_shared<sg::SingleLayerTexture>(_color_grading_path, 32, 32, 32, rhi::ColorFormat::R8G8B8A8_SRGB,
            rhi::TextureType::Texture3D);
    }

    if (res.input_textures.size() > 0) {
        if (!state.sampler && ctx.rhi) {
            state.sampler = ctx.rhi->create_sample_state({});
        }
        state.descriptor_set->update_desc_set_texture_named(
            shader_layouts::kColorGradingColor, state.sampler, res.input_textures[0]);
    }

    if (res.input_textures.size() > 1) {
        if (!state.sampler && ctx.rhi) {
            state.sampler = ctx.rhi->create_sample_state({});
        }
        state.descriptor_set->update_desc_set_texture_named(
            shader_layouts::kColorGradingBloom, state.sampler, res.input_textures[1]);
    }

    if (_color_grading_tex && ctx.registry) {
        auto texture = ctx.registry->upload_texture(*_color_grading_tex);
        if (texture.valid()) {
            state.descriptor_set->update_desc_set_texture_named(
                shader_layouts::kColorGradingLut, texture.sampler, texture.texture);
        }
    }

    const float exposure = ctx.world ? ctx.world->exposure : 1.0f;
    _push_constants.resize(sizeof(float));
    std::memcpy(_push_constants.data(), &exposure, sizeof(float));
    _push_constant_stages = rhi::ShaderStageType::SST_FRAGMENT;

    reset_viewport(render_pass);
}

void ColorGradingRenderer::set_color_grading_path(const std::string& path) {
    _color_grading_path = path;
}
