#include "scene_viewer.h"

#include "scene_environment.h"

#define GLM_FORCE_RADIANS
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <GLFW/glfw3.h>

#include <renderer.h>
#include <engine/view.h>
#include <scenegraph/scene.h>
#include <scenegraph/node.h>
#include <scenegraph/components/camera.h>
#include <scenegraph/components/light.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <scenegraph/components/texture.h>
#include <scenegraph/components/transform.h>
#include <scenegraph/components/animation/animation_manager.h>
#include <scenegraph/geometry/gltf_node.h>
#include <utils/file_helper.h>

#include <json/json.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <sstream>
#include <utility>

namespace demo {
namespace {

using zr::engine::View;
using zr::sg::Animation;
using zr::sg::Camera;
using zr::sg::DirectionalLight;
using zr::sg::EnvironmentLight;
using zr::sg::GltfNode;
using zr::sg::Light;
using zr::sg::Material;
using zr::sg::Mesh;
using zr::sg::Node;
using zr::sg::PerspectiveCamera;
using zr::sg::PointLight;
using zr::sg::Scene;
using zr::sg::ShadowSettings;
using zr::sg::SingleLayerTexture;
using zr::sg::SpotLight;
using zr::sg::Texture;
using zr::sg::TEXTURE_TYPE_DIFFUSE;

uint64_t g_animation_time_ms = 0;

uint64_t animation_time_provider() {
    return g_animation_time_ms;
}

struct Bounds {
    glm::vec3 min{std::numeric_limits<float>::max()};
    glm::vec3 max{std::numeric_limits<float>::lowest()};
    bool valid{false};

    void include(const glm::vec3& point) {
        min = glm::min(min, point);
        max = glm::max(max, point);
        valid = true;
    }
};

glm::mat4 gltf_local_matrix(const Json::Value& node) {
    if (node.isMember("matrix") && node["matrix"].isArray()) {
        glm::mat4 matrix(1.0f);
        const Json::Value& values = node["matrix"];
        for (Json::ArrayIndex col = 0; col < 4 && col < values.size(); ++col) {
            for (Json::ArrayIndex row = 0; row < 4; ++row) {
                matrix[col][row] = values[col * 4 + row].asFloat();
            }
        }
        return matrix;
    }

    glm::vec3 translation(0.0f);
    glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 scale(1.0f, 1.0f, 1.0f);

    if (node.isMember("translation") && node["translation"].isArray()) {
        const Json::Value& value = node["translation"];
        if (value.size() >= 3) {
            translation = glm::vec3(value[0].asFloat(), value[1].asFloat(),
                                    value[2].asFloat());
        }
    }
    if (node.isMember("rotation") && node["rotation"].isArray()) {
        const Json::Value& value = node["rotation"];
        if (value.size() >= 4) {
            rotation = glm::quat(value[3].asFloat(), value[0].asFloat(),
                                 value[1].asFloat(), value[2].asFloat());
        }
    }
    if (node.isMember("scale") && node["scale"].isArray()) {
        const Json::Value& value = node["scale"];
        if (value.size() >= 3) {
            scale = glm::vec3(value[0].asFloat(), value[1].asFloat(),
                              value[2].asFloat());
        }
    }

    return glm::translate(glm::mat4(1.0f), translation) *
           glm::mat4_cast(rotation) *
           glm::scale(glm::mat4(1.0f), scale);
}

bool compute_gltf_bounds(const std::string& path, Bounds& bounds) {
    std::string content;
    if (!zr::utils::FileHelper::try_load_content(path, content) || content.empty()) {
        return false;
    }

    std::string json_content;
    const bool is_glb = path.size() >= 4 &&
        path.compare(path.size() - 4, 4, ".glb") == 0;
    if (is_glb) {
        if (content.size() < 20 || content.compare(0, 4, "glTF") != 0) {
            return false;
        }
        size_t offset = 12;
        bool found_json = false;
        while (offset + 8 <= content.size()) {
            uint32_t chunk_length = 0;
            uint32_t chunk_type = 0;
            std::memcpy(&chunk_length, content.data() + offset, 4);
            std::memcpy(&chunk_type, content.data() + offset + 4, 4);
            offset += 8;
            if (offset + chunk_length > content.size()) {
                break;
            }
            if (chunk_type == 0x4E4F534Au) {
                json_content.assign(content.data() + offset, chunk_length);
                found_json = true;
                break;
            }
            offset += chunk_length;
        }
        if (!found_json) {
            return false;
        }
    } else {
        json_content = content;
    }

    Json::Value root;
    std::string errors;
    Json::CharReaderBuilder builder;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    if (!reader->parse(json_content.data(),
                       json_content.data() + json_content.size(),
                       &root, &errors)) {
        std::cerr << "failed to parse glTF JSON " << path << ": " << errors << "\n";
        return false;
    }

    const Json::Value& nodes = root["nodes"];
    const Json::Value& meshes = root["meshes"];
    const Json::Value& accessors = root["accessors"];
    if (!nodes.isArray() || !meshes.isArray() || !accessors.isArray()) {
        return false;
    }

    std::vector<int> parents(nodes.size(), -1);
    for (Json::ArrayIndex i = 0; i < nodes.size(); ++i) {
        const Json::Value& children = nodes[i]["children"];
        if (!children.isArray()) {
            continue;
        }
        for (const Json::Value& child : children) {
            const int child_index = child.asInt();
            if (child_index >= 0 &&
                static_cast<size_t>(child_index) < parents.size()) {
                parents[static_cast<size_t>(child_index)] = static_cast<int>(i);
            }
        }
    }

    std::vector<glm::mat4> world_matrices(nodes.size(), glm::mat4(1.0f));
    std::vector<char> resolved(nodes.size(), 0);
    std::function<glm::mat4(int)> world_matrix = [&](int index) -> glm::mat4 {
        const size_t slot = static_cast<size_t>(index);
        if (resolved[slot]) {
            return world_matrices[slot];
        }
        const glm::mat4 local =
            gltf_local_matrix(nodes[static_cast<Json::ArrayIndex>(index)]);
        const int parent = parents[slot];
        const glm::mat4 world = parent >= 0 ? world_matrix(parent) * local : local;
        world_matrices[slot] = world;
        resolved[slot] = 1;
        return world;
    };

    for (Json::ArrayIndex node_index = 0; node_index < nodes.size(); ++node_index) {
        const Json::Value& node = nodes[node_index];
        if (!node.isMember("mesh")) {
            continue;
        }
        const int mesh_index = node["mesh"].asInt();
        if (mesh_index < 0 ||
            static_cast<Json::ArrayIndex>(mesh_index) >= meshes.size()) {
            continue;
        }
        const glm::mat4 world = node.isMember("skin")
            ? glm::mat4(1.0f)
            : world_matrix(static_cast<int>(node_index));
        const Json::Value& primitives =
            meshes[static_cast<Json::ArrayIndex>(mesh_index)]["primitives"];
        if (!primitives.isArray()) {
            continue;
        }
        for (const Json::Value& primitive : primitives) {
            const Json::Value& attributes = primitive["attributes"];
            if (!attributes.isMember("POSITION")) {
                continue;
            }
            const int accessor_index = attributes["POSITION"].asInt();
            if (accessor_index < 0 ||
                static_cast<Json::ArrayIndex>(accessor_index) >= accessors.size()) {
                continue;
            }
            const Json::Value& accessor =
                accessors[static_cast<Json::ArrayIndex>(accessor_index)];
            if (!accessor.isMember("min") || !accessor.isMember("max")) {
                continue;
            }
            const Json::Value& min = accessor["min"];
            const Json::Value& max = accessor["max"];
            if (min.size() < 3 || max.size() < 3) {
                continue;
            }
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 local_point(
                    (corner & 1) ? max[0].asFloat() : min[0].asFloat(),
                    (corner & 2) ? max[1].asFloat() : min[1].asFloat(),
                    (corner & 4) ? max[2].asFloat() : min[2].asFloat());
                const glm::vec4 world_point = world * glm::vec4(local_point, 1.0f);
                bounds.include(glm::vec3(world_point));
            }
        }
    }
    return bounds.valid;
}

void for_each_node(const std::shared_ptr<Node>& node,
                   const std::function<void(const std::shared_ptr<Node>&)>& fn) {
    if (!node) {
        return;
    }
    fn(node);
    for (const auto& child : node->children()) {
        for_each_node(child, fn);
    }
}

struct SceneGeometryStats {
    uint64_t vertices{0};
    uint64_t triangles{0};
};

void accumulate_mesh_stats(const std::shared_ptr<Mesh>& mesh,
                           SceneGeometryStats& stats) {
    if (!mesh) {
        return;
    }
    if (const auto static_mesh =
            std::dynamic_pointer_cast<zr::sg::StaticMesh>(mesh)) {
        stats.triangles += static_cast<uint64_t>(static_mesh->get_indice_count()) / 3u;
        const auto& buffers = static_mesh->get_vtx_mesh_buffers();
        const auto& attrs = static_mesh->get_vtx_attrs();
        for (size_t i = 0; i < buffers.size() && i < attrs.size(); ++i) {
            const auto& buffer = buffers[i];
            if (!buffer.ptr || buffer.len == 0) {
                continue;
            }
            for (const auto& attr : attrs[i]) {
                if (attr.type != rhi::VertexAttribute::Position ||
                    attr.stride == 0 || buffer.len <= attr.offset) {
                    continue;
                }
                const uint64_t remaining = buffer.len - attr.offset;
                stats.vertices +=
                    (remaining + attr.stride - 1u) / attr.stride;
                break;
            }
        }
    } else if (const auto dynamic_mesh =
                   std::dynamic_pointer_cast<zr::sg::DynamicMesh>(mesh)) {
        stats.vertices += dynamic_mesh->get_vertices().size();
        stats.triangles += dynamic_mesh->get_triangles().size();
    }
}

SceneGeometryStats collect_scene_stats(const std::shared_ptr<Node>& node) {
    SceneGeometryStats stats;
    for_each_node(node, [&](const std::shared_ptr<Node>& current) {
        accumulate_mesh_stats(current->get_mesh(), stats);
    });
    return stats;
}

constexpr const char* kCategories[] = {"indoor", "city", "portrait", "other"};

}  // namespace

struct SceneViewer::Impl {
    struct LightHandle {
        std::shared_ptr<Light> light;
        bool shadow_capable{false};
    };

    struct MaterialState {
        std::shared_ptr<Material> material;
        bool original_lit{true};
    };

    GLFWwindow* window{nullptr};
    zr::Renderer renderer;
    std::shared_ptr<View> view;
    std::shared_ptr<Scene> scene;
    std::shared_ptr<PerspectiveCamera> camera;
    std::shared_ptr<Node> model;
    std::shared_ptr<SingleLayerTexture> fallback_texture;
    std::vector<LightHandle> lights;
    std::vector<MaterialState> material_states;
    EnvironmentIblLibrary ibl_library;
    bool environment_active{false};
    std::string environment_profile_id;
    std::string current_category_profile{"other"};
    uint64_t scene_vertices{0};
    uint64_t scene_triangles{0};

    std::vector<SceneEntry> entries;
    std::vector<size_t> playable;
    size_t current_catalog_index{static_cast<size_t>(-1)};
    std::string current_category{"indoor"};
    bool include_disabled{false};

    std::vector<uint32_t> animation_keys;
    size_t animation_index{0};
    std::vector<std::shared_ptr<Animation>> current_animations;
    bool paused{false};

    bool shadows_on{true};
    bool pcss{false};
    uint32_t cascade_count{4};
    bool unlit{false};

    glm::vec3 default_target{0.0f};
    float default_yaw_deg{35.0f};
    float default_pitch_deg{15.0f};
    float default_radius{5.0f};
    float default_fov_deg{45.0f};

    glm::vec3 target{0.0f};
    float yaw_deg{35.0f};
    float pitch_deg{15.0f};
    float radius{5.0f};
    float fov_deg{45.0f};
    float fit_radius{1.0f};
    float min_radius{0.1f};
    float max_radius{100.0f};

    int viewport_width{1280};
    int viewport_height{720};
    int pending_width{0};
    int pending_height{0};
    bool resize_pending{false};

    bool mouse_dragging{false};
    double last_mouse_x{0.0};
    double last_mouse_y{0.0};
    double scroll_accum{0.0};
    std::array<bool, GLFW_KEY_LAST + 1> key_prev{};

    double last_time{0.0};
    double title_timer{0.0};
    int title_frames{0};

    static Impl* from_window(GLFWwindow* window) {
        return static_cast<Impl*>(glfwGetWindowUserPointer(window));
    }

    static void framebuffer_callback(GLFWwindow* window, int width, int height) {
        Impl* self = from_window(window);
        if (!self) {
            return;
        }
        self->pending_width = std::max(1, width);
        self->pending_height = std::max(1, height);
        self->resize_pending = true;
    }

    static void scroll_callback(GLFWwindow* window, double, double yoffset) {
        Impl* self = from_window(window);
        if (self) {
            self->scroll_accum += yoffset;
        }
    }

    bool key_pressed(int key) {
        if (key < 0 || key > GLFW_KEY_LAST) {
            return false;
        }
        const bool down = glfwGetKey(window, key) == GLFW_PRESS;
        const bool pressed = down && !key_prev[static_cast<size_t>(key)];
        key_prev[static_cast<size_t>(key)] = down;
        return pressed;
    }

    std::shared_ptr<Texture> get_fallback_texture() {
        if (!fallback_texture) {
            fallback_texture = std::make_shared<SingleLayerTexture>(
                1, 1, 1, rhi::ColorFormat::R8G8B8A8_SRGB,
                rhi::TextureType::Texture2D, 1, 1, true);
            const unsigned char pixel[4] = {200, 200, 200, 255};
            fallback_texture->update_content(pixel, 4, 0, 0, 4);
        }
        return fallback_texture;
    }

    void apply_shadow_state() {
        for (auto& handle : lights) {
            if (!handle.light) {
                continue;
            }
            ShadowSettings settings = handle.light->get_shadow_settings();
            settings.enabled = shadows_on && handle.shadow_capable;
            settings.cascade_count = cascade_count;
            settings.use_quality_override = true;
            settings.quality = pcss ? zr::core::ShadowQuality::Pcss
                                    : zr::core::ShadowQuality::Pcf;
            handle.light->set_shadow_settings(settings);
        }
    }

    void apply_unlit_state() {
        for (auto& state : material_states) {
            if (!state.material) {
                continue;
            }
            if (unlit || !state.original_lit) {
                state.material->set_light_enabled(false);
                state.material->set_environment_enabled(false);
            } else {
                state.material->set_light_enabled(true);
                state.material->set_environment_enabled(environment_active);
            }
        }
    }

    void stop_animations() {
        for (auto& animation : current_animations) {
            if (animation) {
                animation->stop();
            }
        }
        current_animations.clear();
    }

    void start_animation(const SceneEntry& entry, const std::shared_ptr<Node>& model_node) {
        stop_animations();
        animation_keys = model_node ? model_node->get_animation_keys()
                                    : std::vector<uint32_t>{};
        animation_index = 0;
        if (animation_keys.empty()) {
            g_animation_time_ms = 0;
            return;
        }
        if (entry.animation_index >= 0 &&
            static_cast<size_t>(entry.animation_index) < animation_keys.size()) {
            animation_index = static_cast<size_t>(entry.animation_index);
        }
        const uint32_t key = animation_keys[animation_index];
        const auto animations = model_node->get_animation(key);
        for (const auto& animation : animations) {
            if (!animation) {
                continue;
            }
            animation->set_is_looped(true);
            animation->play(0);
            current_animations.push_back(animation);
        }
        g_animation_time_ms = static_cast<uint64_t>(
            std::llround(std::max(0.0f, entry.animation_time) * 1000.0f));
    }

    void change_animation(int step) {
        if (animation_keys.empty() || !model) {
            return;
        }
        stop_animations();
        const int count = static_cast<int>(animation_keys.size());
        int next = (static_cast<int>(animation_index) + step) % count;
        if (next < 0) {
            next += count;
        }
        animation_index = static_cast<size_t>(next);
        const uint32_t key = animation_keys[animation_index];
        for (const auto& animation : model->get_animation(key)) {
            if (!animation) {
                continue;
            }
            animation->set_is_looped(true);
            animation->play(0);
            current_animations.push_back(animation);
        }
        g_animation_time_ms = 0;
    }

    bool load_scene(const SceneEntry& entry) {
        renderer.wait_idle();

        const EnvironmentProfile& profile = entry.environment;

        Bounds bounds;
        const bool has_bounds = compute_gltf_bounds(entry.model_path, bounds);

        auto new_model = std::make_shared<GltfNode>(entry.model_path, "", entry.display_name);
        if (!new_model->is_valid()) {
            std::cerr << "failed to load scene " << entry.id << ": "
                      << new_model->get_error() << "\n";
            return false;
        }

        std::vector<MaterialState> new_material_states;
        for_each_node(new_model, [&](const std::shared_ptr<Node>& node) {
            auto material = node->get_component<Material>();
            if (!material) {
                return;
            }
            if (!material->get_tex(TEXTURE_TYPE_DIFFUSE)) {
                material->update_texture(TEXTURE_TYPE_DIFFUSE, get_fallback_texture());
            }
            MaterialState state;
            state.material = material;
            state.original_lit = material->get_light_enabled();
            new_material_states.push_back(std::move(state));
        });

        glm::vec3 center(0.0f);
        float scene_radius = 5.0f;
        if (has_bounds) {
            center = (bounds.min + bounds.max) * 0.5f;
            const glm::vec3 half_extent = (bounds.max - bounds.min) * 0.5f;
            scene_radius = std::max(glm::length(half_extent) * 1.18f, 0.001f);
        }

        const SceneGeometryStats geometry_stats = collect_scene_stats(new_model);

        auto new_scene = std::make_shared<Scene>();
        new_scene->add_node(new_model);

        auto camera_node = new_scene->add_node("viewer_camera");
        auto new_camera = camera_node->add_component<PerspectiveCamera>();
        new_scene->set_active_camera(new_camera);

        const float camera_fov_deg = (entry.camera.enabled && entry.camera.fov_deg > 0.0f)
            ? entry.camera.fov_deg
            : 45.0f;
        const float fit_distance =
            scene_radius / std::sin(glm::radians(camera_fov_deg) * 0.5f);

        glm::vec3 new_target = center;
        float new_yaw_deg = 35.0f;
        float new_pitch_deg = 15.0f;
        float new_radius = fit_distance;
        if (entry.camera.enabled) {
            new_target = entry.camera.target;
            new_yaw_deg = entry.camera.yaw_deg;
            new_pitch_deg = entry.camera.pitch_deg;
            if (entry.camera.radius > 0.0f) {
                new_radius = entry.camera.radius;
            }
        }

        const glm::vec3 camera_direction(
            std::sin(glm::radians(new_yaw_deg)) * std::cos(glm::radians(new_pitch_deg)),
            std::sin(glm::radians(new_pitch_deg)),
            std::cos(glm::radians(new_yaw_deg)) * std::cos(glm::radians(new_pitch_deg)));
        const glm::vec3 initial_camera_pos = new_target + camera_direction * new_radius;

        // Reset shadow filter defaults to the category profile for each scene.
        pcss = profile.shadow.pcss;
        cascade_count = profile.shadow.cascade_count;

        std::vector<LightHandle> new_lights;
        auto add_light = [&](const LightPreset& preset, size_t index) -> LightHandle {
            LightHandle handle;
            const std::string node_name = "light_" + std::to_string(index);
            auto node = new_scene->add_node(node_name);
            const float shadow_distance = preset.max_distance > 0.0f
                ? preset.max_distance
                : std::clamp(scene_radius * 6.0f, 5.0f, 500.0f);
            const float light_size = preset.light_size > 0.0f
                ? preset.light_size
                : std::clamp(scene_radius * 0.02f, 0.01f, 2.0f);
            ShadowSettings shadow;
            shadow.enabled = false;
            shadow.cascade_count = preset.cascade_count > 0 ? preset.cascade_count : 4;
            shadow.max_distance = shadow_distance;
            shadow.softness = preset.softness;
            shadow.light_size = light_size;
            shadow.use_quality_override = true;
            shadow.quality = pcss ? zr::core::ShadowQuality::Pcss
                                  : zr::core::ShadowQuality::Pcf;

            if (preset.type == "spot") {
                node->get_component<zr::sg::Transform>()->set_translation(preset.position);
                auto light = node->add_component<SpotLight>();
                light->set_params(std::cos(glm::radians(preset.outer_deg)),
                                  std::cos(glm::radians(preset.inner_deg)),
                                  1.0f / std::max(preset.range, 0.01f),
                                  preset.color,
                                  preset.direction);
                light->set_shadow_settings(shadow);
                handle.light = light;
                handle.shadow_capable = preset.cast_shadow;
            } else if (preset.type == "point") {
                node->get_component<zr::sg::Transform>()->set_translation(preset.position);
                auto light = node->add_component<PointLight>();
                light->set_params(1.0f / std::max(preset.range, 0.01f), preset.color);
                light->set_shadow_settings(shadow);
                handle.light = light;
                handle.shadow_capable = preset.cast_shadow;
            } else {
                auto light = node->add_component<DirectionalLight>();
                light->set_params(preset.direction, preset.color);
                light->set_shadow_settings(shadow);
                handle.light = light;
                handle.shadow_capable = preset.cast_shadow;
            }
            return handle;
        };

        const glm::vec3 to_camera =
            glm::normalize(initial_camera_pos - center);
        const glm::vec3 forward = -to_camera;
        glm::vec3 right = glm::cross(forward, glm::vec3(0.0f, 1.0f, 0.0f));
        if (glm::length(right) <= 1e-6f) {
            right = glm::vec3(1.0f, 0.0f, 0.0f);
        } else {
            right = glm::normalize(right);
        }
        const glm::vec3 camera_up = glm::cross(right, forward);

        // Per-scene manifest lights keep highest priority over category rigs.
        std::vector<LightPreset> light_presets;
        if (!entry.lights.empty()) {
            light_presets = entry.lights;
        } else {
            for (const EnvironmentLightDef& def : profile.lights) {
                LightPreset preset;
                preset.type = def.type;
                preset.direction = def.camera_relative
                    ? resolve_environment_light_direction(
                          def.azimuth_deg, def.elevation_deg,
                          to_camera, right, camera_up)
                    : def.direction;
                preset.color = def.color;
                preset.cast_shadow = def.cast_shadow;
                preset.cascade_count = def.cascade_count > 0
                    ? def.cascade_count
                    : profile.shadow.cascade_count;
                preset.max_distance = def.max_distance > 0.0f
                    ? def.max_distance
                    : std::clamp(scene_radius * profile.shadow.max_distance_factor,
                                 profile.shadow.max_distance_min,
                                 profile.shadow.max_distance_max);
                preset.softness = def.softness > 0.0f
                    ? def.softness
                    : profile.shadow.softness;
                preset.light_size = def.light_size > 0.0f
                    ? def.light_size
                    : std::clamp(scene_radius * profile.shadow.light_size_factor,
                                 0.01f, 2.0f);
                light_presets.push_back(preset);
            }
        }
        if (entry.shadow_max_distance > 0.0f) {
            for (LightPreset& preset : light_presets) {
                preset.max_distance = entry.shadow_max_distance;
            }
        }
        for (size_t i = 0; i < light_presets.size(); ++i) {
            new_lights.push_back(add_light(light_presets[i], i));
        }
        if (!new_lights.empty() && std::none_of(
                new_lights.begin(), new_lights.end(),
                [](const LightHandle& handle) { return handle.shadow_capable; })) {
            // Keep the first directional light as the primary shadow caster
            // so the shadow toggle always has an effect.
            for (auto& handle : new_lights) {
                if (std::dynamic_pointer_cast<DirectionalLight>(handle.light)) {
                    handle.shadow_capable = true;
                    break;
                }
            }
        }

        // Only add a valid EnvironmentLight node to the scene: an invalid
        // environment node still counts toward RenderWorld's environment light
        // count.
        bool new_environment_active = false;
        if (!profile.ibl_profile.empty()) {
            const EnvironmentIblProfile* ibl = ibl_library.find(profile.ibl_profile);
            if (!ibl) {
                std::cerr << "warning: IBL profile '" << profile.ibl_profile
                          << "' not available; environment disabled for "
                          << entry.id << "\n";
            } else {
                auto env_node = std::make_shared<Node>("environment_light");
                auto env_light = env_node->add_component<EnvironmentLight>();
                env_light->set_params(ibl->sh_params, ibl->prefiltered_paths,
                                      ibl->dfg_path);
                if (env_light->is_valid()) {
                    new_scene->add_node(env_node);
                    new_environment_active = true;
                } else {
                    std::cerr << "warning: failed to build IBL profile '"
                              << profile.ibl_profile
                              << "'; environment disabled for " << entry.id
                              << "\n";
                }
            }
        }

        stop_animations();

        scene = new_scene;
        camera = new_camera;
        model = new_model;
        lights = std::move(new_lights);
        material_states = std::move(new_material_states);
        environment_active = new_environment_active;
        environment_profile_id = profile.ibl_profile;
        current_category_profile = profile.category;
        scene_vertices = geometry_stats.vertices;
        scene_triangles = geometry_stats.triangles;

        default_target = new_target;
        default_yaw_deg = new_yaw_deg;
        default_pitch_deg = new_pitch_deg;
        default_radius = new_radius;
        default_fov_deg = camera_fov_deg;
        target = default_target;
        yaw_deg = default_yaw_deg;
        pitch_deg = default_pitch_deg;
        radius = default_radius;
        fov_deg = default_fov_deg;
        fit_radius = std::max(scene_radius, 0.05f);
        min_radius = std::max(fit_radius * 0.05f, 0.01f);
        max_radius = std::max(fit_distance * 20.0f, radius * 2.0f);

        start_animation(entry, model);
        apply_shadow_state();
        apply_unlit_state();

        view->set_scene(scene);
        view->set_camera(camera);
        view->set_viewport(0, 0, viewport_width, viewport_height);
        view->set_clear_color(profile.clear_color);
        view->set_exposure(profile.exposure);

        std::cout << "loaded [" << entry.category << "] " << entry.display_name
                  << "  (" << entry.id << ")"
                  << " | vertices=" << scene_vertices
                  << " triangles=" << scene_triangles
                  << " | profile=" << current_category_profile
                  << " env=" << (environment_active ? environment_profile_id
                                                    : std::string("off"))
                  << "\n";
        return true;
    }

    void update_camera() {
        if (!camera) {
            return;
        }
        const float pitch = glm::clamp(pitch_deg, -85.0f, 85.0f);
        const float yaw = glm::radians(yaw_deg);
        const float pitch_rad = glm::radians(pitch);
        const glm::vec3 offset(
            std::sin(yaw) * std::cos(pitch_rad),
            std::sin(pitch_rad),
            std::cos(yaw) * std::cos(pitch_rad));
        const glm::vec3 position = target + offset * radius;
        camera->look_at(position, target, glm::vec3(0.0f, 1.0f, 0.0f));
        const float aspect = viewport_height > 0
            ? static_cast<float>(viewport_width) / static_cast<float>(viewport_height)
            : 1.0f;
        const float near_plane = std::max(0.001f, fit_radius * 0.001f);
        const float far_plane = std::max(100.0f, fit_radius * 50.0f);
        camera->perspective(glm::radians(fov_deg), aspect, near_plane, far_plane);
    }

    void reset_camera() {
        target = default_target;
        yaw_deg = default_yaw_deg;
        pitch_deg = default_pitch_deg;
        radius = default_radius;
        fov_deg = default_fov_deg;
    }

    size_t playable_position() const {
        for (size_t i = 0; i < playable.size(); ++i) {
            if (playable[i] == current_catalog_index) {
                return i;
            }
        }
        return static_cast<size_t>(-1);
    }

    bool load_initial(const std::string& initial_scene) {
        if (playable.empty()) {
            std::cerr << "no playable scenes in catalog\n";
            return false;
        }
        size_t start = 0;
        if (!initial_scene.empty()) {
            bool found = false;
            for (size_t i = 0; i < playable.size(); ++i) {
                const SceneEntry& entry = entries[playable[i]];
                if (entry.id == initial_scene ||
                    entry.model_path == initial_scene ||
                    entry.display_name == initial_scene) {
                    start = i;
                    found = true;
                    break;
                }
            }
            if (!found) {
                std::cerr << "scene not found or disabled: " << initial_scene << "\n";
                return false;
            }
        }
        for (size_t attempt = 0; attempt < playable.size(); ++attempt) {
            const size_t index = (start + attempt) % playable.size();
            const size_t catalog_index = playable[index];
            const SceneEntry& entry = entries[catalog_index];
            if (load_scene(entry)) {
                current_catalog_index = catalog_index;
                current_category = entry.category;
                return true;
            }
        }
        std::cerr << "failed to load any scene\n";
        return false;
    }

    void switch_relative(int step) {
        if (playable.empty()) {
            return;
        }
        const size_t pos = playable_position();
        const size_t count = playable.size();
        if (pos == static_cast<size_t>(-1)) {
            return;
        }
        for (size_t attempt = 1; attempt <= count; ++attempt) {
            const size_t candidate = (step >= 0)
                ? (pos + attempt) % count
                : (pos + count - (attempt % count)) % count;
            const size_t catalog_index = playable[candidate];
            const SceneEntry& entry = entries[catalog_index];
            if (entry.category != current_category) {
                continue;
            }
            if (load_scene(entry)) {
                current_catalog_index = catalog_index;
                return;
            }
        }
    }

    void cycle_category() {
        if (playable.empty()) {
            return;
        }
        const int category_count = static_cast<int>(sizeof(kCategories) / sizeof(kCategories[0]));
        int current = 0;
        for (int i = 0; i < category_count; ++i) {
            if (current_category == kCategories[i]) {
                current = i;
                break;
            }
        }
        const size_t pos = playable_position();
        for (int offset = 1; offset <= category_count; ++offset) {
            const std::string next_category =
                kCategories[(current + offset) % category_count];
            const size_t start = pos == static_cast<size_t>(-1)
                ? 0 : (pos + 1) % playable.size();
            for (size_t i = 0; i < playable.size(); ++i) {
                const size_t index = (start + i) % playable.size();
                const size_t catalog_index = playable[index];
                const SceneEntry& entry = entries[catalog_index];
                if (entry.category != next_category) {
                    continue;
                }
                if (load_scene(entry)) {
                    current_catalog_index = catalog_index;
                    current_category = entry.category;
                    return;
                }
            }
        }
    }

    void handle_resize() {
        if (!resize_pending) {
            return;
        }
        resize_pending = false;
        viewport_width = std::max(1, pending_width);
        viewport_height = std::max(1, pending_height);
        if (view) {
            view->set_viewport(0, 0, viewport_width, viewport_height);
        }
        renderer.request_resize(static_cast<uint32_t>(viewport_width),
                                static_cast<uint32_t>(viewport_height));
    }

    void handle_mouse(float dt) {
        (void)dt;
        double x = 0.0;
        double y = 0.0;
        glfwGetCursorPos(window, &x, &y);
        const bool left = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        const bool right = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
        if (left || right) {
            if (mouse_dragging) {
                const float dx = static_cast<float>(x - last_mouse_x);
                const float dy = static_cast<float>(y - last_mouse_y);
                if (left) {
                    yaw_deg -= dx * 0.3f;
                    pitch_deg = glm::clamp(pitch_deg + dy * 0.3f, -85.0f, 85.0f);
                }
                if (right) {
                    const float pitch = glm::clamp(pitch_deg, -85.0f, 85.0f);
                    const float yaw = glm::radians(yaw_deg);
                    const float pitch_rad = glm::radians(pitch);
                    const glm::vec3 offset(
                        std::sin(yaw) * std::cos(pitch_rad),
                        std::sin(pitch_rad),
                        std::cos(yaw) * std::cos(pitch_rad));
                    const glm::vec3 forward = -offset;
                    const glm::vec3 world_up(0.0f, 1.0f, 0.0f);
                    const glm::vec3 right_axis =
                        glm::normalize(glm::cross(forward, world_up));
                    const glm::vec3 up_axis = glm::cross(right_axis, forward);
                    target -= right_axis * (dx * radius * 0.0015f);
                    target += up_axis * (dy * radius * 0.0015f);
                }
            }
            last_mouse_x = x;
            last_mouse_y = y;
            mouse_dragging = true;
        } else {
            mouse_dragging = false;
        }

        if (scroll_accum != 0.0) {
            radius = glm::clamp(
                radius * std::pow(0.9f, static_cast<float>(scroll_accum)),
                min_radius, max_radius);
            scroll_accum = 0.0;
        }
    }

    void handle_keys() {
        if (key_pressed(GLFW_KEY_ESCAPE)) {
            glfwSetWindowShouldClose(window, GLFW_TRUE);
            return;
        }
        if (key_pressed(GLFW_KEY_LEFT_BRACKET)) {
            switch_relative(-1);
        }
        if (key_pressed(GLFW_KEY_RIGHT_BRACKET)) {
            switch_relative(1);
        }
        if (key_pressed(GLFW_KEY_TAB)) {
            cycle_category();
        }
        if (key_pressed(GLFW_KEY_R)) {
            reset_camera();
        }
        if (key_pressed(GLFW_KEY_SPACE)) {
            paused = !paused;
        }
        if (key_pressed(GLFW_KEY_N)) {
            change_animation(1);
        }
        if (key_pressed(GLFW_KEY_S)) {
            shadows_on = !shadows_on;
            apply_shadow_state();
        }
        if (key_pressed(GLFW_KEY_Q)) {
            pcss = !pcss;
            apply_shadow_state();
        }
        if (key_pressed(GLFW_KEY_C)) {
            cascade_count = cascade_count >= 4 ? 1 : cascade_count + 1;
            apply_shadow_state();
        }
        if (key_pressed(GLFW_KEY_U)) {
            unlit = !unlit;
            apply_unlit_state();
        }
    }

    void update_title(double elapsed) {
        if (!window) {
            return;
        }
        title_timer += elapsed;
        ++title_frames;
        if (title_timer < 0.25) {
            return;
        }
        const double fps = title_frames / std::max(title_timer, 0.0001);
        const double ms = title_timer * 1000.0 / std::max(title_frames, 1);
        title_frames = 0;
        title_timer = 0.0;

        std::ostringstream title;
        const SceneEntry* entry = current_catalog_index < entries.size()
            ? &entries[current_catalog_index] : nullptr;
        title << "zr_demo | ";
        if (entry) {
            title << "[" << entry->category << "] " << entry->display_name;
        } else {
            title << "(no scene)";
        }
        title << " | verts=" << scene_vertices
              << " tris=" << scene_triangles;
        title << " | " << static_cast<int>(std::lround(fps)) << " FPS ("
              << static_cast<int>(std::lround(ms)) << " ms)";
        title << " | shadows=" << (shadows_on ? "on" : "off")
              << " " << (pcss ? "PCSS" : "PCF")
              << " cascades=" << cascade_count;
        title << " | profile=" << current_category_profile
              << " env=" << (environment_active ? environment_profile_id
                                                : std::string("off"));
        if (!animation_keys.empty()) {
            title << " | anim " << (animation_index + 1) << "/"
                  << animation_keys.size() << (paused ? " paused" : " playing");
        } else {
            title << " | static";
        }
        if (unlit) {
            title << " | unlit";
        }
        glfwSetWindowTitle(window, title.str().c_str());
    }

    void print_help() const {
        std::cout << "ZR Demo Scene Viewer\n"
                  << "  drag left mouse : orbit camera\n"
                  << "  drag right mouse: pan camera\n"
                  << "  scroll          : zoom\n"
                  << "  [ / ]           : previous / next scene in category\n"
                  << "  Tab             : next category (indoor/city/portrait)\n"
                  << "  R               : reset camera\n"
                  << "  Space           : pause / resume animation\n"
                  << "  N               : next animation\n"
                  << "  S               : toggle shadows\n"
                  << "  Q               : toggle PCF / PCSS\n"
                  << "  C               : cycle cascade count 1..4\n"
                  << "  U               : toggle lit / unlit\n"
                  << "  Esc             : quit\n";
    }
};

SceneViewer::SceneViewer() : _impl(std::make_unique<Impl>()) {}

SceneViewer::~SceneViewer() = default;

bool SceneViewer::init(GLFWwindow* window,
                       const std::string& shader_root,
                       const std::vector<SceneEntry>& catalog,
                       const std::string& initial_scene,
                       bool include_disabled) {
    Impl& self = *_impl;
    self.window = window;
    self.entries = catalog;
    self.include_disabled = include_disabled;
    glfwSetWindowUserPointer(window, &self);
    glfwSetFramebufferSizeCallback(window, &Impl::framebuffer_callback);
    glfwSetScrollCallback(window, &Impl::scroll_callback);

    int fb_width = 0;
    int fb_height = 0;
    glfwGetFramebufferSize(window, &fb_width, &fb_height);
    self.viewport_width = std::max(1, fb_width);
    self.viewport_height = std::max(1, fb_height);

    zr::RendererConfig config;
    config.samples = rhi::SampleCount::SC_COUNT_1;
    config.asset_base_dir = shader_root;
    config.shadow_map_size = 2048;
    config.spot_shadow_map_size = 1024;
    config.point_shadow_map_size = 512;
    config.shadow_max_cascades = 4;
    config.shadow_quality = zr::core::ShadowQuality::Pcf;
    config.shadow_debug_mode = zr::core::ShadowDebugMode::Off;

    zr::NativeWindowHandle handle{};
    handle.window = window;
    if (!self.renderer.init(handle, config)) {
        std::cerr << "Renderer::init failed\n";
        return false;
    }

    Animation::set_time_provider(&animation_time_provider);
    g_animation_time_ms = 0;

    self.ibl_library.load(shader_root);

    self.view = std::make_shared<View>();
    self.view->set_viewport(0, 0, self.viewport_width, self.viewport_height);

    for (size_t i = 0; i < self.entries.size(); ++i) {
        if (!self.entries[i].disabled || include_disabled) {
            self.playable.push_back(i);
        }
    }
    if (self.playable.empty()) {
        std::cerr << "no playable scenes found under scene root\n";
        self.renderer.wait_idle();
        self.renderer.shutdown();
        return false;
    }

    if (!self.load_initial(initial_scene)) {
        self.renderer.wait_idle();
        self.renderer.shutdown();
        return false;
    }

    self.last_time = glfwGetTime();
    self.title_timer = 0.0;
    self.title_frames = 0;
    self.key_prev.fill(false);
    self.print_help();
    return true;
}

int SceneViewer::run() {
    Impl& self = *_impl;
    while (!glfwWindowShouldClose(self.window)) {
        glfwPollEvents();
        if (glfwGetKey(self.window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
            glfwSetWindowShouldClose(self.window, GLFW_TRUE);
        }

        const double now = glfwGetTime();
        const float dt = static_cast<float>(
            std::clamp(now - self.last_time, 0.0, 0.1));
        self.last_time = now;

        self.handle_keys();
        self.handle_mouse(dt);
        if (glfwWindowShouldClose(self.window)) {
            break;
        }
        if (!self.paused && !self.animation_keys.empty()) {
            g_animation_time_ms += static_cast<uint64_t>(dt * 1000.0f);
        }
        self.handle_resize();
        self.update_camera();
        if (self.view) {
            self.view->update();
        }

        const zr::FrameResult result = self.renderer.render(*self.view);
        if (result == zr::FrameResult::Failed) {
            std::cerr << "Renderer::render failed\n";
            self.renderer.wait_idle();
            self.renderer.shutdown();
            return 1;
        }
        self.update_title(dt);
    }

    self.renderer.wait_idle();
    self.renderer.shutdown();
    return 0;
}

}  // namespace demo
