#include "scene_catalog.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <unordered_map>

#include <json/json.h>

namespace demo {
namespace {

std::string to_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

glm::vec3 read_vec3(const Json::Value& value, const glm::vec3& fallback) {
    if (!value.isArray() || value.size() < 3) {
        return fallback;
    }
    return glm::vec3(value[0].asFloat(), value[1].asFloat(), value[2].asFloat());
}

glm::vec4 read_vec4(const Json::Value& value, const glm::vec4& fallback) {
    if (!value.isArray() || value.size() < 3) {
        return fallback;
    }
    const float w = value.size() >= 4 ? value[3].asFloat() : 1.0f;
    return glm::vec4(value[0].asFloat(), value[1].asFloat(), value[2].asFloat(), w);
}

void parse_camera(const Json::Value& value, CameraPreset& camera) {
    if (!value.isObject()) {
        return;
    }
    camera.enabled = true;
    if (value.isMember("target")) {
        camera.target = read_vec3(value["target"], camera.target);
    }
    if (value.isMember("yaw_deg")) {
        camera.yaw_deg = value["yaw_deg"].asFloat();
    }
    if (value.isMember("pitch_deg")) {
        camera.pitch_deg = value["pitch_deg"].asFloat();
    }
    if (value.isMember("radius")) {
        camera.radius = value["radius"].asFloat();
    }
    if (value.isMember("fov_deg")) {
        camera.fov_deg = value["fov_deg"].asFloat();
    }
}

void parse_lights(const Json::Value& value, std::vector<LightPreset>& lights) {
    if (!value.isArray()) {
        return;
    }
    lights.clear();
    for (const auto& item : value) {
        if (!item.isObject()) {
            continue;
        }
        LightPreset light;
        if (item.isMember("type")) {
            light.type = to_lower(item["type"].asString());
        }
        if (item.isMember("direction")) {
            light.direction = read_vec3(item["direction"], light.direction);
        }
        if (item.isMember("position")) {
            light.position = read_vec3(item["position"], light.position);
        }
        if (item.isMember("color")) {
            light.color = read_vec4(item["color"], light.color);
        }
        if (item.isMember("range")) {
            light.range = std::max(0.01f, item["range"].asFloat());
        }
        if (item.isMember("outer_deg")) {
            light.outer_deg = item["outer_deg"].asFloat();
        }
        if (item.isMember("inner_deg")) {
            light.inner_deg = item["inner_deg"].asFloat();
        }
        if (item.isMember("cast_shadow")) {
            light.cast_shadow = item["cast_shadow"].asBool();
        }
        if (item.isMember("cascade_count")) {
            light.cascade_count = item["cascade_count"].asUInt();
        }
        if (item.isMember("max_distance")) {
            light.max_distance = item["max_distance"].asFloat();
        }
        if (item.isMember("softness")) {
            light.softness = item["softness"].asFloat();
        }
        if (item.isMember("light_size")) {
            light.light_size = item["light_size"].asFloat();
        }
        lights.push_back(light);
    }
}

bool load_manifest(const std::string& path, Json::Value& root) {
    if (path.empty()) {
        return false;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    const std::string content = buffer.str();
    if (content.empty()) {
        return false;
    }
    std::string errors;
    Json::CharReaderBuilder builder;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    if (!reader->parse(content.data(), content.data() + content.size(),
                       &root, &errors)) {
        std::cerr << "failed to parse scene manifest " << path << ": "
                  << errors << "\n";
        return false;
    }
    return true;
}

std::string category_from_path(const std::filesystem::path& relative) {
    const auto first = relative.begin();
    if (first == relative.end()) {
        return "other";
    }
    std::string category = first->string();
    std::transform(category.begin(), category.end(), category.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (category == "indoor" || category == "city" || category == "portrait") {
        return category;
    }
    return "other";
}

std::string display_name_from_path(const std::filesystem::path& relative) {
    return relative.stem().string();
}

}  // namespace

std::vector<SceneEntry> SceneCatalog::load(const CatalogOptions& options) {
    std::vector<SceneEntry> entries;
    const std::filesystem::path root(options.scene_root);
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec) || ec) {
        std::cerr << "scene root is not a directory: " << options.scene_root << "\n";
        return entries;
    }

    for (const auto& item : std::filesystem::recursive_directory_iterator(root, ec)) {
        if (ec) {
            break;
        }
        if (!item.is_regular_file(ec) || ec) {
            continue;
        }
        const std::string extension = to_lower(item.path().extension().string());
        if (extension != ".gltf" && extension != ".glb") {
            continue;
        }
        const auto relative = std::filesystem::relative(item.path(), root, ec);
        if (ec) {
            continue;
        }
        SceneEntry entry;
        entry.category = category_from_path(relative);
        entry.id = relative.generic_string();
        entry.display_name = display_name_from_path(relative);
        entry.model_path = std::filesystem::absolute(item.path(), ec).generic_string();
        if (ec) {
            entry.model_path = item.path().generic_string();
            ec.clear();
        }
        entries.push_back(std::move(entry));
    }

    std::sort(entries.begin(), entries.end(),
              [](const SceneEntry& lhs, const SceneEntry& rhs) {
                  if (lhs.category != rhs.category) {
                      return lhs.category < rhs.category;
                  }
                  return lhs.id < rhs.id;
              });

    std::unordered_map<std::string, EnvironmentProfile> category_profiles;
    for (const char* category : {"indoor", "city", "portrait", "other"}) {
        category_profiles[category] = builtin_environment_profile(category);
    }
    auto assign_category_profiles = [&]() {
        for (auto& entry : entries) {
            const auto it = category_profiles.find(entry.category);
            entry.environment = it != category_profiles.end()
                ? it->second
                : category_profiles["other"];
        }
    };
    assign_category_profiles();

    Json::Value manifest;
    if (!load_manifest(options.manifest_path, manifest)) {
        return entries;
    }

    if (manifest.isMember("categories") && manifest["categories"].isObject()) {
        const Json::Value& categories = manifest["categories"];
        for (const auto& name : categories.getMemberNames()) {
            const std::string category = to_lower(name);
            auto it = category_profiles.find(category);
            if (it == category_profiles.end()) {
                continue;
            }
            merge_environment_override(categories[name], it->second);
        }
        assign_category_profiles();
    }

    std::unordered_map<std::string, size_t> by_id;
    for (size_t i = 0; i < entries.size(); ++i) {
        by_id[entries[i].id] = i;
    }

    if (manifest.isMember("disabled") && manifest["disabled"].isObject()) {
        const Json::Value& disabled = manifest["disabled"];
        for (const auto& name : disabled.getMemberNames()) {
            auto it = by_id.find(name);
            if (it == by_id.end()) {
                continue;
            }
            SceneEntry& entry = entries[it->second];
            entry.disabled = true;
            entry.disabled_reason = disabled[name].isString()
                ? disabled[name].asString()
                : "disabled by scene manifest";
        }
    }

    if (manifest.isMember("scenes") && manifest["scenes"].isObject()) {
        const Json::Value& scenes = manifest["scenes"];
        for (const auto& name : scenes.getMemberNames()) {
            auto it = by_id.find(name);
            const Json::Value& value = scenes[name];
            if (it == by_id.end() || !value.isObject()) {
                continue;
            }
            SceneEntry& entry = entries[it->second];
            if (value.isMember("display_name")) {
                entry.display_name = value["display_name"].asString();
            }
            if (value.isMember("disabled")) {
                entry.disabled = value["disabled"].asBool();
                if (entry.disabled && entry.disabled_reason.empty()) {
                    entry.disabled_reason = "disabled by scene manifest";
                }
            }
            if (value.isMember("disabled_reason")) {
                entry.disabled_reason = value["disabled_reason"].asString();
            }
            if (value.isMember("camera")) {
                parse_camera(value["camera"], entry.camera);
            }
            if (value.isMember("lights")) {
                parse_lights(value["lights"], entry.lights);
            }
            if (value.isMember("animation_index")) {
                entry.animation_index = std::max(0, value["animation_index"].asInt());
            }
            if (value.isMember("animation_time")) {
                entry.animation_time = std::max(0.0f, value["animation_time"].asFloat());
            }
            if (value.isMember("shadow_max_distance")) {
                entry.shadow_max_distance =
                    std::max(0.0f, value["shadow_max_distance"].asFloat());
            }
            if (value.isMember("environment")) {
                merge_environment_override(value["environment"],
                                           entry.environment);
            }
        }
    }

    return entries;
}

}  // namespace demo
