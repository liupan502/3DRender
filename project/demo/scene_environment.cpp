#include "scene_environment.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>

#include <json/json.h>

namespace demo {
namespace {

std::string to_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool is_finite_number(const Json::Value& value) {
    if (!value.isNumeric()) {
        return false;
    }
    return std::isfinite(value.asFloat());
}

bool read_vec3(const Json::Value& value, glm::vec3& out) {
    if (!value.isArray() || value.size() < 3 ||
        !is_finite_number(value[0]) || !is_finite_number(value[1]) ||
        !is_finite_number(value[2])) {
        return false;
    }
    out = glm::vec3(value[0].asFloat(), value[1].asFloat(), value[2].asFloat());
    return true;
}

bool read_vec4(const Json::Value& value, glm::vec4& out) {
    if (!value.isArray() || value.size() < 3 ||
        !is_finite_number(value[0]) || !is_finite_number(value[1]) ||
        !is_finite_number(value[2])) {
        return false;
    }
    if (value.size() >= 4 && !is_finite_number(value[3])) {
        return false;
    }
    const float w = value.size() >= 4 ? value[3].asFloat() : 1.0f;
    out = glm::vec4(value[0].asFloat(), value[1].asFloat(),
                    value[2].asFloat(), w);
    return true;
}

void parse_shadow_override(const Json::Value& value,
                           EnvironmentShadowProfile& shadow) {
    if (!value.isObject()) {
        return;
    }
    if (value.isMember("pcss") && value["pcss"].isBool()) {
        shadow.pcss = value["pcss"].asBool();
    }
    if (value.isMember("quality") && value["quality"].isString()) {
        const std::string quality = to_lower(value["quality"].asString());
        if (quality == "pcss") {
            shadow.pcss = true;
        } else if (quality == "pcf") {
            shadow.pcss = false;
        }
    }
    if (value.isMember("cascade_count") && is_finite_number(value["cascade_count"])) {
        const int count = value["cascade_count"].asInt();
        if (count >= 1 && count <= 4) {
            shadow.cascade_count = static_cast<uint32_t>(count);
        }
    }
    if (value.isMember("softness") && is_finite_number(value["softness"])) {
        const float softness = value["softness"].asFloat();
        if (softness >= 0.0f) {
            shadow.softness = softness;
        }
    }
    if (value.isMember("light_size_factor") &&
        is_finite_number(value["light_size_factor"])) {
        const float factor = value["light_size_factor"].asFloat();
        if (factor >= 0.0f) {
            shadow.light_size_factor = factor;
        }
    }
    if (value.isMember("max_distance_factor") &&
        is_finite_number(value["max_distance_factor"])) {
        const float factor = value["max_distance_factor"].asFloat();
        if (factor > 0.0f) {
            shadow.max_distance_factor = factor;
        }
    }
    if (value.isMember("max_distance_min") &&
        is_finite_number(value["max_distance_min"])) {
        const float minimum = value["max_distance_min"].asFloat();
        if (minimum >= 0.0f && minimum <= shadow.max_distance_max) {
            shadow.max_distance_min = minimum;
        }
    }
    if (value.isMember("max_distance_max") &&
        is_finite_number(value["max_distance_max"])) {
        const float maximum = value["max_distance_max"].asFloat();
        if (maximum >= shadow.max_distance_min) {
            shadow.max_distance_max = maximum;
        }
    }
}

void parse_light_override(const Json::Value& value, EnvironmentProfile& profile) {
    if (!value.isArray()) {
        return;
    }
    std::vector<EnvironmentLightDef> lights;
    for (const Json::Value& item : value) {
        if (!item.isObject()) {
            continue;
        }
        EnvironmentLightDef light;
        if (item.isMember("type") && item["type"].isString()) {
            light.type = to_lower(item["type"].asString());
        }
        if (item.isMember("camera_relative") && item["camera_relative"].isBool()) {
            light.camera_relative = item["camera_relative"].asBool();
        }
        if (item.isMember("azimuth_deg") && is_finite_number(item["azimuth_deg"])) {
            light.azimuth_deg = item["azimuth_deg"].asFloat();
        } else if (item.isMember("azimuth") && is_finite_number(item["azimuth"])) {
            light.azimuth_deg = item["azimuth"].asFloat();
        }
        if (item.isMember("elevation_deg") && is_finite_number(item["elevation_deg"])) {
            light.elevation_deg = item["elevation_deg"].asFloat();
        } else if (item.isMember("elevation") && is_finite_number(item["elevation"])) {
            light.elevation_deg = item["elevation"].asFloat();
        }
        if (item.isMember("direction") && read_vec3(item["direction"], light.direction)) {
            if (!item.isMember("azimuth_deg") && !item.isMember("azimuth") &&
                !item.isMember("camera_relative")) {
                light.camera_relative = false;
            }
        }
        if (item.isMember("color") && read_vec4(item["color"], light.color)) {
            // color.w carries intensity.
        }
        if (item.isMember("cast_shadow") && item["cast_shadow"].isBool()) {
            light.cast_shadow = item["cast_shadow"].asBool();
        }
        if (item.isMember("cascade_count") && is_finite_number(item["cascade_count"])) {
            const int count = item["cascade_count"].asInt();
            if (count >= 1 && count <= 4) {
                light.cascade_count = static_cast<uint32_t>(count);
            }
        }
        if (item.isMember("max_distance") && is_finite_number(item["max_distance"])) {
            const float distance = item["max_distance"].asFloat();
            if (distance > 0.0f) {
                light.max_distance = distance;
            }
        }
        if (item.isMember("softness") && is_finite_number(item["softness"])) {
            const float softness = item["softness"].asFloat();
            if (softness >= 0.0f) {
                light.softness = softness;
            }
        }
        if (item.isMember("light_size") && is_finite_number(item["light_size"])) {
            const float light_size = item["light_size"].asFloat();
            if (light_size > 0.0f) {
                light.light_size = light_size;
            }
        }
        lights.push_back(light);
    }
    if (!lights.empty()) {
        profile.lights = std::move(lights);
    }
}

EnvironmentLightDef directional_light(float azimuth_deg, float elevation_deg,
                                      const glm::vec4& color, bool cast_shadow) {
    EnvironmentLightDef light;
    light.type = "directional";
    light.camera_relative = true;
    light.azimuth_deg = azimuth_deg;
    light.elevation_deg = elevation_deg;
    light.color = color;
    light.cast_shadow = cast_shadow;
    return light;
}

}  // namespace

EnvironmentProfile builtin_environment_profile(const std::string& category_in) {
    const std::string category = to_lower(category_in);
    EnvironmentProfile profile;
    profile.category = category;

    if (category == "indoor") {
        // Deep warm charcoal background (pre-color-grading linear clear value).
        profile.clear_color = glm::vec4(0.036f, 0.031f, 0.027f, 1.0f);
        profile.exposure = 1.10f;
        profile.ibl_profile = "indoor";
        profile.shadow.pcss = false;
        profile.shadow.cascade_count = 3;
        profile.shadow.softness = 1.35f;
        profile.shadow.light_size_factor = 0.03f;
        profile.shadow.max_distance_factor = 3.0f;
        // Warm window-like key from upper-left/front.
        profile.lights.push_back(directional_light(
            -32.0f, 42.0f, glm::vec4(1.0f, 0.89f, 0.74f, 2.2f), true));
        // Cool fill from right/up.
        profile.lights.push_back(directional_light(
            55.0f, 25.0f, glm::vec4(0.55f, 0.68f, 0.88f, 0.70f), false));
        // Subtle warm low bounce/rim.
        profile.lights.push_back(directional_light(
            165.0f, 12.0f, glm::vec4(1.0f, 0.80f, 0.62f, 0.45f), false));
        return profile;
    }

    if (category == "city") {
        // Cool blue-gray sky background.
        profile.clear_color = glm::vec4(0.13f, 0.18f, 0.27f, 1.0f);
        profile.exposure = 1.0f;
        profile.ibl_profile = "city";
        profile.shadow.pcss = false;
        profile.shadow.cascade_count = 4;
        profile.shadow.softness = 0.9f;
        profile.shadow.light_size_factor = 0.015f;
        profile.shadow.max_distance_factor = 8.0f;
        // Warm-white sun key from upper-left/front.
        profile.lights.push_back(directional_light(
            -38.0f, 48.0f, glm::vec4(1.0f, 0.95f, 0.86f, 2.4f), true));
        // Blue sky fill from right/up.
        profile.lights.push_back(directional_light(
            58.0f, 38.0f, glm::vec4(0.52f, 0.68f, 1.0f, 0.90f), false));
        // Cool rim/back.
        profile.lights.push_back(directional_light(
            165.0f, 32.0f, glm::vec4(0.62f, 0.76f, 0.95f, 0.80f), false));
        return profile;
    }

    if (category == "portrait") {
        // Neutral dark gray studio background.
        profile.clear_color = glm::vec4(0.040f, 0.041f, 0.044f, 1.0f);
        profile.exposure = 1.0f;
        profile.ibl_profile = "portrait";
        profile.shadow.pcss = true;
        profile.shadow.cascade_count = 2;
        profile.shadow.softness = 1.5f;
        profile.shadow.light_size_factor = 0.05f;
        profile.shadow.max_distance_factor = 2.5f;
        profile.shadow.max_distance_min = 2.0f;
        // Soft key camera-left/front. Full-scale IBL now contributes
        // substantial fill, so the direct rig is balanced lower to avoid
        // pushing skin highlights toward clipping.
        profile.lights.push_back(directional_light(
            -30.0f, 28.0f, glm::vec4(1.0f, 0.97f, 0.93f, 0.72f), true));
        // Low fill camera-right.
        profile.lights.push_back(directional_light(
            48.0f, 8.0f, glm::vec4(0.74f, 0.82f, 0.95f, 0.27f), false));
        // Rim/back.
        profile.lights.push_back(directional_light(
            158.0f, 35.0f, glm::vec4(0.86f, 0.92f, 1.0f, 0.42f), false));
        return profile;
    }

    // "other" / fallback: preserves the previous default rig, white
    // background, exposure 1.0, and no IBL.
    profile.clear_color = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
    profile.exposure = 1.0f;
    profile.ibl_profile.clear();
    profile.shadow = EnvironmentShadowProfile{};
    // Directions are the previous default rig expressed in camera basis:
    // key = to_camera - right*0.5 + up*0.6, fill = to_camera + right*0.7 +
    // up*0.1, rim = -to_camera + right*0.2 + up*0.5.
    profile.lights.push_back(directional_light(
        -26.565051f, 28.220512f, glm::vec4(0.95f, 0.93f, 0.90f, 1.0f), true));
    profile.lights.push_back(directional_light(
        34.992020f, 4.683394f, glm::vec4(0.32f, 0.34f, 0.38f, 1.0f), false));
    profile.lights.push_back(directional_light(
        168.690068f, 26.118267f, glm::vec4(0.55f, 0.58f, 0.65f, 1.0f), false));
    return profile;
}

void merge_environment_override(const Json::Value& value,
                                EnvironmentProfile& profile) {
    if (!value.isObject()) {
        return;
    }
    if (value.isMember("background")) {
        glm::vec4 color = profile.clear_color;
        if (read_vec4(value["background"], color)) {
            profile.clear_color = color;
            profile.clear_color.a = 1.0f;
        }
    }
    if (value.isMember("clear_color")) {
        glm::vec4 color = profile.clear_color;
        if (read_vec4(value["clear_color"], color)) {
            profile.clear_color = color;
            profile.clear_color.a = 1.0f;
        }
    }
    if (value.isMember("exposure") && is_finite_number(value["exposure"])) {
        const float exposure = value["exposure"].asFloat();
        if (exposure > 0.0f) {
            profile.exposure = exposure;
        }
    }
    if (value.isMember("ibl")) {
        const Json::Value& ibl = value["ibl"];
        if (ibl.isString()) {
            profile.ibl_profile = ibl.asString();
        } else if (ibl.isBool() && !ibl.asBool()) {
            profile.ibl_profile.clear();
        }
    } else if (value.isMember("ibl_profile") && value["ibl_profile"].isString()) {
        profile.ibl_profile = value["ibl_profile"].asString();
    }
    if (value.isMember("shadow")) {
        parse_shadow_override(value["shadow"], profile.shadow);
    }
    if (value.isMember("lights")) {
        parse_light_override(value["lights"], profile);
    }
}

glm::vec3 resolve_environment_light_direction(float azimuth_deg,
                                              float elevation_deg,
                                              const glm::vec3& to_camera,
                                              const glm::vec3& right,
                                              const glm::vec3& camera_up) {
    const float azimuth = glm::radians(azimuth_deg);
    const float elevation = glm::radians(elevation_deg);
    const float cos_elevation = std::cos(elevation);
    const glm::vec3 direction =
        to_camera * (cos_elevation * std::cos(azimuth)) +
        right * (cos_elevation * std::sin(azimuth)) +
        camera_up * std::sin(elevation);
    const float length = glm::length(direction);
    if (length <= 1e-6f) {
        return to_camera;
    }
    return direction / length;
}

void EnvironmentIblLibrary::load(const std::string& shader_root) {
    if (_loaded) {
        return;
    }
    _loaded = true;
    _profiles.clear();

    if (shader_root.empty()) {
        std::cerr << "warning: empty shader root; demo IBL disabled\n";
        return;
    }
    const std::filesystem::path manifest_path =
        std::filesystem::path(shader_root) / "shaders" / "environment" /
        "profiles.json";
    std::ifstream file(manifest_path, std::ios::binary);
    if (!file.is_open()) {
        std::cerr << "warning: environment profile manifest not found at "
                  << manifest_path.generic_string() << "; demo IBL disabled\n";
        return;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    const std::string content = buffer.str();
    if (content.empty()) {
        std::cerr << "warning: environment profile manifest is empty at "
                  << manifest_path.generic_string() << "; demo IBL disabled\n";
        return;
    }

    Json::Value root;
    std::string errors;
    Json::CharReaderBuilder builder;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    if (!reader->parse(content.data(), content.data() + content.size(),
                       &root, &errors)) {
        std::cerr << "warning: failed to parse environment profile manifest "
                  << manifest_path.generic_string() << ": " << errors
                  << "; demo IBL disabled\n";
        return;
    }
    if (!root.isObject()) {
        std::cerr << "warning: environment profile manifest root is not an "
                     "object; demo IBL disabled\n";
        return;
    }
    const Json::Value& dfg = root["dfg"];
    if (!dfg.isString() || dfg.asString().empty()) {
        std::cerr << "warning: environment profile manifest has no dfg path; "
                     "demo IBL disabled\n";
        return;
    }
    const std::string dfg_path = dfg.asString();
    const Json::Value& profiles = root["profiles"];
    if (!profiles.isObject()) {
        std::cerr << "warning: environment profile manifest has no profiles "
                     "object; demo IBL disabled\n";
        return;
    }

    for (const std::string& name : profiles.getMemberNames()) {
        const Json::Value& value = profiles[name];
        if (!value.isObject()) {
            continue;
        }
        EnvironmentIblProfile profile;
        profile.id = name;
        profile.dfg_path = dfg_path;

        const Json::Value& prefiltered = value["prefiltered"];
        if (!prefiltered.isArray() || prefiltered.empty()) {
            continue;
        }
        bool paths_ok = true;
        for (const Json::Value& path : prefiltered) {
            if (!path.isString() || path.asString().empty()) {
                paths_ok = false;
                break;
            }
            profile.prefiltered_paths.push_back(path.asString());
        }
        if (!paths_ok) {
            continue;
        }

        const Json::Value& sh_params = value["sh_params"];
        if (!sh_params.isArray() || sh_params.size() != 27u) {
            continue;
        }
        bool sh_ok = true;
        for (const Json::Value& scalar : sh_params) {
            if (!is_finite_number(scalar)) {
                sh_ok = false;
                break;
            }
            profile.sh_params.push_back(scalar.asFloat());
        }
        if (!sh_ok) {
            continue;
        }
        _profiles[name] = std::move(profile);
    }

    if (_profiles.empty()) {
        std::cerr << "warning: environment profile manifest contains no valid "
                     "profiles; demo IBL disabled\n";
    }
}

const EnvironmentIblProfile* EnvironmentIblLibrary::find(
    const std::string& id) const {
    if (id.empty()) {
        return nullptr;
    }
    const auto it = _profiles.find(id);
    if (it == _profiles.end()) {
        return nullptr;
    }
    return &it->second;
}

}  // namespace demo
