#include <core/renderers/light_renderer.h>
#include <core/fg/fg_render_pass.h>
#include <core/pipeline.h>
#include <core/pipeline_cache.h>
#include <core/buffer.h>
#include <core/descriptor.h>
#include <core/render_cache.h>
#include <core/renderers/shadow_renderer.h>
#include <core/shader_layouts.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <scenegraph/components/skin.h>
#include <algorithm>
#include <map>
#include <unordered_map>

using namespace zr;
using namespace zr::core;

extern const unsigned int MAX_UNIFORM_BUFFER_OBJECT_COUNT = 1;

namespace {
    struct CustomLightGlobals {
        glm::ivec4 counts;
        glm::vec4 point_positions[kMaxPointLights];
        glm::vec4 spot_positions[kMaxSpotLights];
        glm::vec4 camera_position;
    };
}

LightRenderer::LightRenderer() {

}

bool LightRenderer::resolve_clear_color(const RenderWorld& world,
                                        glm::vec4& clear_color) {
    clear_color = world.clear_color;
    return true;
}

void LightRenderer::declare_pass(FgRenderPass& main_pass, const PassDeclareContext& ctx) {
    const rhi::SampleCount samples = ctx.sample_count;
    const rhi::SwapchainInfo swapchain_info = ctx.swapchain_info;
    for (uint32_t cascade = 0; cascade < kMaxShadowCascades; ++cascade) {
        main_pass.add_texture_sample(ShadowRenderer::cascade_resource_name(cascade));
    }
    if (_declare_spot_shadow_inputs) {
        for (uint32_t slot = 0; slot < kMaxShadowedSpotLights; ++slot) {
            main_pass.add_texture_sample(ShadowRenderer::spot_resource_name(slot));
        }
    }
    if (_declare_point_shadow_inputs) {
        for (uint32_t cube = 0; cube < kMaxShadowedPointLights; ++cube) {
            for (uint32_t face = 0; face < kPointShadowFaceCount; ++face) {
                main_pass.add_texture_sample(
                    ShadowRenderer::point_face_resource_name(cube, face));
            }
        }
    }

    rhi::AttachmentInfo color_output_info{};
    color_output_info.fmt = rhi::ColorFormat::R8G8B8A8_SRGB;
    color_output_info.depth = 1;
    color_output_info.width = swapchain_info.width;
    color_output_info.height = swapchain_info.height;
    color_output_info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
    if (samples != rhi::SampleCount::SC_COUNT_1) {
        color_output_info.img_usage |= rhi::TextureCreateFlagBit::Memoryless;
    }
    color_output_info.layer = 0;
    color_output_info.level = 0;
    color_output_info.samples = samples;
    color_output_info.color_clear_val = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
    color_output_info.is_reused = false;
    color_output_info.img_name = "main_pass_color_output_img";

    std::string pass_name = "main_pass_color_output";
    if (samples != rhi::SampleCount::SC_COUNT_1) {
        pass_name = "tmp_main_pass_color_output";
    } else {
        color_output_info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
    }
    main_pass.add_color_output(pass_name, color_output_info);

    rhi::AttachmentInfo velocity_output_info{};
    velocity_output_info.fmt = rhi::ColorFormat::R16G16_SFLOAT;
    velocity_output_info.depth = 1;
    velocity_output_info.width = swapchain_info.width;
    velocity_output_info.height = swapchain_info.height;
    velocity_output_info.img_usage = rhi::TextureCreateFlagBit::RenderTargetable | 0;
    velocity_output_info.layer = 0;
    velocity_output_info.level = 0;
    velocity_output_info.samples = samples;
    velocity_output_info.color_clear_val = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);
    velocity_output_info.is_reused = false;
    velocity_output_info.img_name = "main_pass_velocity_output_img";
    velocity_output_info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
    main_pass.add_color_output("main_pass_velocity_output", velocity_output_info);

    if (samples != rhi::SampleCount::SC_COUNT_1) {
        auto resolved_output_info = color_output_info;
        resolved_output_info.samples = rhi::SampleCount::SC_COUNT_1;
        resolved_output_info.color_clear_val = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);
        resolved_output_info.store_op = rhi::AttachmentStoreOp::ASO_STORE;
        resolved_output_info.img_name = "main_pass_resloved_output_img";
        main_pass.add_reslove_output("main_pass_color_output", resolved_output_info);
    }

    auto depth_stencil_info = color_output_info;
    depth_stencil_info.fmt = rhi::ColorFormat::D32_SFLOAT;
    depth_stencil_info.img_usage = rhi::TextureCreateFlagBit::DepthStencilTargetable | 0;
    depth_stencil_info.depth_clear_val = 1.0f;
    depth_stencil_info.stencil_clear_val = 0;
    depth_stencil_info.store_op = rhi::AttachmentStoreOp::ASO_DONT_CARE;
    depth_stencil_info.img_name = "main_pass_depth_stencil_output_img";
    depth_stencil_info.is_reused = false;
    main_pass.add_depth_stencil_output("main_pass_depth_stencil_output",
                                        depth_stencil_info);
}

void LightRenderer::try_update_light_data(const RenderWorld& world,
                                    const DrawItem& item,
                                    const MaterialSnapshot& material,
                                    const RenderFrameContext& ctx,
                                    std::shared_ptr<core::DescriptorSet> desc_set) {
    (void)item;
    if (!ctx.registry || !desc_set) {
        return;
    }
    RenderResourceRegistry& registry = *ctx.registry;
    if (!material.shader_desc.is_custom) {
        return;
    }

    if (material.has_custom_buffer) {
        auto custom_param_buf = registry.get_material_custom_buffer(material.id);
        if (custom_param_buf) {
            const uint32_t param_binding =
                material.shader_desc.param_block_binding;
            if (param_binding != 0) {
                desc_set->update_desc_set_buffer_at(param_binding, {custom_param_buf});
            } else {
                desc_set->update_desc_set_buffer_named(
                    "material_params", {custom_param_buf});
            }
        }
    }
    for (const auto& texture_slot : material.custom_textures) {
        if (texture_slot.texture.id) {
            auto texture = registry.get_texture(texture_slot.texture.id);
            if (texture.valid()) {
                desc_set->update_desc_set_texture_at(texture_slot.binding,
                    texture.sampler, texture.texture);
            }
        }
    }
    if (!material.shader_desc.lit) {
        return;
    }

    const LightInfo& node_light_info = world.lights.info;
    auto d_buffers = registry.get_directional_light_buffers();
    auto s_buffer = registry.get_spot_light_buffer();
    auto p_buffer = registry.get_point_light_buffer();

    CustomLightGlobals globals{};
    globals.counts = glm::ivec4(
        std::min(node_light_info.directional_light_count, kMaxDirectionalLights),
        std::min(node_light_info.point_light_count, kMaxPointLights),
        std::min(node_light_info.spot_light_count, kMaxSpotLights),
        (material.ability.enable_environment && node_light_info.environment_light_count) ? 1 : 0);

    for (size_t i = 0; i < world.lights.point.size() && i < kMaxPointLights; ++i) {
        globals.point_positions[i] = world.lights.point[i].world_position;
    }
    for (size_t i = 0; i < world.lights.spot.size() && i < kMaxSpotLights; ++i) {
        globals.spot_positions[i] = world.lights.spot[i].world_position;
    }
    if (world.camera.valid) {
        globals.camera_position = glm::vec4(world.camera.position, 1.0f);
    }

    _light_counts_buf->update((const uint8_t*)&globals, sizeof(globals));
    desc_set->update_desc_set_buffer_named("light_globals", {_light_counts_buf});

    if (d_buffers.size()) {
        desc_set->update_desc_set_buffer_named(
            "directional_light_infos", d_buffers, kMaxDirectionalLights);
    }
    if (s_buffer) {
        desc_set->update_desc_set_buffer_named("spot_lights", {s_buffer});
    }
    if (p_buffer) {
        desc_set->update_desc_set_buffer_named("point_lights", {p_buffer});
    }

    if (material.ability.enable_environment && node_light_info.environment_light_count) {
        if (world.lights.environment.valid) {
            auto prefiltered = registry.get_texture(
                world.lights.environment.prefiltered_texture_id);
            auto dfg = registry.get_texture(world.lights.environment.dfg_texture_id);
            if (prefiltered.valid()) {
                desc_set->update_desc_set_texture_named(
                    "env_tex_sampler", prefiltered.sampler, prefiltered.texture);
            }
            if (dfg.valid()) {
                desc_set->update_desc_set_texture_named(
                    "dfg_tex_sampler", dfg.sampler, dfg.texture);
            }
        }
        auto sh_buf = registry.get_sh_buffer();
        if (sh_buf) {
            desc_set->update_desc_set_buffer_named("ibl", {sh_buf});
        }
    }

    auto pbr_params_buf = registry.get_material_pbr_buffer(material.id);
    if (pbr_params_buf) {
        desc_set->update_desc_set_buffer_named("pbr_pixel_params", {pbr_params_buf});
    }
    auto shadow_globals_buf = registry.get_shadow_globals_buffer();
    if (shadow_globals_buf) {
        desc_set->update_desc_set_buffer_named(
            shader_layouts::kShadowGlobals, {shadow_globals_buf});
    }
}

void LightRenderer::prepare(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) {
    (void)renderpass;
    (void)res;
    if (ctx.rhi) {
        try_init_uniform_buffers(*ctx.rhi);
        if (!_shadow_sampler) {
            rhi::SampleStateCreateInfo sampler_ci{};
            sampler_ci.min_filter_type = rhi::SamplerFilterType::SF_LINEAR;
            sampler_ci.mag_filter_type = rhi::SamplerFilterType::SF_LINEAR;
            sampler_ci.address_u = rhi::SamplerAddressMode::SAM_CLAMP_BORDER;
            sampler_ci.address_v = rhi::SamplerAddressMode::SAM_CLAMP_BORDER;
            sampler_ci.address_w = rhi::SamplerAddressMode::SAM_CLAMP_BORDER;
            sampler_ci.border_color = rhi::SamplerBorderColor::SBC_FLOAT_OPAQUE_WHITE;
            sampler_ci.scf = rhi::SamplerCompareFunction::SCF_LESS_OR_EQUAL;
            _shadow_sampler = ctx.rhi->create_sample_state(sampler_ci);
        }
        if (!_shadow_raw_sampler) {
            // Non-comparison sampler used by PCSS blocker search to read raw
            // depth values from the same D32 shadow textures. Nearest
            // filtering avoids depth-format linear filter feature requirements
            // and keeps blocker classification deterministic.
            rhi::SampleStateCreateInfo raw_ci{};
            raw_ci.min_filter_type = rhi::SamplerFilterType::SF_NEAREST;
            raw_ci.mag_filter_type = rhi::SamplerFilterType::SF_NEAREST;
            raw_ci.address_u = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            raw_ci.address_v = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            raw_ci.address_w = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            raw_ci.scf = rhi::SamplerCompareFunction::SCF_NEVER;
            _shadow_raw_sampler = ctx.rhi->create_sample_state(raw_ci);
        }
        if (!_emissive_fallback_texture) {
            // White 1x1 fallback so the material shader can always sample
            // emissive_tex_sampler; multiplies to zero when emissive_color is
            // black and yields emissiveFactor alone when no texture exists.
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
            _emissive_fallback_texture = ctx.rhi->create_texture(ci);
            const uint8_t white[4] = {255, 255, 255, 255};
            ctx.rhi->queue_update_texture(
                _emissive_fallback_texture, white, 4, 0, 0, false);
        }
        if (!_emissive_fallback_sampler) {
            rhi::SampleStateCreateInfo sampler_ci{};
            sampler_ci.min_filter_type = rhi::SamplerFilterType::SF_NEAREST;
            sampler_ci.mag_filter_type = rhi::SamplerFilterType::SF_NEAREST;
            sampler_ci.address_u = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            sampler_ci.address_v = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            sampler_ci.address_w = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            _emissive_fallback_sampler =
                ctx.rhi->create_sample_state(sampler_ci);
        }
        if (!_occlusion_fallback_texture) {
            // White 1x1 fallback so the material shader can always sample
            // occlusion_tex_sampler; with occlusion strength applied this
            // keeps surface.occlusion at 1.0 when no occlusion map exists.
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
            _occlusion_fallback_texture = ctx.rhi->create_texture(ci);
            const uint8_t white[4] = {255, 255, 255, 255};
            ctx.rhi->queue_update_texture(
                _occlusion_fallback_texture, white, 4, 0, 0, false);
        }
        if (!_occlusion_fallback_sampler) {
            rhi::SampleStateCreateInfo sampler_ci{};
            sampler_ci.min_filter_type = rhi::SamplerFilterType::SF_NEAREST;
            sampler_ci.mag_filter_type = rhi::SamplerFilterType::SF_NEAREST;
            sampler_ci.address_u = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            sampler_ci.address_v = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            sampler_ci.address_w = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
            _occlusion_fallback_sampler =
                ctx.rhi->create_sample_state(sampler_ci);
        }
    }
}

void LightRenderer::try_init_uniform_buffers(rhi::RHI& rhi) {
    if (_velocity_uniform_buf) {
        return;
    }

    _velocity_uniform_buf = std::make_shared<UniformBuffer>(rhi, 0,
                    sizeof(core::VelocityUniformBufferObject), 500);

    _light_counts_buf = std::make_shared<UniformBuffer>(rhi, 0, sizeof(CustomLightGlobals));
}

UniformBufferObject LightRenderer::create_uniform_buffer_obj(const RenderFrameContext& ctx,
            const DrawItem& item) {
    if (!ctx.world) {
        return UniformBufferObject(item.world_mat, glm::mat4(1.0f), glm::mat4(1.0f),
                                   glm::vec4(item.visibility, 0.0, 0.0, 0.0));
    }

    glm::mat4 view = ctx.world->camera.view_mat;
    glm::mat4 proj = ctx.world->camera.proj_mat;

    if (ctx.camera_info && item.jitter) {
        view = ctx.camera_info->view_mat;
        proj = ctx.camera_info->proj_mat;
    }

    UniformBufferObject ubo(item.world_mat, view, proj,
                            glm::vec4(item.visibility, 0.0, 0.0, 0.0));
    return ubo;
}

std::shared_ptr<Pipeline> LightRenderer::get_pipeline(const RenderFrameContext& ctx,
            const DrawItem& item,
            const LightInfo& light_info, rhi::SampleCount sample_count,
            uint32_t color_attachment_count, int cull_mode_override,
            const rhi::RenderTargetCreateInfo* render_target) {
    if (!ctx.world || !ctx.pipeline_cache) {
        return nullptr;
    }
    const MaterialSnapshot* material_snapshot = ctx.world->find_material(item.material_id);
    const MeshSnapshot* mesh_snapshot = ctx.world->find_mesh(item.mesh_id);
    if (!material_snapshot || !material_snapshot->material ||
        !mesh_snapshot || !mesh_snapshot->mesh) {
        return nullptr;
    }
    std::shared_ptr<sg::Material> material = material_snapshot->material;
    core::LightInfo node_light_info = material_snapshot->ability.enable_light
        ? light_info : core::LightInfo();
    if (material_snapshot->shader_desc.is_custom) {
        if (material_snapshot->shader_desc.lit) {
            node_light_info.directional_light_count = kMaxDirectionalLights;
            node_light_info.point_light_count = kMaxPointLights;
            node_light_info.spot_light_count = kMaxSpotLights;
            node_light_info.environment_light_count =
                (material_snapshot->ability.enable_environment &&
                 light_info.environment_light_count > 0) ? 1 : 0;
        }
        else {
            node_light_info = core::LightInfo{};
        }
    }
    PipelineFeature feature(node_light_info, material,
                            mesh_snapshot->mesh->get_vtx_attrs(),
                            sample_count, color_attachment_count,
                            cull_mode_override);
    return ctx.pipeline_cache->get_or_create_material_pipeline(feature, render_target);
}

void LightRenderer::execute(const RenderFrameContext& ctx,
            FgRenderPass& renderpass, const PassResources& res) {
    (void)renderpass;
    if (!ctx.world || !ctx.registry || !ctx.rhi) {
        return;
    }
    const RenderWorld& world = *ctx.world;
    RenderResourceRegistry& registry = *ctx.registry;
    rhi::RHI& rhi = *ctx.rhi;

    const core::LightInfo& light_info = world.lights.info;
    if (!world.camera.valid) {
        return;
    }

    if (_is_first_frame) {
        _pre_proj_mat = world.camera.proj_mat;
        _pre_view_mat = world.camera.view_mat;
        _is_first_frame = false;
    }

    uint32_t active_idx = 0;

    rhi::SampleCount sample_count = res.render_target
            ? res.render_target->get_sample_count()
            : rhi::SampleCount::SC_COUNT_1;
    uint32_t color_attachment_count = res.render_target
            ? res.render_target->get_color_attachment_count()
            : 1;
    const rhi::RenderTargetCreateInfo* render_target_info = res.render_target
            ? &res.render_target->get_create_info()
            : nullptr;

    // Shadow layers share one underlying array/cube-array image; binding the
    // texture uses its full default view required by the shadow samplers.
    auto find_shadow_input = [&](const std::string& resource_name) -> rhi::TextureRef {
        const auto& inputs = renderpass.get_inputs();
        for (size_t i = 0; i < inputs.size(); ++i) {
            if (inputs[i] != resource_name) {
                continue;
            }
            if (i < res.input_textures.size()) {
                return res.input_textures[i];
            }
            return nullptr;
        }
        return nullptr;
    };
    rhi::TextureRef shadow_texture =
        find_shadow_input(ShadowRenderer::cascade_resource_name(0));
    rhi::TextureRef spot_shadow_texture =
        find_shadow_input(ShadowRenderer::spot_resource_name(0));
    rhi::TextureRef point_shadow_texture = _declare_point_shadow_inputs
        ? find_shadow_input(ShadowRenderer::point_face_resource_name(0, 0))
        : nullptr;

    auto render_mesh = [&](std::shared_ptr<Pipeline> pipeline, const DrawItem& item,
                           uint16_t instance_count,
                           std::shared_ptr<core::DescriptorSet> desc_set) {
        if (!pipeline) {
            return;
        }
        auto draw_info = registry.get_mesh_draw_info(item.mesh_id);
        auto& primitive = draw_info.primitive;
        if (primitive.vtx_bufs.empty() || !primitive.idx_buf) {
            return;
        }
        for (const auto& vtx_buf : primitive.vtx_bufs) {
            if (!vtx_buf.buffer) {
                return;
            }
        }
        if (desc_set) {
            primitive.desc_set = desc_set->get_rhi_desc_set();
        }
        rhi.draw(pipeline->get_rhi_pipeline(), primitive, 0,
                 draw_info.index_count, instance_count);
    };

    auto render_nodes = [&, this](const std::vector<const DrawItem*>& input_items,
                                  int cull_mode_override = -1) {

        // Resolve the pipeline cull mode for an item: command override wins
        // over the material cull mode, then negative-determinant winding flip
        // is applied.
        auto resolve_cull_mode = [&](const DrawItem& item) -> int {
            const MaterialSnapshot* material_snapshot =
                world.find_material(item.material_id);
            const uint32_t base_cull_mode = cull_mode_override >= 0
                ? (static_cast<uint32_t>(cull_mode_override) & 0x3u)
                : (material_snapshot ? material_snapshot->ability.cull_mode
                                     : 0u);
            return static_cast<int>(
                effective_cull_mode(base_cull_mode, item.winding_flipped));
        };

        std::vector<std::vector<const DrawItem*>> node_arrs;
        // Key opaque instancing groups by (material_id, winding_flipped) so
        // mirrored instances never share a pipeline with non-mirrored ones.
        using OpaqueGroupKey = std::pair<uint64_t, bool>;
        std::unordered_map<uint64_t, std::map<OpaqueGroupKey, uint16_t>> nodes_map;
        std::vector<std::vector<const DrawItem*>> buf_nodes_arr;
        for (uint32_t i = 0; i < input_items.size(); i++) {
            const DrawItem* item = input_items[i];
            if (!item || !item->visible) {
                continue;
            }
            // 半透明节点不使用instance 渲染优化
            if (item->transparent) {
                node_arrs.emplace_back(std::vector<const DrawItem*>({item}));
                continue;
            }
            const OpaqueGroupKey group_key{item->material_id,
                                           item->winding_flipped};
            auto& mesh_map = nodes_map[item->mesh_id];
            auto it = mesh_map.find(group_key);
            if (it == mesh_map.end()) {
                const uint16_t idx = static_cast<uint16_t>(buf_nodes_arr.size());
                mesh_map.insert({group_key, idx});
                buf_nodes_arr.emplace_back(std::vector<const DrawItem*>());
                it = mesh_map.find(group_key);
            }
            buf_nodes_arr[it->second].emplace_back(item);
        }

        for (uint16_t idx = 0; idx < buf_nodes_arr.size(); idx++) {

            const std::vector<const DrawItem*>& buf_node_arr = buf_nodes_arr[idx];
            if (buf_node_arr.size() < MAX_UNIFORM_BUFFER_OBJECT_COUNT) {
                node_arrs.emplace_back(buf_node_arr);
                continue;
            }
            uint16_t start_idx = 0;
            while (true) {
                uint16_t end_idx = start_idx + MAX_UNIFORM_BUFFER_OBJECT_COUNT;
                if (end_idx < buf_node_arr.size()) {
                    node_arrs.emplace_back(
                            std::vector<const DrawItem*>(buf_node_arr.begin() + start_idx,
                                    buf_node_arr.begin() + end_idx));
                } else {
                    node_arrs.emplace_back(
                            std::vector<const DrawItem*>(buf_node_arr.begin() + start_idx,
                                    buf_node_arr.end()));
                    break;
                }
                start_idx += MAX_UNIFORM_BUFFER_OBJECT_COUNT;
            }
        }

        for (uint16_t i = 0; i < node_arrs.size(); i++) {

            const DrawItem* first_item = node_arrs[i][0];
            const MaterialSnapshot* material_snapshot =
                world.find_material(first_item->material_id);
            if (!material_snapshot) {
                continue;
            }
            auto pipeline = get_pipeline(ctx, *first_item, light_info, sample_count,
                                         color_attachment_count,
                                         resolve_cull_mode(*first_item),
                                         render_target_info);
            if (!pipeline) {
                continue;
            }
            std::shared_ptr<core::DescriptorSet> desc_set =
                registry.get_descriptor_set(first_item->node_id, *pipeline);
            if (!desc_set) {
                continue;
            }

            if (material_snapshot->diffuse_texture.id) {
                auto texture = registry.get_texture(material_snapshot->diffuse_texture.id);
                if (texture.valid()) {
                    desc_set->update_desc_set_texture_named(
                        "tex_sampler", texture.sampler, texture.texture);
                }
            }
            // Every compiled material variant now declares the emissive
            // sampler at binding 39, so always bind it for lit and unlit
            // materials alike.
            {
                rhi::TextureRef emissive_texture = _emissive_fallback_texture;
                rhi::SampleStateRef emissive_sampler = _emissive_fallback_sampler;
                if (material_snapshot->emissive_texture.id) {
                    auto texture = registry.get_texture(
                        material_snapshot->emissive_texture.id);
                    if (texture.valid()) {
                        emissive_texture = texture.texture;
                        emissive_sampler = texture.sampler;
                    }
                }
                if (emissive_texture) {
                    desc_set->update_desc_set_texture_named(
                        shader_layouts::kEmissiveTexture, emissive_sampler,
                        emissive_texture);
                }
            }
            // Every compiled material variant declares the occlusion sampler at
            // binding 40, so always bind it with the same white fallback path.
            {
                rhi::TextureRef occlusion_texture = _occlusion_fallback_texture;
                rhi::SampleStateRef occlusion_sampler = _occlusion_fallback_sampler;
                if (material_snapshot->occlusion_texture.id) {
                    auto texture = registry.get_texture(
                        material_snapshot->occlusion_texture.id);
                    if (texture.valid()) {
                        occlusion_texture = texture.texture;
                        occlusion_sampler = texture.sampler;
                    }
                }
                if (occlusion_texture) {
                    desc_set->update_desc_set_texture_named(
                        shader_layouts::kOcclusionTexture, occlusion_sampler,
                        occlusion_texture);
                }
            }
            if (_shadow_sampler && shadow_texture) {
                desc_set->update_desc_set_texture_named(
                    shader_layouts::kShadowMap, _shadow_sampler, shadow_texture);
            }
            if (_shadow_raw_sampler && shadow_texture) {
                desc_set->update_desc_set_texture_named(
                    shader_layouts::kShadowMapRaw, _shadow_raw_sampler,
                    shadow_texture);
            }
            if (_shadow_sampler && spot_shadow_texture) {
                desc_set->update_desc_set_texture_named(
                    shader_layouts::kSpotShadowMap, _shadow_sampler,
                    spot_shadow_texture);
            }
            if (_shadow_raw_sampler && spot_shadow_texture) {
                desc_set->update_desc_set_texture_named(
                    shader_layouts::kSpotShadowMapRaw, _shadow_raw_sampler,
                    spot_shadow_texture);
            }
            if (_shadow_sampler && point_shadow_texture) {
                desc_set->update_desc_set_texture_named(
                    shader_layouts::kPointShadowMap, _shadow_sampler,
                    point_shadow_texture);
            }
            if (_shadow_raw_sampler && point_shadow_texture) {
                desc_set->update_desc_set_texture_named(
                    shader_layouts::kPointShadowMapRaw, _shadow_raw_sampler,
                    point_shadow_texture);
            }

            auto fragment_uniform_buf =
                registry.get_material_fragment_buffer(material_snapshot->id);
            if (fragment_uniform_buf) {
                desc_set->update_desc_set_buffer_named(
                    "frag_uni_buf",
                    std::vector<std::shared_ptr<core::UniformBuffer>>{fragment_uniform_buf});
            }

            if (material_snapshot->ability.enable_skin && first_item->skin_id != 0) {
                auto palette_matrices_buf =
                    registry.get_skin_palette_buffer(first_item->skin_id);
                if (palette_matrices_buf) {
                    desc_set->update_desc_set_buffer_named(
                        "u_matrix_palettes",
                        std::vector<std::shared_ptr<core::UniformBuffer>>{palette_matrices_buf}, 1);
                }
            }

            try_update_light_data(world, *first_item, *material_snapshot, ctx, desc_set);

            for (uint16_t j = 0; j < node_arrs[i].size(); j++) {
                const DrawItem* item = node_arrs[i][j];

                VelocityUniformBufferObject velocity_uniform_buf_obj;
                const glm::mat4 pre_world_mat =
                    registry.get_node_pre_world_mat(item->node_id, item->world_mat);
                velocity_uniform_buf_obj.current_world_view_proj_mat =
                    world.camera.proj_mat * world.camera.view_mat * item->world_mat;
                velocity_uniform_buf_obj.pre_world_view_proj_mat =
                    _pre_proj_mat * _pre_view_mat * pre_world_mat;
                _velocity_uniform_buf->set_active_element(active_idx);
                _velocity_uniform_buf->update((const uint8_t*) &velocity_uniform_buf_obj,
                            sizeof(core::VelocityUniformBufferObject), 0, false);
                desc_set->update_desc_set_buffer_named(
                    "velocity_ubo_arr",
                    std::vector<std::shared_ptr<core::UniformBuffer>>{_velocity_uniform_buf}, 1, j);

                auto node_ubo = registry.get_node_uniform_buffer(item->node_id);
                auto ubo = create_uniform_buffer_obj(ctx, *item);
                node_ubo->update((const uint8_t*) &ubo, sizeof(core::UniformBufferObject), 0, false);
                desc_set->update_desc_set_buffer_named(
                    "ubo_arr",
                    std::vector<std::shared_ptr<core::UniformBuffer>>{node_ubo}, 1, j);
                ++active_idx;
            }
        }

        for (uint16_t i = 0; i < node_arrs.size(); i++) {

            const DrawItem* first_item = node_arrs[i][0];
            auto pipeline = get_pipeline(ctx, *first_item, light_info, sample_count,
                                         color_attachment_count,
                                         resolve_cull_mode(*first_item),
                                         render_target_info);
            if (!pipeline) {
                continue;
            }
            uint16_t instance_count = static_cast<uint16_t>(node_arrs[i].size());
            auto desc_set = registry.get_descriptor_set(first_item->node_id, *pipeline);
            render_mesh(pipeline, *first_item, instance_count, desc_set);
        }

    };

    auto to_ptr_list = [](const std::vector<DrawItem>& items) {
        std::vector<const DrawItem*> pointers;
        pointers.reserve(items.size());
        for (const auto& item : items) {
            pointers.push_back(&item);
        }
        return pointers;
    };

    render_nodes(to_ptr_list(world.opaque_items));
    // Single-sided transparent items already carry their authored cull mode;
    // they are pre-sorted back-to-front by RenderWorldExtractor.
    render_nodes(to_ptr_list(world.transparent_items));
    // Double-sided transparent items are drawn in two passes so each side is
    // blended in back-to-front order: back faces (cull front) then front faces
    // (cull back).
    const auto double_sided_transparent =
        to_ptr_list(world.double_sided_transparent_items);
    render_nodes(double_sided_transparent, 1);
    render_nodes(double_sided_transparent, 2);

    _pre_proj_mat = world.camera.proj_mat;
    _pre_view_mat = world.camera.view_mat;
}
