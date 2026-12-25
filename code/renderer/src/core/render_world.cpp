#include <core/render_world.h>

#include <scenegraph/scene.h>
#include <scenegraph/node.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <scenegraph/components/skin.h>
#include <scenegraph/components/transform.h>
#include <scenegraph/components/camera.h>
#include <scenegraph/light_manager.h>

#include <algorithm>
#include <memory>

namespace zr {
namespace core {

namespace {

uint64_t mix_hash(uint64_t hash, uint64_t value) {
    hash ^= value;
    hash *= 1099511628211ull;
    return hash;
}

uint64_t compute_item_version(const DrawItem& item) {
    uint64_t hash = 1469598103934665603ull;
    hash = mix_hash(hash, item.node_id);
    hash = mix_hash(hash, item.node_version);
    hash = mix_hash(hash, item.transform_version);
    hash = mix_hash(hash, item.mesh_id);
    hash = mix_hash(hash, item.mesh_version);
    hash = mix_hash(hash, item.material_id);
    hash = mix_hash(hash, item.material_version);
    hash = mix_hash(hash, item.skin_id);
    hash = mix_hash(hash, item.skin_version);
    hash = mix_hash(hash, item.diffuse_texture_id);
    hash = mix_hash(hash, item.diffuse_texture_version);
    hash = mix_hash(hash, item.visible ? 1u : 0u);
    hash = mix_hash(hash, item.transparent ? 1u : 0u);
    hash = mix_hash(hash, static_cast<uint64_t>(item.rendering_side));
    return hash;
}

}  // namespace

const MeshSnapshot* RenderWorld::find_mesh(uint64_t id) const {
    auto it = _mesh_lookup.find(id);
    if (it == _mesh_lookup.end()) {
        return nullptr;
    }
    return &meshes[it->second];
}

const MaterialSnapshot* RenderWorld::find_material(uint64_t id) const {
    auto it = _material_lookup.find(id);
    if (it == _material_lookup.end()) {
        return nullptr;
    }
    return &materials[it->second];
}

const SkinSnapshot* RenderWorld::find_skin(uint64_t id) const {
    auto it = _skin_lookup.find(id);
    if (it == _skin_lookup.end()) {
        return nullptr;
    }
    return &skins[it->second];
}

const TextureSnapshot* RenderWorld::find_texture(uint64_t id) const {
    auto it = _texture_lookup.find(id);
    if (it == _texture_lookup.end()) {
        return nullptr;
    }
    return &textures[it->second];
}

void RenderWorld::rebuild_lookup() {
    _mesh_lookup.clear();
    _material_lookup.clear();
    _skin_lookup.clear();
    _texture_lookup.clear();
    for (size_t i = 0; i < meshes.size(); ++i) {
        _mesh_lookup[meshes[i].id] = i;
    }
    for (size_t i = 0; i < materials.size(); ++i) {
        _material_lookup[materials[i].id] = i;
    }
    for (size_t i = 0; i < skins.size(); ++i) {
        _skin_lookup[skins[i].id] = i;
    }
    for (size_t i = 0; i < textures.size(); ++i) {
        _texture_lookup[textures[i].id] = i;
    }
}

void RenderWorldExtractor::extract(sg::Scene& scene,
                                   const rhi::Viewport& viewport,
                                   uint32_t frame_id,
                                   RenderWorld& out) {
    extract(scene, nullptr, viewport, frame_id, out);
}

void RenderWorldExtractor::extract(sg::Scene& scene,
                                   sg::Camera* camera_override,
                                   const rhi::Viewport& viewport,
                                   uint32_t frame_id,
                                   RenderWorld& out) {
    const uint64_t serial = out.serial + 1;
    out = RenderWorld{};
    out.serial = serial;
    out.frame_id = frame_id;
    out.viewport = viewport;

    // Camera snapshot. The view camera takes precedence; the scene's active
    // camera is used as a fallback when no explicit camera is supplied.
    std::shared_ptr<sg::Camera> owned_camera;
    sg::Camera* camera_ptr = camera_override;
    if (!camera_ptr) {
        owned_camera = scene.get_active_camera();
        camera_ptr = owned_camera.get();
    }
    if (camera_ptr) {
        out.camera.camera_id = camera_ptr->object_id();
        out.camera.view_mat = camera_ptr->get_view();
        out.camera.position = camera_ptr->get_pos();
        if (auto* perspective = dynamic_cast<sg::PerspectiveCamera*>(camera_ptr)) {
            const float aspect = (viewport.width > 0 && viewport.height > 0)
                ? static_cast<float>(viewport.width) / static_cast<float>(viewport.height)
                : perspective->get_aspect_ratio();
            glm::mat4 proj = glm::perspective(perspective->get_fov(), aspect,
                                              perspective->get_near(), perspective->get_far());
            proj[1][1] *= -1.0f;
            out.camera.proj_mat = proj;
        } else {
            out.camera.proj_mat = camera_ptr->get_projection();
        }
        out.camera.valid = true;
    }

    std::unordered_map<uint64_t, size_t> texture_lookup;
    auto add_texture_snapshot = [&](const std::shared_ptr<sg::Texture>& texture) -> TextureSnapshot {
        if (!texture) {
            return {};
        }
        TextureSnapshot snapshot;
        snapshot.id = texture->object_id();
        snapshot.asset_id = texture->asset_id();
        snapshot.content_version = texture->content_version();
        snapshot.active_idx = texture->active_index();
        snapshot.texture = texture;
        out.active_texture_ids.insert(snapshot.id);
        auto it = texture_lookup.find(snapshot.id);
        if (it == texture_lookup.end()) {
            texture_lookup[snapshot.id] = out.textures.size();
            out.textures.push_back(snapshot);
        } else {
            out.textures[it->second] = snapshot;
        }
        return snapshot;
    };

    // Lights snapshot.
    out.lights.info = scene.get_light_info();
    auto light_manager = scene.get_light_manager();
    if (light_manager) {
        const auto& directional_nodes = light_manager->get_directional_light_nodes();
        const size_t directional_count = std::min<size_t>(
            directional_nodes.size(), MAX_DIRECTIOANL_LIGHT_NUM);
        out.lights.directional.reserve(directional_count);
        for (size_t i = 0; i < directional_count; ++i) {
            DirectionalLightSnapshot snapshot;
            auto node = directional_nodes[i];
            if (node) {
                auto light = node->get_component<sg::DirectionalLight>();
                auto transform = node->get_component<sg::Transform>();
                if (light && transform) {
                    snapshot.info = light->get_light_info();
                    const glm::vec4 direction =
                        transform->get_world_matrix() * glm::vec4(snapshot.info.direction, 0.0f);
                    snapshot.info.direction = glm::vec3(direction.x, direction.y, direction.z);
                }
            }
            out.lights.directional.push_back(snapshot);
        }

        const auto& point_nodes = light_manager->get_point_light_nodes();
        const size_t point_count = std::min<size_t>(point_nodes.size(), MAX_POINT_LIGHT_NUM);
        out.lights.point.reserve(point_count);
        for (size_t i = 0; i < point_count; ++i) {
            PointLightSnapshot snapshot;
            auto node = point_nodes[i];
            if (node) {
                auto light = node->get_component<sg::PointLight>();
                if (light) {
                    snapshot.info = light->get_light_info();
                }
                auto transform = node->get_component<sg::Transform>();
                if (transform) {
                    const glm::mat4 world_mat = transform->get_world_matrix();
                    snapshot.world_position = world_mat[3];
                }
            }
            out.lights.point.push_back(snapshot);
        }

        const auto& spot_nodes = light_manager->get_spot_light_nodes();
        const size_t spot_count = std::min<size_t>(spot_nodes.size(), MAX_SPOT_LIGHT_NUM);
        out.lights.spot.reserve(spot_count);
        for (size_t i = 0; i < spot_count; ++i) {
            SpotLightSnapshot snapshot;
            auto node = spot_nodes[i];
            if (node) {
                auto light = node->get_component<sg::SpotLight>();
                if (light) {
                    snapshot.info = light->get_light_info();
                }
                auto transform = node->get_component<sg::Transform>();
                if (transform) {
                    const glm::mat4 world_mat = transform->get_world_matrix();
                    snapshot.world_position = world_mat[3];
                }
            }
            out.lights.spot.push_back(snapshot);
        }

        const auto& env_nodes = light_manager->get_environment_light_nodes();
        if (!env_nodes.empty() && env_nodes[0]) {
            auto env = env_nodes[0]->get_component<sg::EnvironmentLight>();
            if (env) {
                out.lights.environment.valid = true;
                out.lights.environment.dfg_texture = env->get_dfg_tex();
                out.lights.environment.prefiltered_texture = env->get_prefiltered_tex();
                out.lights.environment.sh_params = env->get_sh_params();
                if (out.lights.environment.dfg_texture) {
                    out.lights.environment.dfg_texture_id =
                        add_texture_snapshot(out.lights.environment.dfg_texture).id;
                }
                if (out.lights.environment.prefiltered_texture) {
                    out.lights.environment.prefiltered_texture_id =
                        add_texture_snapshot(out.lights.environment.prefiltered_texture).id;
                }
            }
        }
    }

    std::unordered_map<uint64_t, size_t> mesh_lookup;
    std::unordered_map<uint64_t, size_t> material_lookup;
    std::unordered_map<uint64_t, size_t> skin_lookup;

    for (const auto& node : scene.get_nodes()) {
        if (!node) {
            continue;
        }
        const uint64_t node_id = static_cast<uint64_t>(node->id());
        out.active_node_ids.insert(node_id);

        auto material = node->get_component<sg::Material>();
        uint64_t material_id = 0;
        uint32_t material_version = 0;
        const MaterialSnapshot* material_snapshot = nullptr;
        if (material) {
            material_id = material->object_id();
            material_version = material->content_version();
            out.active_material_ids.insert(material_id);
            auto material_it = material_lookup.find(material_id);
            if (material_it == material_lookup.end()) {
                const sg::Material& material_const = *material;
                MaterialSnapshot snapshot;
                snapshot.id = material_id;
                snapshot.version = material_version;
                snapshot.material = material;
                snapshot.ability = material_const.get_ability();
                snapshot.shader_desc = material_const.get_shader_desc();
                snapshot.pbr_params = material_const.get_pbr_params();
                snapshot.fragment_data = material_const.get_fragment_uniform_data();
                snapshot.has_custom_buffer = snapshot.shader_desc.is_custom &&
                    snapshot.shader_desc.param_block_size > 0;
                if (snapshot.has_custom_buffer) {
                    snapshot.custom_param_data = material_const.get_custom_param_data();
                }
                for (const auto& pair : material_const.get_textures()) {
                    if (!pair.second) {
                        continue;
                    }
                    const TextureSnapshot tex_snapshot = add_texture_snapshot(pair.second);
                    if (pair.first == sg::TEXTURE_TYPE_DIFFUSE) {
                        snapshot.diffuse_texture = tex_snapshot;
                    }
                }
                for (const auto& slot : material_const.get_custom_textures()) {
                    if (!slot.texture) {
                        continue;
                    }
                    MaterialTextureSnapshot texture_snapshot;
                    texture_snapshot.binding = slot.binding;
                    texture_snapshot.texture = add_texture_snapshot(slot.texture);
                    snapshot.custom_textures.push_back(texture_snapshot);
                }
                material_lookup[material_id] = out.materials.size();
                out.materials.push_back(std::move(snapshot));
                material_it = material_lookup.find(material_id);
            }
            material_snapshot = &out.materials[material_it->second];
        }

        auto skin = node->get_component<sg::Skin>();
        uint64_t skin_id = 0;
        uint32_t skin_version = 0;
        if (skin) {
            skin_id = skin->object_id();
            skin_version = skin->content_version();
            out.active_skin_ids.insert(skin_id);
            if (skin_lookup.find(skin_id) == skin_lookup.end()) {
                SkinSnapshot snapshot;
                snapshot.id = skin_id;
                snapshot.version = skin_version;
                snapshot.skin = skin;
                std::vector<glm::mat4> mats(MAX_JOINT_NUM);
                const auto& joint_nodes = skin->joint_nodes();
                const auto& inverse_bind_mats = skin->inverse_bind_mats();
                const size_t joint_count = std::min<size_t>(
                    joint_nodes.size(),
                    std::min(inverse_bind_mats.size(), static_cast<size_t>(MAX_JOINT_NUM)));
                for (size_t i = 0; i < joint_count; ++i) {
                    if (!joint_nodes[i]) {
                        continue;
                    }
                    auto transform = joint_nodes[i]->get_component<sg::Transform>();
                    if (!transform) {
                        continue;
                    }
                    mats[i] = transform->get_world_matrix() * inverse_bind_mats[i];
                }
                snapshot.palette = std::move(mats);
                snapshot.joint_count = static_cast<uint32_t>(joint_count);
                skin_lookup[skin_id] = out.skins.size();
                out.skins.push_back(std::move(snapshot));
            }
        }

        auto mesh = node->get_mesh();
        if (!mesh) {
            continue;
        }
        const uint64_t mesh_id = mesh->object_id();
        const uint32_t mesh_version = mesh->content_version();
        out.active_mesh_ids.insert(mesh_id);
        if (mesh_lookup.find(mesh_id) == mesh_lookup.end()) {
            MeshSnapshot snapshot;
            snapshot.id = mesh_id;
            snapshot.version = mesh_version;
            snapshot.mesh = mesh;
            snapshot.is_dynamic = dynamic_cast<sg::DynamicMesh*>(mesh.get()) != nullptr;
            mesh_lookup[mesh_id] = out.meshes.size();
            out.meshes.push_back(std::move(snapshot));
        }

        auto transform = node->get_component<sg::Transform>();
        DrawItem item;
        item.node_id = node_id;
        item.node_version = static_cast<uint32_t>(node->version());
        item.mesh_id = mesh_id;
        item.mesh_version = mesh_version;
        item.material_id = material_id;
        item.material_version = material_version;
        if (material_snapshot) {
            item.diffuse_texture_id = material_snapshot->diffuse_texture.id;
            item.diffuse_texture_version = material_snapshot->diffuse_texture.content_version;
        }
        item.skin_id = skin_id;
        item.skin_version = skin_version;
        item.transform_version = transform ? transform->content_version() : 0;
        item.world_mat = transform ? transform->get_world_matrix() : glm::mat4(1.0f);
        item.pre_world_mat = node->get_pre_world_mat();
        item.visibility = node->get_visibility();
        item.rendering_side = node->get_rendering_side();
        item.visible = node->is_visible();
        item.transparent = material ? material->get_transparent_enabled() : false;
        item.jitter = material ? material->is_jitter() : false;
        item.version = compute_item_version(item);

        out.draw_items.push_back(item);
        if (item.transparent) {
            out.transparent_items.push_back(item);
            if (item.rendering_side == sg::RENDERING_DOUBLE_SIDE) {
                out.double_sided_transparent_items.push_back(item);
            }
        } else {
            out.opaque_items.push_back(item);
        }
    }

    out.rebuild_lookup();
}

}  // namespace core
}  // namespace zr
