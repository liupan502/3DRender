#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include <scenegraph/scene.h>
#include <scenegraph/node.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <utils/file_helper.h>
#include <utils/obj_loader.h>

using namespace zr;

namespace {

class ObjLoaderTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::string dir = ZR_TEST_ASSET_DIR;
        if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') {
            dir += '/';
        }
        utils::FileHelper::set_assert_base_dir(dir);
    }
};

}  // namespace

TEST_F(ObjLoaderTest, LoadsTriangleFixture) {
    utils::ObjLoader loader;
    auto scene = loader.create_scene("fixtures/obj/", "triangle.obj", "triangle.mtl");
    ASSERT_NE(scene, nullptr);

    std::shared_ptr<sg::Node> triangle;
    for (const auto& node : scene->get_nodes()) {
        if (node && node->get_name() == "triangle") {
            triangle = node;
        }
    }
    ASSERT_NE(triangle, nullptr);

    auto mesh = std::dynamic_pointer_cast<sg::DynamicMesh>(triangle->get_mesh());
    ASSERT_NE(mesh, nullptr);
    EXPECT_EQ(mesh->get_vertices().size(), 3u);
    EXPECT_EQ(mesh->get_triangles().size(), 1u);

    const auto attrs = mesh->get_vtx_attrs();
    ASSERT_EQ(attrs.size(), 1u);
    EXPECT_EQ(attrs[0].size(), 3u);

    EXPECT_NE(triangle->get_component<sg::Material>(), nullptr);
}