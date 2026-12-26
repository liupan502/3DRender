#pragma once

#include "scene_catalog.h"

#include <memory>
#include <string>
#include <vector>

struct GLFWwindow;

namespace demo {

class SceneViewer {
public:
    SceneViewer();
    ~SceneViewer();
    SceneViewer(const SceneViewer&) = delete;
    SceneViewer& operator=(const SceneViewer&) = delete;

    bool init(GLFWwindow* window,
              const std::string& shader_root,
              const std::vector<SceneEntry>& catalog,
              const std::string& initial_scene,
              bool include_disabled);
    int run();

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

}  // namespace demo
