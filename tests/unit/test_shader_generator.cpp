#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include <core/pipeline.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <utils/shader_generator.h>

using namespace zr::core;

namespace {

std::vector<std::vector<zr::sg::VertexAttribute>> attrs() {
    std::vector<std::vector<zr::sg::VertexAttribute>> result(1);
    result[0].emplace_back(20, 0, rhi::VertexAttribute::Position);
    return result;
}

}  // namespace

TEST(ShaderGeneratorTest, VariantKeyMatchesPythonFormat) {
    auto material = std::make_shared<zr::sg::Material>(nullptr);
    LightInfo light{};
    light.directional_light_count = 1;
    light.point_light_count = 2;

    PipelineFeature feature(light, material, attrs());
    EXPECT_EQ(zr::utils::ShaderGenerator::compute_variant_key(feature),
              "d1_p2_s0_sk0_env0_vc0");
}

TEST(ShaderGeneratorTest, VariantKeyIncludesMaterialFlags) {
    auto material = std::make_shared<zr::sg::Material>(nullptr);
    material->set_skin_enabled(true);
    material->set_color_enabled(true);
    material->set_environment_enabled(true);

    LightInfo light{};
    light.directional_light_count = 1;
    light.point_light_count = 1;
    light.spot_light_count = 1;
    light.environment_light_count = 1;

    PipelineFeature feature(light, material, attrs());
    EXPECT_EQ(zr::utils::ShaderGenerator::compute_variant_key(feature),
              "d1_p1_s1_sk1_env1_vc1");
}

TEST(ShaderGeneratorTest, VariantPathUsesShaderNameAndKey) {
    auto material = std::make_shared<zr::sg::Material>(nullptr);
    LightInfo light{};
    light.directional_light_count = 1;

    PipelineFeature feature(light, material, attrs());
    EXPECT_EQ(zr::utils::ShaderGenerator::get_shader_path("textured.vert", feature),
              "shaders/spv/textured.vert.d1_p0_s0_sk0_env0_vc0.spv");
    EXPECT_EQ(zr::utils::ShaderGenerator::get_shader_path("textured.frag", feature),
              "shaders/spv/textured.frag.d1_p0_s0_sk0_env0_vc0.spv");
}

TEST(ShaderGeneratorTest, SimplePathHasNoVariantKey) {
    EXPECT_EQ(zr::utils::ShaderGenerator::get_simple_shader_path("quad.vert"),
              "shaders/spv/quad.vert.spv");
}