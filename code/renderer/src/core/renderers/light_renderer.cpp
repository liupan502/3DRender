#include <core/renderers/light_renderer.h>
#include <core/fg/fg_render_pass.h>
#include <core/pipeline.h>
#include <core/pipeline_manager.h>
#include <core/buffer.h>
#include <core/descriptor.h>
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

void LightRenderer::declare_pass(FgRenderPass& main_pass, const PassDeclareContext& ctx) {
    const rhi::SampleCount samples = ctx.sample_count;
    const rhi::SwapchainInfo swapchain_info = ctx.swapchain_info;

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

void LightRenderer::prepare(const RenderFrameContext& ctx, FgRenderPass& renderpass, const PassResources& res) {
    (void)renderpass;
    (void)res;
    if (ctx.rhi) {
        try_init_uniform_buffers(*ctx.rhi);
    }
}

void LightRenderer::try_init_uniform_buffers(rhi::RHI& rhi) {
    if (_velocity_uniform_buf) {
        return;
    }

    _velocity_uniform_buf = std::make_shared<UniformBuffer>(rhi, 25,
                    sizeof(core::VelocityUniformBufferObject), 500);

    _light_counts_buf = std::make_shared<UniformBuffer>(rhi, 19, sizeof(CustomLightGlobals));
}

UniformBufferObject LightRenderer::create_uniform_buffer_obj(const RenderFrameContext& ctx,
            std::shared_ptr<sg::Node> node, std::shared_ptr<sg::Camera> camera) {
    
    glm::mat4 view = camera->get_view();
    glm::mat4 proj = camera->get_projection();

    if (ctx.camera_info && node->is_jitter()) {
        view = ctx.camera_info->view_mat;
        proj = ctx.camera_info->proj_mat;
    }

    UniformBufferObject ubo(node->get_component<sg::Transform>()->get_world_matrix(),
                                          view, proj,
                                          glm::vec4(node->get_visibility(), 0.0, 0.0, 0.0));
    return ubo;
}

std::shared_ptr<Pipeline> LightRenderer::get_pipeline(const RenderFrameContext& ctx,
            std::shared_ptr<sg::Node> node,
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
    auto pipeline = ctx.pipeline_mgr->get_pipeline(node_light_info, material,
                                                                        node->get_mesh()->get_vtx_attrs(),
                                                                        sample_count, color_attachment_count,
                                                                        cull_mode_override);
    return pipeline;

}

void LightRenderer::execute(const RenderFrameContext& ctx,
            FgRenderPass& renderpass, const PassResources& res) {
    (void)renderpass;
    if (!ctx.scene || !ctx.cache || !ctx.rhi) {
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
            auto pipeline = get_pipeline(ctx, node, light_info, sample_count, color_attachment_count,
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
                auto ubo = create_uniform_buffer_obj(ctx, node_arrs[i][j], camera);
                node_ubo->update((const uint8_t*) &ubo, sizeof(core::UniformBufferObject), 0, false);
                desc_set->update_desc_set_buffer(std::vector<std::shared_ptr<core::UniformBuffer>>{node_ubo}, 1, j);
                ++active_idx;
            }
        }


        for (uint16_t i = 0; i < node_arrs.size(); i++) {

            auto node = node_arrs[i][0];
            auto pipeline = get_pipeline(ctx, node, light_info, sample_count, color_attachment_count,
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

CreatePipelineFunc LightRenderer::get_pipeline_creator() const {
    CreatePipelineFunc cp = [](rhi::RHI& rhi, PipelineFeature feature) -> std::shared_ptr<Pipeline>{
        return std::make_shared<BasePipeline>(rhi, feature);
    };

    return cp;
}

