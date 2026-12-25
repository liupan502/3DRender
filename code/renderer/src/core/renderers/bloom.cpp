#include <core/renderers/bloom.h>
#include <core/fg/fg_render_pass.h>
#include <core/pipeline_cache.h>
#include <scenegraph/components/material.h>
#include <core/buffer.h>
#include <core/descriptor.h>
#include <rhi/rhi.h>

#include <cstring>

using namespace zr::core;

void BloomDownSampleRenderer::declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) {
    const uint32_t level = static_cast<uint32_t>(_params.level);
    const uint32_t width = ctx.swapchain_info.width / 2;
    const uint32_t height = ctx.swapchain_info.height / 2;

    rhi::AttachmentInfo info{};
    info.fmt = rhi::ColorFormat::B10G11R11_UFLOAT_PACK32;
    info.depth = 1;
    info.width = width >> level;
    info.height = height >> level;
    info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
    info.layer = 0;
    info.level = 0;
    info.samples = rhi::SampleCount::SC_COUNT_1;
    info.color_clear_val = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
    info.img_name = "bloom_downsample_pass_color_output_img" + std::to_string(level);
    renderpass.add_color_output(
        "bloom_downsample_pass_color_output" + std::to_string(level), info);

    const std::string sample_name = (level == 0)
        ? std::string("main_pass_color_output")
        : "bloom_downsample_pass_color_output" + std::to_string(level - 1);
    renderpass.add_texture_sample(sample_name);
}

void BloomDownSampleRenderer::prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass,
                                           const PassResources& res) {
    auto& state = renderpass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = acquire_pipeline(
            ctx, res, "bloom_downsample", "shaders/spv/bloom_downsample.frag.spv",
            shader_layouts::bloom_downsample());
        if (state.pipeline) {
            state.descriptor_set = state.pipeline->get_available_desc_set();
        }
    }
    if (!state.descriptor_set) {
        return;
    }

    if (!res.input_textures.empty()) {
        if (!state.sampler && ctx.rhi) {
            rhi::SampleStateCreateInfo sampler_ci{};
            sampler_ci.address_u = rhi::SAM_CLAMP_EDGE;
            sampler_ci.address_v = rhi::SAM_CLAMP_EDGE;
            state.sampler = ctx.rhi->create_sample_state(sampler_ci);
        }
        state.descriptor_set->update_desc_set_texture_named(
            shader_layouts::kBloomSourceTexture, state.sampler, res.input_textures[0]);
    }

    // Bloom parameters travel as push constants (12 bytes = 3 floats).
    static_assert(sizeof(Parameters) == 12, "BloomDownSampleRenderer::Parameters layout changed");
    _push_constants.resize(sizeof(Parameters));
    std::memcpy(_push_constants.data(), &_params, sizeof(Parameters));
    _push_constant_stages = rhi::ShaderStageType::SST_FRAGMENT;

    reset_viewport(renderpass);
}

void BloomUpSampleRenderer::declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) {
    const uint32_t level = static_cast<uint32_t>(_params.level);
    const uint32_t width = ctx.swapchain_info.width / 2;
    const uint32_t height = ctx.swapchain_info.height / 2;

    rhi::AttachmentInfo info{};
    info.fmt = rhi::ColorFormat::B10G11R11_UFLOAT_PACK32;
    info.depth = 1;
    info.width = width >> level;
    info.height = height >> level;
    info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
    info.layer = 0;
    info.level = 0;
    info.samples = rhi::SampleCount::SC_COUNT_1;
    info.color_clear_val = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
    info.img_name = "bloom_upsample_pass_color_output_img" + std::to_string(_pass_index);
    renderpass.add_color_output(
        "bloom_upsample_pass_color_output" + std::to_string(_pass_index), info);

    const std::string sample_name = (_pass_index == 0)
        ? "bloom_downsample_pass_color_output" + std::to_string(_level_count > 0 ? _level_count - 1 : 0)
        : "bloom_upsample_pass_color_output" + std::to_string(_pass_index - 1);
    renderpass.add_texture_sample(sample_name);
}

void BloomUpSampleRenderer::prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass,
                                         const PassResources& res) {
    auto& state = renderpass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = acquire_pipeline(
            ctx, res, "bloom_upsample", "shaders/spv/bloom_upsample.frag.spv",
            shader_layouts::bloom_upsample());
        if (state.pipeline) {
            state.descriptor_set = state.pipeline->get_available_desc_set();
        }
    }
    if (!state.descriptor_set) {
        return;
    }

    if (!res.input_textures.empty()) {
        if (!state.sampler && ctx.rhi) {
            rhi::SampleStateCreateInfo sampler_ci{};
            sampler_ci.address_u = rhi::SAM_CLAMP_EDGE;
            sampler_ci.address_v = rhi::SAM_CLAMP_EDGE;
            state.sampler = ctx.rhi->create_sample_state(sampler_ci);
        }
        state.descriptor_set->update_desc_set_texture_named(
            shader_layouts::kBloomSourceTexture, state.sampler, res.input_textures[0]);
    }

    // vec4 resolution + float level, padded to the shader push constant block.
    static_assert(sizeof(Parameters) <= 32, "BloomUpSampleRenderer::Parameters too large");
    _push_constants.assign(32, 0);
    std::memcpy(_push_constants.data(), &_params, sizeof(Parameters));
    _push_constant_stages = rhi::ShaderStageType::SST_FRAGMENT;
    reset_viewport(renderpass);
}
