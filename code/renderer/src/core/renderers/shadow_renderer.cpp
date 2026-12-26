#include <core/renderers/shadow_renderer.h>

#include <core/buffer.h>
#include <core/descriptor.h>
#include <core/fg/fg_render_pass.h>
#include <core/pipeline.h>
#include <core/pipeline_cache.h>
#include <core/render_cache.h>
#include <core/shader_layouts.h>
#include <core/shadow_data.h>
#include <core/render_world.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>

namespace zr {
namespace core {

namespace {

rhi::CullMode to_rhi_cull_mode(uint32_t cull_mode) {
    switch (cull_mode) {
        case 0:  return rhi::CullMode::CM_NONE;
        case 1:  return rhi::CullMode::CM_FRONT;
        case 2:  return rhi::CullMode::CM_BACK;
        case 3:  return rhi::CullMode::CM_FRONT_AND_BACK;
        default: return rhi::CullMode::CM_BACK;
    }
}

}  // namespace

void ShadowRenderer::declare_pass(FgRenderPass& renderpass,
                                  const PassDeclareContext& ctx) {
    (void)ctx;
    const uint32_t normalized_size =
        normalize_shadow_map_resolution(_shadow_map_size);
    const uint32_t map_size = normalized_size == 0 ? 1 : normalized_size;
    uint32_t layer = 0;
    uint32_t layer_count = kMaxShadowCascades;
    rhi::TextureType type = rhi::TextureType::Texture2DArray;
    std::string resource_name;
    const char* image_name = kShadowMapImage;

    switch (_type) {
        case ShadowLightType::Directional: {
            layer = _cascade_index < kMaxShadowCascades
                ? _cascade_index : kMaxShadowCascades - 1;
            layer_count = kMaxShadowCascades;
            type = rhi::TextureType::Texture2DArray;
            resource_name = cascade_resource_name(layer);
            image_name = kShadowMapImage;
            break;
        }
        case ShadowLightType::Spot: {
            layer = _spot_slot < kMaxShadowedSpotLights
                ? _spot_slot : kMaxShadowedSpotLights - 1;
            layer_count = kMaxShadowedSpotLights;
            type = rhi::TextureType::Texture2DArray;
            resource_name = spot_resource_name(layer);
            image_name = kSpotShadowMapImage;
            break;
        }
        case ShadowLightType::Point: {
            const uint32_t cube = _point_slot < kMaxShadowedPointLights
                ? _point_slot : kMaxShadowedPointLights - 1;
            const uint32_t face = _point_face < kPointShadowFaceCount
                ? _point_face : kPointShadowFaceCount - 1;
            layer = cube * kPointShadowFaceCount + face;
            layer_count = kMaxShadowedPointLights * kPointShadowFaceCount;
            type = rhi::TextureType::TextureCubeArray;
            resource_name = point_face_resource_name(cube, face);
            image_name = kPointShadowMapImage;
            break;
        }
    }

    rhi::AttachmentInfo info{};
    info.fmt = rhi::ColorFormat::D32_SFLOAT;
    info.depth = 1;
    info.width = map_size;
    info.height = map_size;
    info.type = type;
    info.samples = rhi::SampleCount::SC_COUNT_1;
    info.load_op = rhi::AttachmentLoadOp::ALO_CLEAR;
    info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
    info.level = 0;
    info.layer = static_cast<uint16_t>(layer);
    info.mip_num = 1;
    info.layer_num = static_cast<uint16_t>(layer_count);
    info.img_usage = rhi::TextureCreateFlagBit::DepthStencilTargetable |
                     rhi::TextureCreateFlagBit::ShaderResource;
    info.depth_clear_val = 1.0f;
    info.stencil_clear_val = 0;
    info.color_clear_val = glm::vec4(1.0f);
    info.img_name = image_name;
    renderpass.add_depth_stencil_output(resource_name, info);
}

void ShadowRenderer::prepare(const RenderFrameContext& ctx,
                             FgRenderPass& renderpass,
                             const PassResources& res) {
    (void)renderpass;
    (void)res;
    if (!ctx.rhi) {
        return;
    }
    if (!_fallback_texture) {
        rhi::TextureCreateInfo ci{};
        ci.width = 1;
        ci.height = 1;
        ci.depth = 1;
        ci.mip_num = 1;
        ci.layer_num = 1;
        ci.type = rhi::TextureType::Texture2D;
        ci.format = rhi::ColorFormat::R8G8B8A8_UNORM;
        ci.flags = rhi::TextureCreateFlagBit::ShaderResource |
                   rhi::TextureCreateFlagBit::CPUWritable;
        _fallback_texture = ctx.rhi->create_texture(ci);
        const uint8_t white[4] = {255, 255, 255, 255};
        ctx.rhi->queue_update_texture(_fallback_texture, white, 4, 0, 0, false);
    }
    if (!_fallback_sampler) {
        rhi::SampleStateCreateInfo sampler_ci{};
        sampler_ci.min_filter_type = rhi::SamplerFilterType::SF_NEAREST;
        sampler_ci.mag_filter_type = rhi::SamplerFilterType::SF_NEAREST;
        sampler_ci.address_u = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
        sampler_ci.address_v = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
        sampler_ci.address_w = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
        _fallback_sampler = ctx.rhi->create_sample_state(sampler_ci);
    }
}

std::shared_ptr<Pipeline> ShadowRenderer::get_pipeline(
        const RenderFrameContext& ctx,
        const DrawItem& item,
        const MaterialSnapshot& material,
        const PassResources& res,
        bool cube_face) {
    if (!ctx.pipeline_cache || !ctx.world) {
        return nullptr;
    }
    const MeshSnapshot* mesh_snapshot = ctx.world->find_mesh(item.mesh_id);
    if (!mesh_snapshot || !mesh_snapshot->mesh) {
        return nullptr;
    }

    const bool vertex_color = material.ability.enable_color != 0;
    const bool skinning =
        material.ability.enable_skin != 0 && item.skin_id != 0;
    PipelineCache::EnginePipelineDesc desc;
    if (skinning) {
        desc.shader_key = vertex_color ? "shadow_skin_vc" : "shadow_skin";
        desc.vertex_spv_path = vertex_color
            ? "shaders/spv/shadow_skin_vc.vert.spv"
            : "shaders/spv/shadow_skin.vert.spv";
    } else {
        desc.shader_key = vertex_color ? "shadow_vc" : "shadow";
        desc.vertex_spv_path = vertex_color
            ? "shaders/spv/shadow_vc.vert.spv"
            : "shaders/spv/shadow.vert.spv";
    }
    desc.fragment_spv_path = "shaders/spv/shadow.frag.spv";
    desc.descriptor_layout = shader_layouts::shadow(skinning).descriptor_layout;
    desc.depth_test_enable = true;
    desc.depth_write_enable = true;
    desc.depth_compare_op = rhi::CompareOp::CO_LESS;
    desc.cull_mode = to_rhi_cull_mode(effective_cull_mode(
        material.ability.cull_mode, item.winding_flipped));
    // Cube faces intentionally skip the camera y-flip so their orientation
    // matches samplerCubeArrayShadow; flip the front-face winding to preserve
    // the same effective culling as directional/spot passes.
    desc.front_face = cube_face
        ? rhi::FrontFace::FF_CLOCKWISE
        : rhi::FrontFace::FF_COUNTER_CLOCKWISE;
    desc.blend_enable = false;
    desc.depth_bias_enable = true;
    desc.depth_bias_constant_factor = 1.25f;
    desc.depth_bias_slope_scale = 1.75f;
    desc.depth_bias_clamp = 0.0f;

    const auto attrs = mesh_snapshot->mesh->get_vtx_attrs();
    for (uint32_t i = 0; i < attrs.size(); ++i) {
        if (attrs[i].empty()) {
            continue;
        }
        PipelineVertexBinding binding;
        binding.binding = i;
        binding.stride = attrs[i][0].stride;
        binding.input_rate = rhi::VertexInputRate::VIR_VERTEX;
        desc.vertex_bindings.emplace_back(binding);
        for (const auto& attr : attrs[i]) {
            PipelineVertexAttribute attribute;
            attribute.location = attr.location;
            attribute.binding = i;
            attribute.offset = attr.offset;
            attribute.format = rhi::get_vertex_attribute_format(attr.type);
            desc.vertex_attributes.emplace_back(attribute);
        }
    }

    const rhi::SampleCount sample_count = res.render_target
        ? res.render_target->get_sample_count()
        : rhi::SampleCount::SC_COUNT_1;
    const rhi::RenderTargetCreateInfo* render_target = res.render_target
        ? &res.render_target->get_create_info()
        : nullptr;
    return ctx.pipeline_cache->get_or_create_engine_pipeline(
        desc, sample_count, render_target);
}

void ShadowRenderer::draw_casters(const RenderFrameContext& ctx,
                                  FgRenderPass& renderpass,
                                  const PassResources& res,
                                  const glm::mat4& light_view_proj,
                                  uint32_t shadow_ubo_slot,
                                  bool cube_face,
                                  const std::vector<uint32_t>* caster_indices) {
    (void)renderpass;
    if (!ctx.world || !ctx.registry || !ctx.rhi) {
        return;
    }
    const RenderWorld& world = *ctx.world;
    RenderResourceRegistry& registry = *ctx.registry;
    auto draw_caster = [&](const DrawItem& item) {
        if (!item.visible) {
            return;
        }
        const MaterialSnapshot* material = world.find_material(item.material_id);
        if (!material) {
            return;
        }
        std::shared_ptr<Pipeline> pipeline =
            get_pipeline(ctx, item, *material, res, cube_face);
        if (!pipeline) {
            return;
        }
        // One descriptor set variant per shadow UBO slot keeps per-cascade and
        // per-light/face shadow UBO bindings intact while all passes are
        // recorded in the same frame.
        auto desc_set = registry.get_descriptor_set(
            item.node_id, *pipeline, shadow_ubo_slot + 1);
        if (!desc_set) {
            return;
        }

        rhi::TextureRef diffuse_texture;
        rhi::SampleStateRef diffuse_sampler;
        bool has_texture = false;
        if (material->diffuse_texture.id != 0) {
            const auto texture = registry.get_texture(material->diffuse_texture.id);
            if (texture.valid()) {
                diffuse_texture = texture.texture;
                diffuse_sampler = texture.sampler;
                has_texture = true;
            }
        }
        if (!has_texture) {
            diffuse_texture = _fallback_texture;
            diffuse_sampler = _fallback_sampler;
        }

        // The shadow vertex shader consumes the per-caster UBO matrix directly
        // on local mesh positions (or skinned positions for skinned casters),
        // so fold the node world transform into the light view-projection here.
        const ShadowUniformBufferObject ubo = make_shadow_caster_ubo(
            light_view_proj * item.world_mat,
            material->alpha_cutoff,
            material->fragment_data.base_color_factor.a,
            has_texture,
            material->alpha_mask);
        auto shadow_ubo = registry.get_node_shadow_uniform_buffer(
            item.node_id, shadow_ubo_slot);
        if (!shadow_ubo) {
            return;
        }
        shadow_ubo->update(reinterpret_cast<const uint8_t*>(&ubo),
                           sizeof(ubo), 0, false);
        desc_set->update_desc_set_buffer_named(
            shader_layouts::kShadowUbo, {shadow_ubo});
        desc_set->update_desc_set_texture_named(
            shader_layouts::kShadowTexture, diffuse_sampler, diffuse_texture);

        const bool skinning =
            material->ability.enable_skin != 0 && item.skin_id != 0;
        if (skinning) {
            auto palette = registry.get_skin_palette_buffer(item.skin_id);
            if (palette) {
                desc_set->update_desc_set_buffer_named(
                    shader_layouts::kShadowMatrixPalettes, {palette}, 1);
            }
        }

        auto draw_info = registry.get_mesh_draw_info(item.mesh_id);
        auto& primitive = draw_info.primitive;
        if (primitive.vtx_bufs.empty() || !primitive.idx_buf) {
            return;
        }
        bool buffers_valid = true;
        for (const auto& vtx_buf : primitive.vtx_bufs) {
            if (!vtx_buf.buffer) {
                buffers_valid = false;
                break;
            }
        }
        if (!buffers_valid) {
            return;
        }
        primitive.desc_set = desc_set->get_rhi_desc_set();
        ctx.rhi->draw(pipeline->get_rhi_pipeline(), primitive, 0,
                      draw_info.index_count, 1);
    };

    if (caster_indices) {
        for (uint32_t index : *caster_indices) {
            if (index < world.shadow_casters.size()) {
                draw_caster(world.shadow_casters[index]);
            }
        }
    } else {
        for (const auto& item : world.shadow_casters) {
            draw_caster(item);
        }
    }
}

void ShadowRenderer::execute(const RenderFrameContext& ctx,
                             FgRenderPass& renderpass,
                             const PassResources& res) {
    if (!ctx.world || !ctx.registry || !ctx.rhi) {
        return;
    }
    const RenderWorld& world = *ctx.world;
    if (world.shadow_casters.empty()) {
        return;
    }

    switch (_type) {
        case ShadowLightType::Directional: {
            if (!world.shadow.enabled ||
                _cascade_index >= world.shadow.cascade_count ||
                _cascade_index >= kMaxShadowCascades) {
                return;
            }
            draw_casters(
                ctx, renderpass, res,
                world.shadow.cascade_light_view_proj[_cascade_index],
                shadow_directional_ubo_slot(_cascade_index), false,
                &world.cascade_shadow_caster_indices[_cascade_index]);
            break;
        }
        case ShadowLightType::Spot: {
            if (_spot_slot >= kMaxShadowedSpotLights) {
                return;
            }
            const SpotShadowSnapshot& snapshot = world.spot_shadows[_spot_slot];
            if (!snapshot.enabled) {
                return;
            }
            draw_casters(ctx, renderpass, res, snapshot.light_view_proj,
                         shadow_spot_ubo_slot(_spot_slot), false);
            break;
        }
        case ShadowLightType::Point: {
            if (_point_slot >= kMaxShadowedPointLights ||
                _point_face >= kPointShadowFaceCount) {
                return;
            }
            const PointShadowSnapshot& snapshot =
                world.point_shadows[_point_slot];
            if (!snapshot.enabled) {
                return;
            }
            draw_casters(ctx, renderpass, res,
                         snapshot.face_light_view_proj[_point_face],
                         shadow_point_ubo_slot(_point_slot, _point_face),
                         true);
            break;
        }
    }
}

}  // namespace core
}  // namespace zr
