#include <core/renderers/shadow_debug_renderer.h>

#include <core/descriptor.h>
#include <core/pipeline.h>
#include <core/pipeline_cache.h>
#include <core/renderers/shadow_renderer.h>
#include <core/shader_layouts.h>
#include <core/fg/fg_render_pass.h>

namespace zr {
namespace core {

void ShadowDebugRenderer::declare_pass(FgRenderPass& renderpass,
                                       const PassDeclareContext& ctx) {
    for (uint32_t cascade = 0; cascade < kMaxShadowCascades; ++cascade) {
        renderpass.add_texture_sample(
            ShadowRenderer::cascade_resource_name(cascade));
    }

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
    info.color_clear_val = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
    info.img_name = "shadow_debug_pass_output_img";
    renderpass.add_color_output(kShadowDebugColorResource, info);
}

void ShadowDebugRenderer::prepare_desc(const RenderFrameContext& ctx,
                                       FgRenderPass& renderpass,
                                       const PassResources& res) {
    auto& state = renderpass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = acquire_pipeline(
            ctx, res, "shadow_debug", "shaders/spv/shadow_debug.frag.spv",
            shader_layouts::shadow_debug());
        if (state.pipeline) {
            state.descriptor_set = state.pipeline->get_available_desc_set();
        }
    }
    if (!state.descriptor_set) {
        return;
    }

    if (!res.input_textures.empty() && res.input_textures[0]) {
        if (!state.sampler && ctx.rhi) {
            rhi::SampleStateCreateInfo sampler_ci{};
            sampler_ci.min_filter_type = rhi::SamplerFilterType::SF_LINEAR;
            sampler_ci.mag_filter_type = rhi::SamplerFilterType::SF_LINEAR;
            sampler_ci.address_u = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            sampler_ci.address_v = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            sampler_ci.address_w = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            state.sampler = ctx.rhi->create_sample_state(sampler_ci);
        }
        if (state.sampler) {
            // Underlying shadow texture exposes its full Texture2DArray view.
            state.descriptor_set->update_desc_set_texture_named(
                shader_layouts::kShadowDebugAtlas, state.sampler,
                res.input_textures[0]);
        }
    }

    reset_viewport(renderpass);
}

}  // namespace core
}  // namespace zr
