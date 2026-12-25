#include <core/renderers/sky_renderer.h>
#include <core/fg/fg_render_pass.h>
#include <core/buffer.h>
#include <core/descriptor.h>
#include <core/pipeline_cache.h>

using namespace zr::core;

SkyRenderInfo::SkyRenderInfo() {
    const float EarthRayleighScaleHeight = 8.0f;
    rayleigh_info = glm::vec4(0.005802f, 0.013558f, 0.033100f, -1.0f / EarthRayleighScaleHeight);
    mie_scattering = glm::vec4(0.003996f, 0.003996f, 0.003996f, 0.0f);
    mie_extinction = glm::vec4(0.004440f, 0.004440f, 0.004440f, 0.0f);
    mie_absorption = mie_extinction - mie_scattering;

    absorption_density0 = glm::vec4(1.0f / 15.0f, -2.0f / 3.0f, 25.0f, 0.0f);

    absorption_density1 = glm::vec4(-1.0f / 15.0f, 8.0f / 3.0f, 0.0, 0.0);

    absorption_extinction = glm::vec4(0.000650f, 0.001881f, 0.000085f, 0.0f);

    sun_direction = glm::normalize(glm::vec4(-1.0, 0.0, 1.1, 0.0));

    camera_pos = glm::vec4(0.0f, 0.0f, 0.005f, 1.0f);

    group_albedo = glm::vec4(0.0f);

    bottom_radius = 6360.0f;

    top_radius = 6460.0f;

    const float EarthMieScaleHeight = 1.2f;
    
    mie_density_exp_scale = -1.0f / EarthMieScaleHeight;

    mie_phase_g = 0.8f;
}

void TransmittanceLutRenderer::prepare_desc(const RenderFrameContext& ctx, FgRenderPass& render_pass,
                                            const PassResources& res) {
    auto& state = render_pass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = acquire_pipeline(
            ctx, res, "sky_transmittance",
            "shaders/spv/sky_atmosphere_transmittance.frag.spv",
            shader_layouts::sky_transmittance());
        if (state.pipeline) {
            state.descriptor_set = state.pipeline->get_available_desc_set();
        }
    }
    if (!state.descriptor_set) {
        return;
    }

    if (!_sky_render_info_uniform_buf) {
        _sky_render_info_uniform_buf = std::make_shared<UniformBuffer>(*ctx.rhi, 0, sizeof(SkyRenderInfo));
    }
    _sky_render_info_uniform_buf->update((const uint8_t*)(&_info), sizeof(SkyRenderInfo));
    state.descriptor_set->update_desc_set_buffer_named(
        shader_layouts::kSkyRenderInfo, {_sky_render_info_uniform_buf});

    reset_viewport(render_pass);
}

void SkyViewLutRenderer::prepare_desc(const RenderFrameContext& ctx, FgRenderPass& render_pass,
                                      const PassResources& res) {
    auto& state = render_pass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = acquire_pipeline(
            ctx, res, "sky_view",
            "shaders/spv/sky_atmosphere_sky_view.frag.spv",
            shader_layouts::sky_view());
        if (state.pipeline) {
            state.descriptor_set = state.pipeline->get_available_desc_set();
        }
    }
    if (!state.descriptor_set) {
        return;
    }

    if (!_sky_render_info_uniform_buf) {
        _sky_render_info_uniform_buf = std::make_shared<UniformBuffer>(*ctx.rhi, 0, sizeof(SkyRenderInfo));
    }
    _sky_render_info_uniform_buf->update((const uint8_t*)(&_info), sizeof(SkyRenderInfo));
    state.descriptor_set->update_desc_set_buffer_named(
        shader_layouts::kSkyRenderInfo, {_sky_render_info_uniform_buf});

    if (!res.input_textures.empty()) {
        if (!state.sampler && ctx.rhi) {
            state.sampler = ctx.rhi->create_sample_state({});
        }
        state.descriptor_set->update_desc_set_texture_named(
            shader_layouts::kSkyTransmittance, state.sampler, res.input_textures[0]);
    }

    reset_viewport(render_pass);  
}

