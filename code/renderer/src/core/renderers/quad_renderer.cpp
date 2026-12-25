#include <core/renderers/quad_renderer.h>
#include <core/pipeline_manager.h>
#include <core/descriptor.h>
#include <core/buffer.h>
#include <core/fg/fg_render_pass.h>
#include <scenegraph/components/material.h>
#include <utils/file_helper.h>

using namespace zr;
using namespace zr::core;

void QuadRenderer::configure_output_pass(
        const std::string& input_resource,
        const std::string& output_resource,
        const std::string& output_image) {
    _declare_output = true;
    _input_resource = input_resource;
    _output_resource = output_resource;
    _output_image = output_image;
}

void QuadRenderer::declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) {
    if (!_declare_output) {
        return;
    }

    if (!_input_resource.empty()) {
        renderpass.add_texture_sample(_input_resource);
    }

    const rhi::SwapchainInfo& swapchain_info = ctx.swapchain_info;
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
    info.img_name = _output_image;
    renderpass.add_color_output(_output_resource, info);
}

void QuadRenderer::prepare(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) {
    if (!ctx.rhi) {
        return;
    }
    if (!_quad_rhi_buf) {
        auto size = 6 * sizeof(float);
        rhi::BufferCreateInfo bufferInfo{};
        bufferInfo.size = size;
        bufferInfo.stride = 0;
        bufferInfo.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::VertexBuffer) |
                           static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::Static);
        _quad_rhi_buf = ctx.rhi->create_buffer(bufferInfo);
        float data[6] = {-1.0f, -3.0f, -1.0f, 1.0f, 3.0f, 1.0f};
        ctx.rhi->queue_update_buffer(_quad_rhi_buf, data, size, 0);
    }

    if (!_quad_rhi_idx_buf) {
        rhi::BufferCreateInfo idx_ci{};
        idx_ci.size = 3 * sizeof(uint16_t);
        idx_ci.stride = 0;
        idx_ci.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::IndexBuffer) |
                       static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::Static);
        _quad_rhi_idx_buf = ctx.rhi->create_buffer(idx_ci);
        uint16_t idx_data[3] = {0, 1, 2};
        ctx.rhi->queue_update_buffer(_quad_rhi_idx_buf, idx_data, sizeof(idx_data), 0);
    }

    prepare_desc(ctx, renderpass, res);
}

void QuadRenderer::reset_viewport(FgRenderPass& renderpass) {
    auto display_size = renderpass.get_display_size();
    _viewport.left = 0;
    _viewport.top = 0;
    _viewport.width = display_size.width;
    _viewport.height = display_size.height;
}

void QuadRenderer::prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) {
    auto& state = renderpass.gpu_state();
    if (!state.descriptor_set) {
        state.pipeline = ctx.pipeline_mgr->get_pipeline(LightInfo(), nullptr,
                                    std::vector<std::vector<sg::VertexAttribute>>(),
                                    res.render_target ? res.render_target->get_sample_count() : rhi::SampleCount::SC_COUNT_1,
                                    res.render_target ? res.render_target->get_color_attachment_count() : 1);
        state.descriptor_set = state.pipeline->get_available_desc_set();
    }

    if (!res.input_textures.empty()) {
        if (!state.sampler && ctx.rhi) {
            rhi::SampleStateCreateInfo sampler_ci{};
            state.sampler = ctx.rhi->create_sample_state(sampler_ci);
        }
        state.descriptor_set->update_desc_set_texture(state.sampler, res.input_textures[0], 0);
    }

    reset_viewport(renderpass);
}

void QuadRenderer::execute(const RenderFrameContext& ctx, FgRenderPass& renderpass,
            const PassResources& res) {
    (void)renderpass;
    (void)res;
    if (!ctx.rhi) {
        return;
    }
    auto& state = renderpass.gpu_state();
    if (!state.pipeline) {
        return;
    }

    rhi::RenderPrimitive primitive{};
    rhi::VertexBuffer vtx_buf;
    vtx_buf.buffer = _quad_rhi_buf;
    vtx_buf.attribute = rhi::VertexAttribute::Position;
    vtx_buf.binding = 0;
    vtx_buf.location = 0;
    vtx_buf.offset = 0;
    vtx_buf.stride = sizeof(float) * 2;
    vtx_buf.format = rhi::ColorFormat::R32G32_SFLOAT;
    primitive.vtx_bufs.emplace_back(vtx_buf);
    primitive.idx_buf = _quad_rhi_idx_buf;
    if (state.descriptor_set) {
        primitive.desc_set = state.descriptor_set->get_rhi_desc_set();
    }

    ctx.rhi->draw(state.pipeline->get_rhi_pipeline(), primitive, 0, 3, 1);
}

QuadPipeline::QuadPipeline(rhi::RHI& rhi, PipelineFeature feature,
            const std::map<std::string, std::string>& shader_path_map,
            const std::vector<rhi::DescriptorBindingInfo>& binding_infos) :
                _shader_path_map(shader_path_map),
                Pipeline(rhi, feature) {

    _desc_layout = std::make_shared<DescriptorLayout>(*_rhi, binding_infos);

    create_shader_stage();
    create_color_blend_state();
    create_vtx_input_state();
    create_depth_stencil_state();

    _ci.viewport = {0, 0, 0, 0};
    _ci.sample_count = feature.get_sample_count();
    _ci.cull_mode = rhi::CullMode::CM_NONE;
    _ci.descriptor_set_layout = _desc_layout->get_rhi_layout();
    _rhi_pipeline = _rhi->create_graphics_pipeline(_ci);
}

void QuadPipeline::create_color_blend_state() {
    _ci.color_blend_attachments.clear();
    rhi::ColorBlendAttachmentState attachment{};
    attachment.blend_enable = false;
    attachment.color_write_mask = 0xF;
    _ci.color_blend_attachments.emplace_back(attachment);
}

void QuadPipeline::create_vtx_input_state() {
    _ci.vertex_bindings.clear();
    _ci.vertex_attributes.clear();

    rhi::VertexBindingDesc binding_desc{};
    binding_desc.binding = 0;
    binding_desc.stride = sizeof(float) * 2;
    binding_desc.input_rate = rhi::VertexInputRate::VIR_VERTEX;
    _ci.vertex_bindings.emplace_back(binding_desc);

    rhi::VertexAttributeDesc attr_desc{};
    attr_desc.location = 0;
    attr_desc.binding = 0;
    attr_desc.format = rhi::ColorFormat::R32G32_SFLOAT;
    attr_desc.offset = 0;
    _ci.vertex_attributes.emplace_back(attr_desc);
}

void QuadPipeline::create_depth_stencil_state() {
    _ci.depth_test_enable = false;
    _ci.depth_write_enable = false;
    _ci.depth_compare_op = rhi::CompareOp::CO_LESS;
}

void QuadPipeline::create_shader_stage() {
    // vertex shader
    {
        auto spirv = utils::FileHelper().load_content(_shader_path_map["vert"].c_str());

        rhi::ShaderModuleCreateInfo ci{};
        ci.type = rhi::ShaderModuleType::SMT_VERTEX;
        ci.content = reinterpret_cast<uint8_t*>(spirv.data());
        ci.len = static_cast<uint32_t>(spirv.size());
        ci.is_bin = true;

        _ci.vertex_shader = _rhi->create_shader_module(ci);
    }

    // fragment shader
    {
        auto spirv = utils::FileHelper().load_content(_shader_path_map["frag"].c_str());

        rhi::ShaderModuleCreateInfo ci{};
        ci.type = rhi::ShaderModuleType::SMT_FRAGMENT;
        ci.content = reinterpret_cast<uint8_t*>(spirv.data());
        ci.len = static_cast<uint32_t>(spirv.size());
        ci.is_bin = true;

        _ci.fragment_shader = _rhi->create_shader_module(ci);
    }
}

CreatePipelineFunc QuadRenderer::get_pipeline_creator() const {
    CreatePipelineFunc cp = [](rhi::RHI& rhi, PipelineFeature feature) -> std::shared_ptr<Pipeline>{
        std::map<std::string, std::string> shader_path_map;
        shader_path_map.insert({"vert", "shaders/spv/quad.vert.spv"});
        shader_path_map.insert({"frag", "shaders/spv/quad.frag.spv"});

        std::vector<rhi::DescriptorBindingInfo> binding_infos;
        rhi::DescriptorBindingInfo binding_info{};
        binding_info.binding_idx = 0;
        binding_info.desc_count = 1;
        binding_info.desc_type = rhi::DescriptorType::DT_SAMPLER_2D;
        binding_info.shader_stage = rhi::ShaderStageType::SST_FRAGMENT;
        binding_infos.emplace_back(binding_info);

        return std::make_shared<QuadPipeline>(rhi, feature, shader_path_map, binding_infos);
    };
    return cp;
}
