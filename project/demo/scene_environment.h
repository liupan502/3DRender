#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

namespace Json {
class Value;
}

namespace demo {

/// Camera-relative directional light definition. Azimuth 0 points from the
/// scene toward the camera, positive azimuth turns toward screen right, and
/// positive elevation points up along the camera's up axis. The resulting
/// direction is the direction from the surface toward the light (NoL basis).
struct EnvironmentLightDef {
    std::string type{"directional"};
    bool camera_relative{true};
    float azimuth_deg{0.0f};
    float elevation_deg{45.0f};
    glm::vec3 direction{-0.4f, -0.8f, -0.4f};
    glm::vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    bool cast_shadow{false};
    uint32_t cascade_count{0};
    float max_distance{0.0f};
    float softness{0.0f};
    float light_size{0.0f};
};

struct EnvironmentShadowProfile {
    bool pcss{false};
    uint32_t cascade_count{4};
    float softness{1.0f};
    float light_size_factor{0.02f};
    float max_distance_factor{6.0f};
    float max_distance_min{5.0f};
    float max_distance_max{500.0f};
};

struct EnvironmentProfile {
    std::string category{"other"};
    glm::vec4 clear_color{1.0f, 1.0f, 1.0f, 1.0f};
    float exposure{1.0f};
    EnvironmentShadowProfile shadow;
    /// IBL profile id from shaders/environment/profiles.json; empty disables IBL.
    std::string ibl_profile;
    std::vector<EnvironmentLightDef> lights;
};

EnvironmentProfile builtin_environment_profile(const std::string& category);

/// Apply a partial manifest override (background/exposure/ibl/shadow/lights)
/// to an existing profile. Unknown or malformed fields are ignored.
void merge_environment_override(const Json::Value& value,
                                EnvironmentProfile& profile);

glm::vec3 resolve_environment_light_direction(float azimuth_deg,
                                              float elevation_deg,
                                              const glm::vec3& to_camera,
                                              const glm::vec3& right,
                                              const glm::vec3& camera_up);

struct EnvironmentIblProfile {
    std::string id;
    std::vector<float> sh_params;
    std::vector<std::string> prefiltered_paths;
    std::string dfg_path;
};

/// Parsed cache of shaders/environment/profiles.json. Paths are VFS-relative
/// to shader_root and are passed directly to EnvironmentLight::set_params.
class EnvironmentIblLibrary {
public:
    void load(const std::string& shader_root);
    const EnvironmentIblProfile* find(const std::string& id) const;
    bool is_loaded() const { return _loaded; }

private:
    bool _loaded{false};
    std::unordered_map<std::string, EnvironmentIblProfile> _profiles;
};

}  // namespace demo
