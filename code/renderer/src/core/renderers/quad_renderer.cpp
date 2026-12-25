#include <core/renderers/quad_renderer.h>
#include <core/pipeline_cache.h>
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

std::shared_ptr<Pipeline> QuadRenderer::acquire_pipeline(
        const RenderFrameContext& ctx, const PassResources& res,
        const std::string& shader_key,
        const std::string& fragment_spv_path,
        const shader_layouts::EngineShaderLayout& layout) {
    if (!ctx.pipeline_cache) {
        return nullptr;
    }
    PipelineCache::EnginePipelineDesc desc;
    desc.shader_key = shader_key;
    desc.vertex_spv_path = "shaders/spv/quad.vert.spv";
    desc.fragment_spv_path = fragment_spv_path;
    desc.descriptor_layout = layout.descriptor_layout;
    desc.push_constant_ranges = layout.push_constants;
    desc.vertex_bindings = shader_layouts::quad_vertex_bindings();
    desc.vertex_attributes = shader_layouts::quad_vertex_attributes();
    desc.depth_test_enable = false;
    desc.depth_write_enable = false;
    desc.depth_compare_op = rhi::CompareOp::CO_LESS;
    desc.cull_mode = rhi::CullMode::CM_NONE;
    desc.blend_enable = false;

    const rhi::SampleCount sample_count = res.render_target
        ? res.render_target->get_sample_count()
        : rhi::SampleCount::SC_COUNT_1;
    const rhi::RenderTargetCreateInfo* render_target = res.render_target
        ? &res.render_target->get_create_info()
        : nullptr;
    return ctx.pipeline_cache->get_or_create_engine_pipeline(
        desc, sample_count, render_target);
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
        state.pipeline = acquire_pipeline(
            ctx, res, "quad_output", "shaders/spv/quad.frag.spv",
            shader_layouts::quad_output());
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
            state.sampler = ctx.rhi->create_sample_state(sampler_ci);
        }
        state.descriptor_set->update_desc_set_texture_named(
            shader_layouts::kQuadTexture, state.sampler, res.input_textures[0]);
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
    if (!_push_constants.empty()) {
        primitive.push_constant_data = _push_constants.data();
        primitive.push_constant_size = static_cast<uint32_t>(_push_constants.size());
        primitive.push_constant_offset = 0;
        primitive.push_constant_stages = _push_constant_stages;
    }

    ctx.rhi->draw(state.pipeline->get_rhi_pipeline(), primitive, 0, 3, 1);
}
