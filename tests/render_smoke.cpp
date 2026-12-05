#include <multipass_renderer.h>
#include <engine/view.h>
#include <scenegraph/scene.h>
#include <scenegraph/node.h>
#include <scenegraph/components/camera.h>
#include <scenegraph/components/texture.h>
#include <scenegraph/geometry/rect_node.h>
#include <utils/file_helper.h>

#include <GLFW/glfw3.h>

#include <cmath>
#include <iostream>
#include <memory>
#include <string>

#ifndef ZR_TEST_ASSET_DIR
#error "ZR_TEST_ASSET_DIR must be defined by the build system"
#endif

namespace {

std::string test_asset_dir() {
    std::string dir = ZR_TEST_ASSET_DIR;
    if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') {
        dir += '/';
    }
    return dir;
}

}  // namespace

int main() {
    if (!glfwInit()) {
        std::cerr << "glfwInit failed\n";
        return 2;
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);

    constexpr int width = 640;
    constexpr int height = 480;
    GLFWwindow* window = glfwCreateWindow(width, height, "zr_render_smoke", nullptr, nullptr);
    if (!window) {
        std::cerr << "glfwCreateWindow failed\n";
        glfwTerminate();
        return 2;
    }

    zr::utils::FileHelper::set_assert_base_dir(test_asset_dir());

    int result = 0;
    {
        zr::MultiPassRenderer renderer;
        if (!renderer.init(window, rhi::SampleCount::SC_COUNT_1)) {
            std::cerr << "MultiPassRenderer::init failed\n";
            result = 3;
        } else {
            renderer.set_viewport(0, 0, width, height);

            auto scene = std::make_shared<zr::sg::Scene>();

            auto camera_node = scene->add_node("camera");
            auto camera = camera_node->add_component<zr::sg::PerspectiveCamera>();
            camera->perspective(glm::radians(60.0f), width / static_cast<float>(height),
                                0.1f, 100.0f);
            camera->look_at(glm::vec3(0.0f, 0.0f, 3.0f),
                            glm::vec3(0.0f, 0.0f, 0.0f),
                            glm::vec3(0.0f, 1.0f, 0.0f));
            scene->set_active_camera(camera);

            auto texture = std::make_shared<zr::sg::SingleLayerTexture>(
                "images/environment/prefiltered_1.png");
            auto rect = std::make_shared<zr::sg::RectNode>("smoke_rect", 2.0f, 2.0f, texture);
            scene->add_node(rect);

            auto view = std::make_shared<zr::engine::View>();
            view->set_scene(scene);
            view->set_camera(camera);
            view->set_viewport(0, 0, width, height);

            constexpr int frame_count = 3;
            for (int i = 0; i < frame_count; ++i) {
                renderer.render_scene(view);
            }
            renderer.wait_idle();
        }
    }

    glfwDestroyWindow(window);
    glfwTerminate();

    if (result == 0) {
        std::cout << "render_smoke passed\n";
    }
    return result;
}