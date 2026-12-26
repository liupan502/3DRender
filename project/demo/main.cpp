#include "scene_catalog.h"
#include "scene_viewer.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cctype>
#include <iostream>
#include <string>
#include <vector>

#ifndef ZR_DEMO_SOURCE_DIR
#define ZR_DEMO_SOURCE_DIR "."
#endif

#ifndef ZR_DEMO_SHADER_ROOT
#define ZR_DEMO_SHADER_ROOT "C:/Users/ASUS/Documents/asserts"
#endif

namespace {

struct Options {
    std::string scene_root{"D:/3DRenderAssets/scenes"};
    std::string shader_root{ZR_DEMO_SHADER_ROOT};
    std::string manifest_path{std::string(ZR_DEMO_SOURCE_DIR) + "/scenes.json"};
    std::string initial_scene;
    bool list{false};
    bool include_disabled{false};
};

void print_usage() {
    std::cout
        << "Usage: zr_demo [options]\n"
        << "  --scene-root <dir>     Scene asset root (default: D:/3DRenderAssets/scenes)\n"
        << "  --shader-root <dir>    Engine asset root containing shaders/ (default: repo code/)\n"
        << "  --manifest <file>      Optional scene manifest (default: project/demo/scenes.json)\n"
        << "  --scene <id|path>      Initial scene id, model path, or display name\n"
        << "  --list                 List catalog entries and exit\n"
        << "  --include-disabled     Include disabled catalog entries\n"
        << "  --help                 Show this help\n";
}

bool parse_options(int argc, char** argv, Options& options) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto require_value = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::cerr << "missing value for " << name << "\n";
                return nullptr;
            }
            return argv[++i];
        };
        if (arg == "--scene-root") {
            const char* value = require_value("--scene-root");
            if (!value) return false;
            options.scene_root = value;
        } else if (arg == "--shader-root") {
            const char* value = require_value("--shader-root");
            if (!value) return false;
            options.shader_root = value;
        } else if (arg == "--manifest") {
            const char* value = require_value("--manifest");
            if (!value) return false;
            options.manifest_path = value;
        } else if (arg == "--scene") {
            const char* value = require_value("--scene");
            if (!value) return false;
            options.initial_scene = value;
        } else if (arg == "--list") {
            options.list = true;
        } else if (arg == "--include-disabled") {
            options.include_disabled = true;
        } else if (arg == "--help" || arg == "-h") {
            print_usage();
            return false;
        } else {
            std::cerr << "unknown option: " << arg << "\n";
            print_usage();
            return false;
        }
    }
    return true;
}

void print_catalog(const std::vector<demo::SceneEntry>& entries) {
    int playable = 0;
    for (const auto& entry : entries) {
        if (!entry.disabled) {
            ++playable;
        }
    }
    std::cout << "catalog: " << entries.size() << " entries, "
              << playable << " playable\n";
    for (const auto& entry : entries) {
        std::cout << "[" << entry.category << "] " << entry.id
                  << "  | name=" << entry.display_name;
        if (entry.disabled) {
            std::cout << "  | DISABLED: " << entry.disabled_reason;
        } else {
            std::cout << "  | OK";
        }
        std::cout << "\n";
    }
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    if (!parse_options(argc, argv, options)) {
        return 1;
    }

    demo::CatalogOptions catalog_options;
    catalog_options.scene_root = options.scene_root;
    catalog_options.manifest_path = options.manifest_path;
    const std::vector<demo::SceneEntry> catalog =
        demo::SceneCatalog::load(catalog_options);

    if (options.list) {
        print_catalog(catalog);
        return catalog.empty() ? 1 : 0;
    }

    if (catalog.empty()) {
        std::cerr << "no scenes found under " << options.scene_root << "\n";
        return 1;
    }

    if (!glfwInit()) {
        std::cerr << "glfwInit failed\n";
        return 2;
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);

    GLFWwindow* window = glfwCreateWindow(
        1280, 720, "zr_demo", nullptr, nullptr);
    if (!window) {
        std::cerr << "glfwCreateWindow failed\n";
        glfwTerminate();
        return 2;
    }

    int result = 0;
    {
        demo::SceneViewer viewer;
        if (!viewer.init(window, options.shader_root, catalog,
                         options.initial_scene, options.include_disabled)) {
            result = 3;
        } else {
            result = viewer.run();
        }
    }

    glfwDestroyWindow(window);
    glfwTerminate();
    return result;
}
