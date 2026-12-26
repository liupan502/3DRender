#include <core/render_world.h>
#include <core/shadow_map.h>

#include <scenegraph/scene.h>
#include <scenegraph/node.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <scenegraph/components/skin.h>
#include <scenegraph/components/transform.h>
#include <scenegraph/components/camera.h>
#include <scenegraph/light_manager.h>

#include <algorithm>
#include <array>
#include <cmath>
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
    hash = mix_hash(hash, item.winding_flipped ? 1u : 0u);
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
            out.camera.near_plane = perspective->get_near();
            out.camera.far_plane = perspective->get_far();
            out.camera.perspective = true;
        } else {
            out.camera.proj_mat = camera_ptr->get_projection();
            out.camera.near_plane = 0.1f;
            out.camera.far_plane = 1000.0f;
            out.camera.perspective = false;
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
                if (light) {
                    snapshot.shadow = light->get_shadow_settings();
                    snapshot.cast_shadow = snapshot.shadow.enabled;
                }
            }
            out.lights.directional.push_back(snapshot);
        }

        // Spot/point lights are extracted without the renderer light buffer
        // cap so shadow slot selection can deterministically observe overflow
        // lights; GPU light uploads still use the fixed kMax*Lights limits.
        const auto& point_nodes = light_manager->get_point_light_nodes();
        out.lights.point.reserve(point_nodes.size());
        for (size_t i = 0; i < point_nodes.size(); ++i) {
            PointLightSnapshot snapshot;
            auto node = point_nodes[i];
            if (node) {
                auto light = node->get_component<sg::PointLight>();
                if (light) {
                    snapshot.info = light->get_light_info();
                    snapshot.shadow = light->get_shadow_settings();
                    snapshot.cast_shadow = snapshot.shadow.enabled;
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
        out.lights.spot.reserve(spot_nodes.size());
        for (size_t i = 0; i < spot_nodes.size(); ++i) {
            SpotLightSnapshot snapshot;
            auto node = spot_nodes[i];
            if (node) {
                auto light = node->get_component<sg::SpotLight>();
                if (light) {
                    snapshot.info = light->get_light_info();
                    snapshot.shadow = light->get_shadow_settings();
                    snapshot.cast_shadow = snapshot.shadow.enabled;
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
            if (env && env->is_valid()) {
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
                snapshot.cast_shadow = material_const.get_cast_shadow_enabled();
                snapshot.receive_shadow = material_const.get_receive_shadow_enabled();
                snapshot.alpha_mask = material_const.get_alpha_mask_enabled();
                snapshot.alpha_cutoff = material_const.get_alpha_cutoff();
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
                    } else if (pair.first == sg::TEXTURE_TYPE_EMISSIVE) {
                        snapshot.emissive_texture = tex_snapshot;
                    } else if (pair.first == sg::TEXTURE_TYPE_OCCLUSION) {
                        snapshot.occlusion_texture = tex_snapshot;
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
            snapshot.local_bounds = mesh->get_local_bounds();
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
        item.winding_flipped =
            glm::determinant(glm::mat3(item.world_mat)) < 0.0f;
        item.pre_world_mat = node->get_pre_world_mat();
        item.visibility = node->get_visibility();
        item.rendering_side = node->get_rendering_side();
        item.visible = node->is_visible();
        item.transparent = material ? material->get_transparent_enabled() : false;
        item.jitter = material ? material->is_jitter() : false;
        item.version = compute_item_version(item);

        out.draw_items.push_back(item);
        if (item.transparent) {
            if (item.rendering_side == sg::RENDERING_DOUBLE_SIDE) {
                out.double_sided_transparent_items.push_back(item);
            } else {
                out.transparent_items.push_back(item);
            }
        } else {
            out.opaque_items.push_back(item);
        }
    }

    out.rebuild_lookup();

    // Sort transparent queues back-to-front by camera distance. Use the mesh
    // local bounds center transformed to world space, falling back to the
    // node world origin when bounds are unavailable.
    auto sort_back_to_front = [&](std::vector<DrawItem>& items) {
        const glm::vec3 camera_position = out.camera.position;
        auto distance_sq = [&](const DrawItem& item) {
            const MeshSnapshot* mesh_snapshot = out.find_mesh(item.mesh_id);
            glm::vec3 world_center;
            if (mesh_snapshot && mesh_snapshot->local_bounds.valid) {
                const glm::vec4 transformed = item.world_mat *
                    glm::vec4(mesh_snapshot->local_bounds.center(), 1.0f);
                world_center = transformed.w != 0.0f && transformed.w != 1.0f
                    ? glm::vec3(transformed / transformed.w)
                    : glm::vec3(transformed);
            } else {
                world_center = glm::vec3(item.world_mat[3]);
            }
            const glm::vec3 offset = world_center - camera_position;
            return glm::dot(offset, offset);
        };
        std::stable_sort(items.begin(), items.end(),
            [&](const DrawItem& lhs, const DrawItem& rhs) {
                return distance_sq(lhs) > distance_sq(rhs);
            });
    };
    sort_back_to_front(out.transparent_items);
    sort_back_to_front(out.double_sided_transparent_items);

    // Directional shadow snapshot: fit an ortho light frustum (one per cascade)
    // to the world bounds / camera frustum slices of all visible renderable
    // geometry and select casters.
    out.shadow = DirectionalShadowSnapshot{};
    out.shadow.map_size = _shadow_map_size;
    out.shadow.max_cascades = _shadow_max_cascades;
    out.shadow.debug_mode = _shadow_debug_mode;
    out.shadow.camera_view = out.camera.view_mat;
    out.shadow.blend_fraction = 0.1f;
    sg::BoundingBox scene_bounds;
    for (const auto& item : out.draw_items) {
        if (!item.visible) {
            continue;
        }
        const MeshSnapshot* mesh_snapshot = out.find_mesh(item.mesh_id);
        if (!mesh_snapshot || !mesh_snapshot->local_bounds.valid) {
            continue;
        }
        // Skinned meshes deform outside their rest-pose local bounds. Union
        // the local bounds transformed by every joint palette matrix (with
        // the node world transform applied afterwards as the main/shadow
        // shaders do) so the shadow fit depth range stays conservative.
        bool included_skinned = false;
        if (item.skin_id != 0) {
            const SkinSnapshot* skin_snapshot = out.find_skin(item.skin_id);
            if (skin_snapshot) {
                const size_t joint_count = std::min<size_t>(
                    skin_snapshot->joint_count, skin_snapshot->palette.size());
                for (size_t joint = 0; joint < joint_count; ++joint) {
                    scene_bounds.include(transform_bounding_box(
                        mesh_snapshot->local_bounds,
                        item.world_mat * skin_snapshot->palette[joint]));
                    included_skinned = true;
                }
            }
        }
        if (!included_skinned) {
            scene_bounds.include(transform_bounding_box(
                mesh_snapshot->local_bounds, item.world_mat));
        }
    }

    // Shadow casters are shared by every shadow-casting light type. Populate
    // lazily so default scenes without any shadow-enabled light keep the
    // caster list empty (matching the G1/G2 contract).
    bool casters_collected = false;
    auto ensure_shadow_casters = [&]() -> const std::vector<DrawItem>& {
        if (casters_collected) {
            return out.shadow_casters;
        }
        casters_collected = true;
        for (const auto& item : out.draw_items) {
            if (!item.visible) {
                continue;
            }
            const MaterialSnapshot* material = out.find_material(item.material_id);
            if (!material || !is_shadow_caster(*material, item.transparent)) {
                continue;
            }
            out.shadow_casters.push_back(item);
        }
        return out.shadow_casters;
    };

    if (scene_bounds.valid) {
        for (size_t i = 0; i < out.lights.directional.size(); ++i) {
            const DirectionalLightSnapshot& directional = out.lights.directional[i];
            if (!directional.cast_shadow) {
                continue;
            }
            const sg::ShadowSettings& settings = directional.shadow;
            const uint32_t requested_cascades = clamp_shadow_cascade_count(
                settings.cascade_count, _shadow_max_cascades);
            float max_distance = settings.max_distance;
            if (!(max_distance > 0.0f) || !std::isfinite(max_distance)) {
                max_distance = out.camera.far_plane > 0.0f
                    ? out.camera.far_plane : 100.0f;
            }

            CascadeSplits splits;
            bool use_cascades = out.camera.valid && requested_cascades > 1;
            if (use_cascades) {
                splits = compute_cascade_splits(out.camera.near_plane,
                                                out.camera.far_plane,
                                                max_distance,
                                                requested_cascades, 0.5f);
                if (splits.count <= 1) {
                    use_cascades = false;
                }
            }

            DirectionalShadowFit first_fit;
            if (!use_cascades) {
                // Single-cascade fallback reuses the G1 world-bounds fit.
                first_fit = compute_directional_shadow_fit(
                    directional.info.direction, scene_bounds, _shadow_map_size);
                if (!first_fit.valid) {
                    break;
                }
                float effective_far = out.camera.valid
                    ? out.camera.far_plane : max_distance;
                if (max_distance > 0.0f) {
                    effective_far = std::min(effective_far, max_distance);
                }
                if (!(effective_far > 0.0f) || !std::isfinite(effective_far)) {
                    effective_far = max_distance;
                }
                if (!use_cascades && out.camera.valid && splits.count == 1) {
                    effective_far = splits.far_depths[0];
                }
                out.shadow.cascade_count = 1;
                out.shadow.cascade_light_view_proj[0] = first_fit.light_view_proj;
                out.shadow.split_depths[0] = effective_far;
                out.shadow.cascade_texel_size[0] = first_fit.world_texel_size;
            } else {
                bool any_valid = false;
                DirectionalShadowFit last_fit;
                for (uint32_t cascade = 0; cascade < splits.count; ++cascade) {
                    const float slice_near = cascade == 0
                        ? std::max(out.camera.near_plane, 1e-4f)
                        : splits.far_depths[cascade - 1];
                    const float slice_far = splits.far_depths[cascade];
                    DirectionalShadowFit cascade_fit;
                    std::array<glm::vec3, 8> corners{};
                    if (compute_camera_frustum_slice_corners(
                            out.camera.view_mat, out.camera.proj_mat,
                            slice_near, slice_far, corners)) {
                        cascade_fit = compute_directional_shadow_cascade_fit(
                            directional.info.direction, corners, scene_bounds,
                            _shadow_map_size);
                    }
                    if (!cascade_fit.valid) {
                        cascade_fit = compute_directional_shadow_fit(
                            directional.info.direction, scene_bounds,
                            _shadow_map_size);
                    }
                    if (!cascade_fit.valid) {
                        any_valid = false;
                        break;
                    }
                    any_valid = true;
                    out.shadow.cascade_light_view_proj[cascade] =
                        cascade_fit.light_view_proj;
                    out.shadow.split_depths[cascade] = splits.far_depths[cascade];
                    out.shadow.cascade_texel_size[cascade] =
                        cascade_fit.world_texel_size;
                    last_fit = cascade_fit;
                }
                if (!any_valid) {
                    break;
                }
                out.shadow.cascade_count = splits.count;
                first_fit = last_fit;
                first_fit.light_view_proj = out.shadow.cascade_light_view_proj[0];
                first_fit.world_texel_size = out.shadow.cascade_texel_size[0];
            }

            out.shadow.enabled = true;
            out.shadow.light_index = static_cast<uint32_t>(i);
            out.shadow.map_size = _shadow_map_size;
            out.shadow.light_view_proj = out.shadow.cascade_light_view_proj[0];
            out.shadow.light_direction = first_fit.light_direction;
            out.shadow.depth_bias = settings.bias;
            out.shadow.normal_bias = settings.normal_bias;
            out.shadow.softness = settings.softness;
            out.shadow.light_size = settings.light_size;
            out.shadow.near_plane = first_fit.near_plane;
            out.shadow.far_plane = first_fit.far_plane;
            out.shadow.quality = resolve_shadow_quality(
                _shadow_quality, settings.quality, settings.use_quality_override);
            out.shadow.max_distance = max_distance;
            out.shadow.world_texel_size = out.shadow.cascade_texel_size[0];
            out.shadow.world_bounds = scene_bounds;

            ensure_shadow_casters();
            out.shadow.caster_count = static_cast<uint32_t>(out.shadow_casters.size());
            if (out.shadow_casters.empty()) {
                out.shadow.enabled = false;
            }
            if (out.shadow.enabled) {
                const uint32_t cascade_count = std::min(
                    out.shadow.cascade_count, kMaxShadowCascades);
                for (uint32_t cascade = 0; cascade < cascade_count; ++cascade) {
                    ShadowFrustum frustum;
                    const bool have_frustum = extract_shadow_frustum_planes(
                        out.shadow.cascade_light_view_proj[cascade], frustum);
                    auto& indices =
                        out.cascade_shadow_caster_indices[cascade];
                    indices.reserve(out.shadow_casters.size());
                    for (uint32_t index = 0;
                         index < out.shadow_casters.size(); ++index) {
                        const DrawItem& caster = out.shadow_casters[index];
                        const MeshSnapshot* caster_mesh =
                            out.find_mesh(caster.mesh_id);
                        bool include = true;
                        // Skinned casters and casters with missing/invalid
                        // bounds are conservatively included in every cascade;
                        // only well-bounded rigid casters are frustum culled.
                        if (have_frustum && caster.skin_id == 0 &&
                            caster_mesh &&
                            caster_mesh->local_bounds.valid) {
                            const sg::BoundingBox bounds =
                                transform_bounding_box(
                                    caster_mesh->local_bounds,
                                    caster.world_mat);
                            include = shadow_frustum_intersects_aabb(
                                frustum, bounds);
                        }
                        if (include) {
                            indices.push_back(index);
                        }
                    }
                    out.shadow.cascade_caster_count[cascade] =
                        static_cast<uint32_t>(indices.size());
                }
            }
            break;
        }
    }

    auto shadow_range_from_inverse = [](float range_inverse, float fallback) {
        if (std::isfinite(range_inverse) && range_inverse > 1e-6f) {
            return 1.0f / range_inverse;
        }
        return (std::isfinite(fallback) && fallback > 0.0f) ? fallback : 100.0f;
    };
    auto shadow_fallback_range = [](const sg::ShadowSettings& settings) {
        return (std::isfinite(settings.max_distance) &&
                settings.max_distance > 0.0f) ? settings.max_distance : 100.0f;
    };

    // Spot shadow snapshots. Enabled lights are compacted into deterministic
    // slots in light order; disabled and over-budget lights stay unshadowed.
    // Only the first kMaxShadowedSpotLights light indices can be addressed by
    // the lighting shader, so higher-index lights never consume a slot.
    const size_t spot_limit = std::min<size_t>(
        out.lights.spot.size(), kMaxShadowedSpotLights);
    std::vector<bool> spot_enabled(spot_limit, false);
    for (size_t i = 0; i < spot_limit; ++i) {
        spot_enabled[i] = out.lights.spot[i].cast_shadow;
    }
    const std::vector<uint32_t> spot_slots =
        assign_shadow_slots(spot_enabled, kMaxShadowedSpotLights);
    for (size_t i = 0; i < spot_limit; ++i) {
        const uint32_t slot = spot_slots[i];
        if (slot == kInvalidShadowSlot || slot >= kMaxShadowedSpotLights) {
            continue;
        }
        const SpotLightSnapshot& light = out.lights.spot[i];
        const sg::ShadowSettings& settings = light.shadow;
        const float range = shadow_range_from_inverse(
            light.info.range_inverse, shadow_fallback_range(settings));
        const SpotShadowFit fit = compute_spot_shadow_fit(
            glm::vec3(light.world_position), light.info.direction,
            light.info.outer_angle_cos, light.info.inner_angle_cos,
            range, _spot_shadow_map_size);
        if (!fit.valid) {
            continue;
        }
        SpotShadowSnapshot& snapshot = out.spot_shadows[slot];
        snapshot.enabled = true;
        snapshot.light_index = static_cast<uint32_t>(i);
        snapshot.slot_index = slot;
        snapshot.map_size = _spot_shadow_map_size;
        snapshot.light_view_proj = fit.light_view_proj;
        snapshot.light_position = fit.light_position;
        snapshot.light_direction = fit.light_direction;
        snapshot.range = fit.range;
        snapshot.near_plane = fit.near_plane;
        snapshot.far_plane = fit.far_plane;
        snapshot.inner_angle_cos = light.info.inner_angle_cos;
        snapshot.outer_angle_cos = light.info.outer_angle_cos;
        snapshot.depth_bias = settings.bias;
        snapshot.normal_bias = settings.normal_bias;
        snapshot.softness = settings.softness;
        snapshot.light_size = settings.light_size;
        snapshot.quality = resolve_shadow_quality(
            _shadow_quality, settings.quality, settings.use_quality_override);
        out.spot_shadow_count = std::max(out.spot_shadow_count, slot + 1);
    }

    // Point shadow snapshots (six cube faces per selected point light).
    if (_point_shadows_enabled) {
        const size_t point_limit = std::min<size_t>(
            out.lights.point.size(), kMaxShadowedPointLights);
        std::vector<bool> point_enabled(point_limit, false);
        for (size_t i = 0; i < point_limit; ++i) {
            point_enabled[i] = out.lights.point[i].cast_shadow;
        }
        const std::vector<uint32_t> point_slots =
            assign_shadow_slots(point_enabled, kMaxShadowedPointLights);
        for (size_t i = 0; i < point_limit; ++i) {
            const uint32_t slot = point_slots[i];
            if (slot == kInvalidShadowSlot || slot >= kMaxShadowedPointLights) {
                continue;
            }
            const PointLightSnapshot& light = out.lights.point[i];
            const sg::ShadowSettings& settings = light.shadow;
            const float range = shadow_range_from_inverse(
                light.info.range_inverse, shadow_fallback_range(settings));
            const PointShadowFit fit = compute_point_shadow_fit(
                glm::vec3(light.world_position), range,
                _point_shadow_map_size);
            if (!fit.valid) {
                continue;
            }
            PointShadowSnapshot& snapshot = out.point_shadows[slot];
            snapshot.enabled = true;
            snapshot.light_index = static_cast<uint32_t>(i);
            snapshot.slot_index = slot;
            snapshot.base_array_layer = slot * kPointShadowFaceCount;
            snapshot.cube_layer = slot;
            snapshot.map_size = _point_shadow_map_size;
            snapshot.light_position = fit.light_position;
            snapshot.range = fit.range;
            snapshot.near_plane = fit.near_plane;
            snapshot.far_plane = fit.far_plane;
            snapshot.face_light_view = fit.face_light_view;
            snapshot.face_light_projection = fit.face_light_projection;
            snapshot.face_light_view_proj = fit.face_light_view_proj;
            snapshot.depth_bias = settings.bias;
            snapshot.normal_bias = settings.normal_bias;
            snapshot.softness = settings.softness;
            snapshot.light_size = settings.light_size;
            snapshot.quality = resolve_shadow_quality(
                _shadow_quality, settings.quality, settings.use_quality_override);
            out.point_shadow_count = std::max(out.point_shadow_count, slot + 1);
        }
    }

    if (out.spot_shadow_count > 0 || out.point_shadow_count > 0) {
        ensure_shadow_casters();
    }
}

}  // namespace core
}  // namespace zr
