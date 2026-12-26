#pragma once

#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "scene_environment.h"

namespace demo {

struct CameraPreset {
    bool enabled{false};
    glm::vec3 target{0.0f, 0.0f, 0.0f};
    float yaw_deg{35.0f};
    float pitch_deg{15.0f};
    float radius{0.0f};
    float fov_deg{45.0f};
};

struct LightPreset {
    std::string type{"directional"};
    glm::vec3 direction{-0.4f, -0.8f, -0.4f};
    glm::vec3 position{0.0f};
    glm::vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    float range{20.0f};
    float outer_deg{30.0f};
    float inner_deg{16.0f};
    bool cast_shadow{false};
    uint32_t cascade_count{4};
    float max_distance{0.0f};
    float softness{1.0f};
    float light_size{0.0f};
};

struct SceneEntry {
    std::string category;
    std::string id;
    std::string display_name;
    std::string model_path;
    bool disabled{false};
    std::string disabled_reason;
    CameraPreset camera;
    std::vector<LightPreset> lights;
    int animation_index{0};
    float animation_time{0.0f};
    float shadow_max_distance{0.0f};
    EnvironmentProfile environment;
};

struct CatalogOptions {
    std::string scene_root;
    std::string manifest_path;
};

class SceneCatalog {
public:
    static std::vector<SceneEntry> load(const CatalogOptions& options);
};

}  // namespace demo
