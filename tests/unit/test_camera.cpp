#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <scenegraph/components/camera.h>

using namespace zr::sg;

namespace {

void expect_mat_near(const glm::mat4& actual, const glm::mat4& expected,
                     float eps = 1e-5f) {
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            EXPECT_NEAR(actual[col][row], expected[col][row], eps)
                << "column " << col << " row " << row;
        }
    }
}

}  // namespace

TEST(CameraTest, PerspectiveParametersAreStored) {
    PerspectiveCamera camera(nullptr);
    camera.perspective(glm::radians(45.0f), 16.0f / 9.0f, 0.5f, 200.0f);

    EXPECT_NEAR(camera.get_fov(), glm::radians(45.0f), 1e-6f);
    EXPECT_NEAR(camera.get_aspect_ratio(), 16.0f / 9.0f, 1e-6f);
    EXPECT_NEAR(camera.get_near(), 0.5f, 1e-6f);
    EXPECT_NEAR(camera.get_far(), 200.0f, 1e-6f);
}

TEST(CameraTest, ProjectionMatchesGlmWithVulkanYFlip) {
    PerspectiveCamera camera(nullptr);
    const float fov = glm::radians(60.0f);
    const float aspect = 4.0f / 3.0f;
    camera.perspective(fov, aspect, 0.1f, 100.0f);

    glm::mat4 expected = glm::perspective(fov, aspect, 0.1f, 100.0f);
    expected[1][1] *= -1.0f;

    expect_mat_near(camera.get_projection(), expected);
}

TEST(CameraTest, ViewMatchesGlmLookAt) {
    PerspectiveCamera camera(nullptr);
    const glm::vec3 eye(0.0f, 0.0f, 3.0f);
    const glm::vec3 target(0.0f, 0.0f, 0.0f);
    const glm::vec3 up(0.0f, 1.0f, 0.0f);

    camera.look_at(eye, target, up);
    expect_mat_near(camera.get_view(), glm::lookAt(eye, target, up));

    EXPECT_NEAR(camera.get_pos().x, eye.x, 1e-6f);
    EXPECT_NEAR(camera.get_pos().y, eye.y, 1e-6f);
    EXPECT_NEAR(camera.get_pos().z, eye.z, 1e-6f);
}