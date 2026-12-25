#include <core/renderers/bloom.h>
#include <core/fg/fg_render_pass.h>
#include <scenegraph/components/material.h>
#include <core/buffer.h>
#include <core/descriptor.h>
#include <rhi/rhi.h>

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

CreatePipelineFunc BloomDownSampleRenderer::get_pipeline_creator() const {
    CreatePipelineFunc cp = [](rhi::RHI& rhi, PipelineFeature feature) -> std::shared_ptr<Pipeline>{
        std::map<std::string, std::string> shader_path_map;
        shader_path_map.insert({"vert", "shaders/spv/quad.vert.spv"});
        shader_path_map.insert({"frag", "shaders/spv/bloom_downsample.frag.spv"});

        std::vector<rhi::DescriptorBindingInfo> binding_infos;

        rhi::DescriptorBindingInfo binding_info_sample{};
        binding_info_sample.binding_idx = 50;
        binding_info_sample.desc_count = 1;
        binding_info_sample.desc_type = rhi::DescriptorType::DT_SAMPLER_2D;
        binding_info_sample.shader_stage = rhi::ShaderStageType::SST_FRAGMENT;
        binding_infos.emplace_back(binding_info_sample);

        rhi::DescriptorBindingInfo binding_info_params{};
        binding_info_params.binding_idx = 51;
        binding_info_params.desc_count = 1;
        binding_info_params.desc_type = rhi::DescriptorType::DT_UNIFORM_BUFFER;
        binding_info_params.shader_stage = rhi::ShaderStageType::SST_FRAGMENT;
        binding_infos.emplace_back(binding_info_params);

        return std::make_shared<QuadPipeline>(rhi, feature, shader_path_map, binding_infos);
    };
    return cp;
}

void BloomDownSampleRenderer::prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass,
                                           const PassResources& res) {
    auto& state = renderpass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = ctx.pipeline_mgr->get_pipeline(LightInfo(), nullptr,
                                    std::vector<std::vector<sg::VertexAttribute>>(),
                                    res.render_target ? res.render_target->get_sample_count() : rhi::SampleCount::SC_COUNT_1,
                                    res.render_target ? res.render_target->get_color_attachment_count() : 1);
        state.descriptor_set = state.pipeline->get_available_desc_set();

        _param_uniform_buf = std::make_shared<UniformBuffer>(*ctx.rhi, 51, sizeof(Parameters));
    }

    if (!res.input_textures.empty()) {
        if (!state.sampler && ctx.rhi) {
            rhi::SampleStateCreateInfo sampler_ci{};
            sampler_ci.address_u = rhi::SAM_CLAMP_EDGE;
            sampler_ci.address_v = rhi::SAM_CLAMP_EDGE;
            state.sampler = ctx.rhi->create_sample_state(sampler_ci);
        }
        state.descriptor_set->update_desc_set_texture(state.sampler, res.input_textures[0], 50);
    }

    _param_uniform_buf->update((uint8_t*)(&_params), sizeof(Parameters));
    state.descriptor_set->update_desc_set_buffer(std::vector<std::shared_ptr<UniformBuffer>>({_param_uniform_buf}), 1);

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

CreatePipelineFunc BloomUpSampleRenderer::get_pipeline_creator() const {
    CreatePipelineFunc cp = [](rhi::RHI& rhi, PipelineFeature feature) -> std::shared_ptr<Pipeline>{
        std::map<std::string, std::string> shader_path_map;
        shader_path_map.insert({"vert", "shaders/spv/quad.vert.spv"});
        shader_path_map.insert({"frag", "shaders/spv/bloom_upsample.frag.spv"});

        std::vector<rhi::DescriptorBindingInfo> binding_infos;

        rhi::DescriptorBindingInfo binding_info_sample{};
        binding_info_sample.binding_idx = 60;
        binding_info_sample.desc_count = 1;
        binding_info_sample.desc_type = rhi::DescriptorType::DT_SAMPLER_2D;
        binding_info_sample.shader_stage = rhi::ShaderStageType::SST_FRAGMENT;
        binding_infos.emplace_back(binding_info_sample);

        rhi::DescriptorBindingInfo binding_info_params{};
        binding_info_params.binding_idx = 61;
        binding_info_params.desc_count = 1;
        binding_info_params.desc_type = rhi::DescriptorType::DT_UNIFORM_BUFFER;
        binding_info_params.shader_stage = rhi::ShaderStageType::SST_FRAGMENT;
        binding_infos.emplace_back(binding_info_params);

        return std::make_shared<QuadPipeline>(rhi, feature, shader_path_map, binding_infos);
    };
    return cp;
}

void BloomUpSampleRenderer::prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass,
                                         const PassResources& res) {
    auto& state = renderpass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = ctx.pipeline_mgr->get_pipeline(LightInfo(), nullptr,
                                    std::vector<std::vector<sg::VertexAttribute>>(),
                                    res.render_target ? res.render_target->get_sample_count() : rhi::SampleCount::SC_COUNT_1,
                                    res.render_target ? res.render_target->get_color_attachment_count() : 1);
        state.descriptor_set = state.pipeline->get_available_desc_set();

        _param_uniform_buf = std::make_shared<UniformBuffer>(*ctx.rhi, 61, sizeof(Parameters));
    }

    if (!res.input_textures.empty()) {
        if (!state.sampler && ctx.rhi) {
            rhi::SampleStateCreateInfo sampler_ci{};
            sampler_ci.address_u = rhi::SAM_CLAMP_EDGE;
            sampler_ci.address_v = rhi::SAM_CLAMP_EDGE;
            state.sampler = ctx.rhi->create_sample_state(sampler_ci);
        }
        state.descriptor_set->update_desc_set_texture(state.sampler, res.input_textures[0], 60);
    }

    _param_uniform_buf->update((uint8_t*)(&_params), sizeof(Parameters));
    state.descriptor_set->update_desc_set_buffer(std::vector<std::shared_ptr<UniformBuffer>>({_param_uniform_buf}), 1);
    reset_viewport(renderpass);
}
