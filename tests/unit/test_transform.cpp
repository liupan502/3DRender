#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <memory>

#include <scenegraph/node.h>
#include <scenegraph/components/transform.h>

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

glm::vec3 transformed_point(const glm::mat4& m, const glm::vec3& p) {
    glm::vec4 out = m * glm::vec4(p, 1.0f);
    return glm::vec3(out);
}

}  // namespace

TEST(TransformTest, DefaultIsIdentity) {
    Node node("node");
    auto transform = node.get_component<Transform>();
    ASSERT_NE(transform, nullptr);

    EXPECT_NEAR(transform->get_translation().x, 0.0f, 1e-6f);
    EXPECT_NEAR(transform->get_translation().y, 0.0f, 1e-6f);
    EXPECT_NEAR(transform->get_translation().z, 0.0f, 1e-6f);

    expect_mat_near(transform->get_matrix(), glm::mat4(1.0f));
    expect_mat_near(transform->get_world_matrix(), glm::mat4(1.0f));
}

TEST(TransformTest, LocalMatrixComposesTranslationRotationScale) {
    Node node("node");
    auto transform = node.get_component<Transform>();

    const glm::vec3 translation(1.0f, 2.0f, 3.0f);
    const glm::vec3 scale(2.0f, 3.0f, 4.0f);
    const glm::quat rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0, 0, 1));
    transform->set_translation(translation);
    transform->set_scale(scale);
    transform->set_rotation(rotation);

    const glm::mat4 expected =
        glm::translate(glm::mat4(1.0f), translation) *
        glm::mat4_cast(rotation) *
        glm::scale(glm::mat4(1.0f), scale);

    expect_mat_near(transform->get_matrix(), expected);
}

TEST(TransformTest, ChildWorldMatrixIncludesParentTransform) {
    auto parent = std::make_shared<Node>("parent");
    parent->get_component<Transform>()->set_translation(glm::vec3(10.0f, 0.0f, 0.0f));

    auto child = parent->add_child("child");
    child->get_component<Transform>()->set_translation(glm::vec3(0.0f, 5.0f, 0.0f));

    const glm::vec3 origin =
        transformed_point(child->get_component<Transform>()->get_world_matrix(),
                          glm::vec3(0.0f));
    EXPECT_NEAR(origin.x, 10.0f, 1e-5f);
    EXPECT_NEAR(origin.y, 5.0f, 1e-5f);
    EXPECT_NEAR(origin.z, 0.0f, 1e-5f);
}

TEST(TransformTest, ParentChangeInvalidatesDescendantWorldMatrix) {
    auto parent = std::make_shared<Node>("parent");
    auto child = parent->add_child("child");
    auto grand_child = child->add_child("grand_child");
    grand_child->get_component<Transform>()->set_translation(glm::vec3(1.0f, 0.0f, 0.0f));

    auto world = grand_child->get_component<Transform>()->get_world_matrix();
    EXPECT_NEAR(transformed_point(world, glm::vec3(0.0f)).x, 1.0f, 1e-5f);

    parent->get_component<Transform>()->set_translation(glm::vec3(100.0f, 0.0f, 0.0f));

    world = grand_child->get_component<Transform>()->get_world_matrix();
    EXPECT_NEAR(transformed_point(world, glm::vec3(0.0f)).x, 101.0f, 1e-5f);
}

TEST(TransformTest, RootJointDoesNotDereferenceNullParent) {
    auto joint = std::make_shared<Node>("joint");
    joint->set_is_joint(true);
    auto transform = joint->get_component<Transform>();
    transform->set_translation(glm::vec3(1.0f, 2.0f, 3.0f));

    glm::mat4 world;
    EXPECT_NO_FATAL_FAILURE(world = transform->get_world_matrix());
    EXPECT_NEAR(transformed_point(world, glm::vec3(0.0f)).x, 1.0f, 1e-5f);
    EXPECT_NEAR(transformed_point(world, glm::vec3(0.0f)).y, 2.0f, 1e-5f);
    EXPECT_NEAR(transformed_point(world, glm::vec3(0.0f)).z, 3.0f, 1e-5f);
}