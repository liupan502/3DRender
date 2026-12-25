#include <core/renderers/light_renderer.h>
#include <core/pipeline.h>
#include <core/pipeline_manager.h>
#include <core/buffer.h>
#include <core/descriptor.h>
#include <core/command_buffer.h>
#include <core/render_cache.h>
#include <scenegraph/scene_graph.h>
#include <scenegraph/components/skin.h>
#include <algorithm>
#include <map>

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

void LightRenderer::try_update_light_data(std::shared_ptr<sg::Node> node,
                                    const RenderFrameContext& ctx,
                                    std::shared_ptr<core::DescriptorSet> desc_set) {
    if (!ctx.scene || !ctx.cache || !desc_set) {
        return;
    }
    sg::Scene* scene = ctx.scene;
    RenderCache& cache = *ctx.cache;
    std::shared_ptr<sg::Material> material = node->get_component<sg::Material>();
    if (!material) {
        return;
    }
    const bool custom_material = material->is_custom();

    if (custom_material) {
        auto custom_param_buf = cache.get_material_custom_buffer(*material);
        if (custom_param_buf) {
            desc_set->update_desc_set_buffer({custom_param_buf});
        }
        for (auto& texture_slot : material->get_custom_textures()) {
            if (texture_slot.texture) {
                auto texture = cache.get_texture(texture_slot.texture.get());
                if (texture.valid()) {
                    desc_set->update_desc_set_texture(texture.sampler, texture.texture,
                        texture_slot.binding);
                }
            }
        }
        if (!material->get_shader_desc().lit) {
            return;
        }
    }
    else if (!material->get_light_enabled()) {
        return;
    }

    core::LightInfo node_light_info = scene->get_light_info();

    auto d_buffers = cache.get_directional_light_buffers();
    auto s_buffer = cache.get_spot_light_buffer();
    auto p_buffer = cache.get_point_light_buffer();
    auto l_buffer = cache.get_light_vertex_buffer();

    if (custom_material) {
        CustomLightGlobals globals{};
        globals.counts = glm::ivec4(
            std::min(node_light_info.directional_light_count, kMaxDirectionalLights),
            std::min(node_light_info.point_light_count, kMaxPointLights),
            std::min(node_light_info.spot_light_count, kMaxSpotLights),
            material->get_environment_enabled() && node_light_info.environment_light_count ? 1 : 0);

        auto point_nodes = scene->get_light_manager()->get_point_light_nodes();
        for (uint32_t i = 0; i < point_nodes.size() && i < kMaxPointLights; ++i) {
            glm::mat4 world_mat = point_nodes[i]->get_component<sg::Transform>()->get_world_matrix();
            globals.point_positions[i] = world_mat[3];
        }
        auto spot_nodes = scene->get_light_manager()->get_spot_light_nodes();
        for (uint32_t i = 0; i < spot_nodes.size() && i < kMaxSpotLights; ++i) {
            glm::mat4 world_mat = spot_nodes[i]->get_component<sg::Transform>()->get_world_matrix();
            globals.spot_positions[i] = world_mat[3];
        }
        auto camera = scene->get_active_camera();
        if (camera) {
            globals.camera_position = glm::vec4(camera->get_pos(), 1.0f);
        }

        _light_counts_buf->update((const uint8_t*)&globals, sizeof(globals));
        desc_set->update_desc_set_buffer({_light_counts_buf});

        if (d_buffers.size()) {
            desc_set->update_desc_set_buffer(d_buffers, kMaxDirectionalLights);
        }
        if (s_buffer) {
            desc_set->update_desc_set_buffer({s_buffer});
        }
        if (p_buffer) {
            desc_set->update_desc_set_buffer({p_buffer});
        }

        if (material->get_environment_enabled() && node_light_info.environment_light_count) {
            auto prefiltered = cache.get_texture(scene->get_light_manager()->get_prefiltered_tex().get());
            auto dfg = cache.get_texture(scene->get_light_manager()->get_dfg_tex().get());
            if (prefiltered.valid()) {
                desc_set->update_desc_set_texture(prefiltered.sampler, prefiltered.texture, 15);
            }
            if (dfg.valid()) {
                desc_set->update_desc_set_texture(dfg.sampler, dfg.texture, 16);
            }
            auto sh_buf = cache.get_sh_buffer();
            if (sh_buf) {
                desc_set->update_desc_set_buffer({sh_buf});
            }
        }

        auto pbr_params_buf = cache.get_material_pbr_buffer(*material);
        if (pbr_params_buf) {
            desc_set->update_desc_set_buffer({pbr_params_buf});
        }
        return;
    }

    if (node_light_info.directional_light_count && d_buffers.size()) {
        desc_set->update_desc_set_buffer(d_buffers, node_light_info.directional_light_count);
    }

    if (node_light_info.spot_light_count && s_buffer) {
        desc_set->update_desc_set_buffer(std::vector<std::shared_ptr<core::UniformBuffer>>{s_buffer}, node_light_info.spot_light_count);
    }

    if (node_light_info.point_light_count && p_buffer) {
        desc_set->update_desc_set_buffer(std::vector<std::shared_ptr<core::UniformBuffer>>{p_buffer}, node_light_info.point_light_count);
    }

    if (material->get_environment_enabled() && node_light_info.environment_light_count) {
        auto prefiltered = cache.get_texture(scene->get_light_manager()->get_prefiltered_tex().get());
        auto dfg = cache.get_texture(scene->get_light_manager()->get_dfg_tex().get());
        if (prefiltered.valid()) {
            desc_set->update_desc_set_texture(prefiltered.sampler, prefiltered.texture, 15);
        }
        if (dfg.valid()) {
            desc_set->update_desc_set_texture(dfg.sampler, dfg.texture, 16);
        }
        auto sh_buf = cache.get_sh_buffer();
        if (sh_buf) {
            desc_set->update_desc_set_buffer({sh_buf});
        }
    }

    auto pbr_params_buf = cache.get_material_pbr_buffer(*material);
    if (pbr_params_buf) {
        desc_set->update_desc_set_buffer({pbr_params_buf});
    }

    if (l_buffer)
    {
        desc_set->update_desc_set_buffer(std::vector<std::shared_ptr<core::UniformBuffer>>{l_buffer});
    }

}

void LightRenderer::prepare_renderpass(const RenderFrameContext& ctx, FgRenderPass* renderpass, const PassResources& res) {
    (void)ctx;
    (void)renderpass;
    (void)res;
    try_init_uniform_buffers();
}

void LightRenderer::try_init_uniform_buffers() {
    if (_velocity_uniform_buf || !_rhi) {
        return;
    }

    _velocity_uniform_buf = std::make_shared<UniformBuffer>(*_rhi, 25,
                    sizeof(core::VelocityUniformBufferObject), 500);

    _light_counts_buf = std::make_shared<UniformBuffer>(*_rhi, 19, sizeof(CustomLightGlobals));
}

UniformBufferObject LightRenderer::create_uniform_buffer_obj(std::shared_ptr<sg::Node> node, 
            std::shared_ptr<sg::Camera> camera) {
    
    glm::mat4 view = camera->get_view();
    glm::mat4 proj = camera->get_projection();

    if (_camera_info && node->is_jitter()) {
        view = _camera_info->view_mat;
        proj = _camera_info->proj_mat;
    }

    UniformBufferObject ubo(node->get_component<sg::Transform>()->get_world_matrix(),
                                          view, proj,
                                          glm::vec4(node->get_visibility(), 0.0, 0.0, 0.0));
    return ubo;
}

std::shared_ptr<Pipeline> LightRenderer::get_pipeline(std::shared_ptr<sg::Node> node,
            const LightInfo& light_info, rhi::SampleCount sample_count,
            uint32_t color_attachment_count, int cull_mode_override) {
    std::shared_ptr<sg::Material> material = node->get_component<sg::Material>();
    core::LightInfo node_light_info = material->get_ability().enable_light ? light_info : core::LightInfo();
    if (material->is_custom()) {
        if (material->get_shader_desc().lit) {
            node_light_info.directional_light_count = kMaxDirectionalLights;
            node_light_info.point_light_count = kMaxPointLights;
            node_light_info.spot_light_count = kMaxSpotLights;
            node_light_info.environment_light_count =
                (material->get_environment_enabled() && light_info.environment_light_count > 0) ? 1 : 0;
        }
        else {
            node_light_info = core::LightInfo{};
        }
    }
    auto pipeline = get_pipeline_mgr()->get_pipeline(node_light_info, material,
                                                                        node->get_mesh()->get_vtx_attrs(),
                                                                        sample_count, color_attachment_count,
                                                                        cull_mode_override);
    return pipeline;

}

void LightRenderer::render_scene(const RenderFrameContext& ctx,
            const PassResources& res) {
    if (!ctx.scene || !ctx.cache || !ctx.rhi || !_rhi) {
        return;
    }
    sg::Scene* scene = ctx.scene;
    RenderCache& cache = *ctx.cache;
    rhi::RHI& rhi = *ctx.rhi;

    core::LightInfo light_info = scene->get_light_info();
    auto tmp_nodes = scene->get_renderable_nodes();
    std::vector<std::shared_ptr<sg::Node>> opaque_nodes;
    std::vector<std::shared_ptr<sg::Node>> transparent_nodes;
    for (auto node : tmp_nodes) {
        if (node->is_transparent()) {
            transparent_nodes.emplace_back(node);
        }
        else {
            opaque_nodes.emplace_back(node);
        }
    }

    std::shared_ptr<sg::PerspectiveCamera> camera = std::dynamic_pointer_cast<sg::PerspectiveCamera>(scene->get_active_camera());
    if (!camera) {
        return;
    }

    // camera->set_aspect_ratio(_viewport.width / (float)_viewport.height);

    if (_is_first_frame) {
        _pre_proj_mat = camera->get_projection();
        _pre_view_mat = camera->get_view();
        _is_first_frame = false;
    }
    
    uint32_t active_idx = 0;

    rhi::SampleCount sample_count = res.render_target
            ? res.render_target->get_sample_count()
            : rhi::SampleCount::SC_COUNT_1;
    uint32_t color_attachment_count = res.render_target
            ? res.render_target->get_color_attachment_count()
            : 1;

    auto render_mesh = [&](std::shared_ptr<Pipeline> pipeline, std::shared_ptr<sg::Node> node, uint16_t instance_count, std::shared_ptr<core::DescriptorSet> desc_set) {
        auto mesh = node->get_mesh();
        if (!mesh) {
            return;
        }
        auto primitive = cache.get_render_primitive(*node);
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
        rhi.draw(pipeline->get_rhi_pipeline(), primitive, 0, mesh->get_indice_count(), instance_count);
    };


    auto render_nodes = [&, this](const std::vector<std::shared_ptr<sg::Node>>& input_nodes,
                                  int cull_mode_override = -1) {

        std::vector<std::vector<std::shared_ptr<sg::Node>>> node_arrs;
        std::map<std::shared_ptr<sg::Mesh>, std::map<std::shared_ptr<sg::Material>, uint16_t >> nodes_map;
        std::vector<std::vector<std::shared_ptr<sg::Node>>> buf_nodes_arr;
        for (uint32_t i = 0; i < input_nodes.size(); i++) {
            auto node = input_nodes[i];
            if (!node->is_visible()) {
                continue;
            }
            // 半透明节点不使用instance 渲染优化
            if (node->is_transparent()) {
                node_arrs.emplace_back(std::vector<std::shared_ptr<sg::Node>>({node}));
                continue;
            }
            auto mesh = node->get_mesh();
            auto mat = node->get_component<sg::Material>();
            if (nodes_map.find(mesh) == nodes_map.end()) {
                nodes_map.insert({mesh, std::map<std::shared_ptr<sg::Material>, uint16_t>()});
            }

            if (nodes_map[mesh].find(mat) == nodes_map[mesh].end()) {
                nodes_map[mesh].insert({mat, buf_nodes_arr.size()});
                buf_nodes_arr.emplace_back(std::vector<std::shared_ptr<sg::Node>>());
            }
            uint16_t idx = nodes_map[mesh][mat];
            buf_nodes_arr[idx].emplace_back(node);
        }

        for (uint16_t idx = 0; idx < buf_nodes_arr.size(); idx++) {

            const std::vector <std::shared_ptr<sg::Node>> &buf_node_arr = buf_nodes_arr[idx];
            if (buf_node_arr.size() < MAX_UNIFORM_BUFFER_OBJECT_COUNT) {
                node_arrs.emplace_back(std::move(buf_node_arr));
                continue;
            }
            uint16_t start_idx = 0;
            while (true) {
                uint16_t end_idx = start_idx + MAX_UNIFORM_BUFFER_OBJECT_COUNT;
                if (end_idx < buf_node_arr.size()) {
                    node_arrs.emplace_back(
                            std::vector < std::shared_ptr < sg::Node >> (buf_node_arr.begin() + start_idx,
                                    buf_node_arr.begin() + end_idx));
                } else {
                    node_arrs.emplace_back(
                            std::vector < std::shared_ptr < sg::Node >> (buf_node_arr.begin() + start_idx,
                                    buf_node_arr.end()));
                    break;
                }
                start_idx += MAX_UNIFORM_BUFFER_OBJECT_COUNT;
            }
        }

        for (uint16_t i = 0; i < node_arrs.size(); i++) {

            auto node = node_arrs[i][0];
            std::shared_ptr<sg::Material> material = node->get_component<sg::Material>();
            auto pipeline = get_pipeline(node, light_info, sample_count, color_attachment_count,
                                         cull_mode_override);
            std::shared_ptr<core::DescriptorSet> desc_set = cache.get_descriptor_set(*node, *pipeline);

            std::shared_ptr<sg::Texture> tex_diffuse = material->get_tex(sg::TEXTURE_TYPE_DIFFUSE);
            if (tex_diffuse) {
                auto texture = cache.get_texture(tex_diffuse.get());
                if (texture.valid()) {
                    desc_set->update_desc_set_texture(texture.sampler, texture.texture, 10);
                }
            }

            auto fragment_uniform_buf = cache.get_material_fragment_buffer(*material);
            if (fragment_uniform_buf) {
                desc_set->update_desc_set_buffer(std::vector<std::shared_ptr<core::UniformBuffer>>{fragment_uniform_buf});
            }

            auto skin = node->get_component<sg::Skin>();
            if (material->get_skin_enabled() && skin) {
                auto palette_matrices_buf = cache.get_skin_palette_buffer(*skin);
                desc_set->update_desc_set_buffer(std::vector<std::shared_ptr<core::UniformBuffer>>{palette_matrices_buf}, 1);
            }

            try_update_light_data(node, ctx, desc_set);

            for (uint16_t j = 0; j < node_arrs[i].size(); j++) {

                VelocityUniformBufferObject velocity_uniform_buf_obj;
                glm::mat4 world_mat = node_arrs[i][j]->get_component<sg::Transform>()->get_world_matrix();
                velocity_uniform_buf_obj.current_world_view_proj_mat = camera->get_projection() * camera->get_view() * world_mat;
                velocity_uniform_buf_obj.pre_world_view_proj_mat = _pre_proj_mat * _pre_view_mat * node_arrs[i][j]->get_pre_world_mat();
                _velocity_uniform_buf->set_active_element(active_idx);
                _velocity_uniform_buf->update((const uint8_t*) &velocity_uniform_buf_obj, 
                            sizeof(core::VelocityUniformBufferObject), 0, false);
                desc_set->update_desc_set_buffer(std::vector<std::shared_ptr<core::UniformBuffer>>{_velocity_uniform_buf}, 1, j);            

                auto node_ubo = cache.get_node_uniform_buffer(*node_arrs[i][j]);
                auto ubo = create_uniform_buffer_obj(node_arrs[i][j], camera);
                node_ubo->update((const uint8_t*) &ubo, sizeof(core::UniformBufferObject), 0, false);
                desc_set->update_desc_set_buffer(std::vector<std::shared_ptr<core::UniformBuffer>>{node_ubo}, 1, j);
                ++active_idx;
            }
        }


        for (uint16_t i = 0; i < node_arrs.size(); i++) {

            auto node = node_arrs[i][0];
            auto pipeline = get_pipeline(node, light_info, sample_count, color_attachment_count,
                                         cull_mode_override);
            uint16_t instance_count = node_arrs[i].size();
            auto desc_set = cache.get_descriptor_set(*node, *pipeline);
            render_mesh(pipeline, node, instance_count, desc_set);
        }


    };

    //vkCmdSetViewport(cmd_buf->get(), 0, 1, &_viewport);


    render_nodes(opaque_nodes);
    render_nodes(transparent_nodes, 2);

    std::vector<std::shared_ptr<sg::Node>> double_side_transparent_nodes;
    for (auto node : transparent_nodes) {
        if (!node->get_component<sg::Material>()) {
            continue;
        }
        if (node->get_rendering_side() == sg::RENDERING_DOUBLE_SIDE) {
            double_side_transparent_nodes.emplace_back(node);
        }
    }
    render_nodes(double_side_transparent_nodes, 1);

    _pre_proj_mat = camera->get_projection();
    _pre_view_mat = camera->get_view();

    for (auto node : tmp_nodes) {
        node->set_pre_world_mat(node->get_component<sg::Transform>()->get_world_matrix());
    }
}

CreatePipelineFunc LightRenderer::get_pipeline_creator() {
    CreatePipelineFunc cp = [](rhi::RHI& rhi, PipelineFeature feature,
                               std::shared_ptr<FgRenderPass> fg_renderpass ,
                               uint16_t subpass_idx) -> std::shared_ptr<Pipeline>{
        return std::make_shared<BasePipeline>(rhi, fg_renderpass, subpass_idx, feature);
    };

    return cp;
}

