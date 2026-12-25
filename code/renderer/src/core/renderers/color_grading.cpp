#include <core/renderers/color_grading.h>
#include <core/fg/fg_render_pass.h>
#include <core/pipeline_manager.h>
#include <scenegraph/components/material.h>
#include <core/pipeline.h>
#include <core/render_cache.h>
#include <scenegraph/components/texture.h>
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

CreatePipelineFunc ColorGradingRenderer::get_pipeline_creator() const {
    CreatePipelineFunc cp = [](rhi::RHI& rhi, PipelineFeature feature) -> std::shared_ptr<Pipeline> {
        std::map<std::string, std::string> shader_path_map;
        shader_path_map.insert({"vert", "shaders/spv/quad.vert.spv"});
        shader_path_map.insert({"frag", "shaders/spv/color_grading.frag.spv"});

        std::vector<rhi::DescriptorBindingInfo> binding_infos;

        rhi::DescriptorBindingInfo binding_info_sample{};
        binding_info_sample.binding_idx = 0;
        binding_info_sample.desc_count = 1;
        binding_info_sample.desc_type = rhi::DescriptorType::DT_SAMPLER_2D;
        binding_info_sample.shader_stage = rhi::ShaderStageType::SST_FRAGMENT;
        binding_infos.emplace_back(binding_info_sample);

        rhi::DescriptorBindingInfo binding_info_sample1{};
        binding_info_sample1.binding_idx = 1;
        binding_info_sample1.desc_count = 1;
        binding_info_sample1.desc_type = rhi::DescriptorType::DT_SAMPLER_2D;
        binding_info_sample1.shader_stage = rhi::ShaderStageType::SST_FRAGMENT;
        binding_infos.emplace_back(binding_info_sample1);

        rhi::DescriptorBindingInfo binding_info_sample2{};
        binding_info_sample2.binding_idx = 2;
        binding_info_sample2.desc_count = 1;
        binding_info_sample2.desc_type = rhi::DescriptorType::DT_SAMPLER_2D;
        binding_info_sample2.shader_stage = rhi::ShaderStageType::SST_FRAGMENT;
        binding_infos.emplace_back(binding_info_sample2);

        return std::make_shared<QuadPipeline>(rhi, feature, shader_path_map, binding_infos);
    };

    return cp;
}

void ColorGradingRenderer::prepare_desc(const RenderFrameContext& ctx, FgRenderPass& render_pass,
                                        const PassResources& res) {
    auto& state = render_pass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = ctx.pipeline_mgr->get_pipeline(LightInfo(), nullptr,
                                    std::vector<std::vector<sg::VertexAttribute>>(),
                                    res.render_target ? res.render_target->get_sample_count() : rhi::SampleCount::SC_COUNT_1,
                                    res.render_target ? res.render_target->get_color_attachment_count() : 1);
        state.descriptor_set = state.pipeline->get_available_desc_set();
    }

    if (_color_grading_path.size() > 0 && !_color_grading_tex) {
        _color_grading_tex = std::make_shared<sg::SingleLayerTexture>(_color_grading_path, 32, 32, 32, rhi::ColorFormat::R8G8B8A8_SRGB,
            rhi::TextureType::Texture3D);
    }

    if (res.input_textures.size() > 0) {
        if (!state.sampler && ctx.rhi) {
            state.sampler = ctx.rhi->create_sample_state({});
        }
        state.descriptor_set->update_desc_set_texture(state.sampler, res.input_textures[0], 0);
    }

    if (res.input_textures.size() > 1) {
        if (!state.sampler && ctx.rhi) {
            state.sampler = ctx.rhi->create_sample_state({});
        }
        state.descriptor_set->update_desc_set_texture(state.sampler, res.input_textures[1], 1);
    }

    if (_color_grading_tex && ctx.registry) {
        auto texture = ctx.registry->upload_texture(*_color_grading_tex);
        if (texture.valid()) {
            state.descriptor_set->update_desc_set_texture(texture.sampler, texture.texture, 2);
        }
    }

    reset_viewport(render_pass);
}

void ColorGradingRenderer::set_color_grading_path(const std::string& path) {
    _color_grading_path = path;
}
