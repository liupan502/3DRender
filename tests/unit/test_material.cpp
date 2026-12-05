#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <set>
#include <string>

#include <core/material_package.h>
#include <scenegraph/components/material.h>
#include <utils/file_helper.h>

using namespace zr::sg;

namespace {

class MaterialTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::string dir = ZR_TEST_ASSET_DIR;
        if (!dir.empty() && dir.back() != '/' && dir.back() != '\\') {
            dir += '/';
        }
        zr::utils::FileHelper::set_assert_base_dir(dir);
    }
};

MaterialParam make_param(const std::string& name, MaterialParamType type,
                         uint32_t offset, uint32_t size) {
    MaterialParam param;
    param.name = name;
    param.type = type;
    param.offset = offset;
    param.size = size;
    return param;
}

}  // namespace

TEST_F(MaterialTest, AbilityBitPackingIsCollisionFree) {
    std::set<uint32_t> seen;
    for (uint32_t mask = 0; mask < (1u << 11); ++mask) {
        for (uint32_t cull = 0; cull <= 3; ++cull) {
            for (uint32_t depth = 0; depth <= 1; ++depth) {
                Material::MaterialAbility ability;
                ability.reset();
                ability.enable_blend = (mask >> 0) & 1u;
                ability.enable_texture = (mask >> 1) & 1u;
                ability.enable_color = (mask >> 2) & 1u;
                ability.enable_shadow = (mask >> 3) & 1u;
                ability.enable_light = (mask >> 4) & 1u;
                ability.enable_normal_map = (mask >> 5) & 1u;
                ability.enable_specular = (mask >> 6) & 1u;
                ability.enable_skin = (mask >> 7) & 1u;
                ability.enable_pbr = (mask >> 8) & 1u;
                ability.enable_environment = (mask >> 9) & 1u;
                ability.enable_transparent = (mask >> 10) & 1u;
                ability.cull_mode = cull;
                ability.enable_depth = depth;

                const uint32_t value = ability.get_val();
                ASSERT_TRUE(seen.insert(value).second)
                    << "duplicate ability value " << value << " for mask " << mask
                    << " cull " << cull << " depth " << depth;
            }
        }
    }
}

TEST_F(MaterialTest, DefaultMaterialUsesBuiltinCustomShader) {
    Material material(nullptr);

    ASSERT_TRUE(material.is_custom());
    ASSERT_TRUE(material.is_builtin());
    EXPECT_TRUE(material.get_light_enabled());

    const auto& desc = material.get_shader_desc();
    EXPECT_EQ(desc.shader_key, "builtin_lit");
    EXPECT_EQ(desc.shader_package, zr::core::kDefaultMaterialPackage);
    EXPECT_EQ(desc.param_block_size, 0u);

    material.set_light_enabled(false);
    EXPECT_EQ(material.get_shader_desc().shader_key, "builtin_unlit");
    EXPECT_EQ(material.get_shader_desc().shader_package,
              zr::core::kDefaultMaterialPackage);
    EXPECT_FALSE(material.get_shader_desc().lit);
}

TEST_F(MaterialTest, UserShaderClearsBuiltinFlag) {
    Material material(nullptr);
    material.set_custom_shader("v.vert", "f.frag", "user_key", "user_package");

    EXPECT_TRUE(material.is_custom());
    EXPECT_FALSE(material.is_builtin());
    EXPECT_EQ(material.get_shader_desc().shader_key, "user_key");
}

TEST_F(MaterialTest, SettersRoundTrip) {
    Material material(nullptr);

    material.set_cull_mode(2);
    EXPECT_EQ(material.get_cull_mode(), 2);

    material.set_light_enabled(false);
    EXPECT_FALSE(material.get_light_enabled());

    material.set_skin_enabled(true);
    EXPECT_TRUE(material.get_skin_enabled());

    material.set_color_enabled(true);
    EXPECT_TRUE(material.get_color_enabled());

    material.set_blend_enabled(false);
    EXPECT_FALSE(material.get_blend_enabled());

    material.set_depth_enabled(false);
    EXPECT_FALSE(material.get_depth_enabled());

    material.set_transparent_enabled(true);
    EXPECT_TRUE(material.get_transparent_enabled());

    material.set_environment_enabled(true);
    EXPECT_TRUE(material.get_environment_enabled());

    material.set_base_color_factor(glm::vec4(0.5f, 0.6f, 0.7f, 1.0f));
    EXPECT_NEAR(material.get_base_color_factor().x, 0.5f, 1e-6f);
    EXPECT_NEAR(material.get_base_color_factor().w, 1.0f, 1e-6f);
}

TEST_F(MaterialTest, LoadsCompiledShaderPackageVariants) {
    auto package = zr::core::MaterialPackage::load(
        zr::core::kDefaultMaterialPackage);
    ASSERT_NE(package, nullptr);
    ASSERT_TRUE(package->valid());
    ASSERT_EQ(package->materials()["materials"].size(), 4u);

    const auto* shader = package->get_shader("builtin_lit");
    ASSERT_NE(shader, nullptr);
    EXPECT_TRUE(shader->lit());
    EXPECT_EQ(shader->param_block_size(), 0u);

    zr::core::MaterialShaderVariantView variant;
    ASSERT_TRUE(shader->get_variant("lit1_sk0_env0_vc0", variant));
    EXPECT_NE(variant.vert, nullptr);
    EXPECT_GT(variant.vert_size, 0u);
    EXPECT_NE(variant.frag, nullptr);
    EXPECT_GT(variant.frag_size, 0u);

    // Lit materials always contain both env variants.
    EXPECT_TRUE(shader->get_variant("lit1_sk0_env1_vc0", variant));
    EXPECT_FALSE(shader->get_variant("does_not_exist", variant));

    const auto* unlit = package->get_shader("builtin_unlit");
    ASSERT_NE(unlit, nullptr);
    EXPECT_FALSE(unlit->lit());
    EXPECT_TRUE(unlit->get_variant("lit0_sk0_env0_vc0", variant));
    EXPECT_FALSE(unlit->get_variant("lit0_sk0_env1_vc0", variant));
}

TEST_F(MaterialTest, SourceMaterialsSharePackageShaders) {
    auto package = zr::core::MaterialPackage::load(
        zr::core::kDefaultMaterialPackage);
    ASSERT_NE(package, nullptr);
    ASSERT_TRUE(package->valid());

    // builtin_lit and builtin_unlit share the same source but differ by lit,
    // so they must have separate entries; identical source+lit would share.
    const auto* shader = package->get_shader("builtin_lit");
    ASSERT_NE(shader, nullptr);
    EXPECT_GT(shader->source_hash(), 0u);
}

TEST_F(MaterialTest, CustomLayoutHashIsDeterministicAndSensitive) {
    Material material(nullptr);
    material.set_custom_shader("v.vert", "f.frag", "key", "dir");
    const uint64_t initial = material.get_shader_desc().layout_hash;

    material.set_custom_layout(
        {make_param("tint", MaterialParamType::Vec4, 0, 16)}, 16);
    const uint64_t with_param = material.get_shader_desc().layout_hash;
    EXPECT_NE(initial, with_param);

    // Re-applying the same layout must produce the same hash.
    material.set_custom_layout(
        {make_param("tint", MaterialParamType::Vec4, 0, 16)}, 16);
    EXPECT_EQ(with_param, material.get_shader_desc().layout_hash);

    material.set_custom_texture("albedo", 21, nullptr);
    const uint64_t with_texture = material.get_shader_desc().layout_hash;
    EXPECT_NE(with_param, with_texture);
}

TEST_F(MaterialTest, CustomTextureBindingIsValidated) {
    Material material(nullptr);
    const size_t before = material.get_custom_textures().size();

    material.set_custom_texture("invalid", 5, nullptr);
    EXPECT_EQ(material.get_custom_textures().size(), before);

    material.set_custom_texture("valid", 21, nullptr);
    EXPECT_EQ(material.get_custom_textures().size(), before + 1);
}

TEST_F(MaterialTest, CustomParamDataIsPackedAtOffsets) {
    Material material(nullptr);
    auto float_param = make_param("scale", MaterialParamType::Float, 0, 4);
    float_param.values[0] = 1.5f;
    auto vec2_param = make_param("offset", MaterialParamType::Vec2, 4, 8);
    vec2_param.values[0] = 2.0f;
    vec2_param.values[1] = 3.0f;

    material.set_custom_layout({float_param, vec2_param}, 16);
    const std::vector<uint8_t> data = material.get_custom_param_data();
    ASSERT_EQ(data.size(), 16u);

    float scale = 0.0f;
    std::memcpy(&scale, data.data(), sizeof(float));
    EXPECT_FLOAT_EQ(scale, 1.5f);

    float offset[2] = {0.0f, 0.0f};
    std::memcpy(offset, data.data() + 4, sizeof(float) * 2);
    EXPECT_FLOAT_EQ(offset[0], 2.0f);
    EXPECT_FLOAT_EQ(offset[1], 3.0f);
}

TEST_F(MaterialTest, JsonRoundTripPreservesValues) {
    Material source(nullptr);
    Material::PbrParams pbr;
    pbr.metallic = 0.25f;
    pbr.roughness = 0.75f;
    pbr.ior = 1.3f;
    pbr.clear_coat = 0.2f;
    pbr.clear_coat_roughness = 0.4f;
    source.set_pbr_params(pbr);
    source.set_transparent_enabled(true);
    source.set_environment_enabled(true);
    source.set_base_color_factor(glm::vec4(0.1f, 0.2f, 0.3f, 0.4f));
    source.set_emissive_color(glm::vec4(0.5f, 0.6f, 0.7f, 0.8f));
    source.set_custom_shader("v.vert", "f.frag", "key", "dir");
    source.set_custom_layout(
        {make_param("tint", MaterialParamType::Vec3, 0, 12)}, 16);

    Json::Value json = source.tojson();

    Material target(nullptr);
    target.loadjson(json);

    Material::PbrParams restored = target.get_pbr_params();
    EXPECT_FLOAT_EQ(restored.metallic, 0.25f);
    EXPECT_FLOAT_EQ(restored.roughness, 0.75f);
    EXPECT_FLOAT_EQ(restored.ior, 1.3f);
    EXPECT_FLOAT_EQ(restored.clear_coat, 0.2f);
    EXPECT_FLOAT_EQ(restored.clear_coat_roughness, 0.4f);
    EXPECT_TRUE(target.get_transparent_enabled());
    EXPECT_TRUE(target.get_environment_enabled());
    EXPECT_NEAR(target.get_base_color_factor().z, 0.3f, 1e-6f);
    EXPECT_NEAR(target.get_emissive_color().w, 0.8f, 1e-6f);

    ASSERT_TRUE(target.is_custom());
    const auto& desc = target.get_shader_desc();
    ASSERT_EQ(desc.params.size(), 1u);
    EXPECT_EQ(desc.params[0].name, "tint");
    EXPECT_EQ(desc.params[0].type, MaterialParamType::Vec3);
    EXPECT_EQ(desc.params[0].offset, 0u);
    EXPECT_EQ(desc.params[0].size, 12u);
}

TEST_F(MaterialTest, LoadsMaterialFixtureAndShaderLayout) {
    Material material(nullptr);
    ASSERT_TRUE(material.load("fixtures/materials/custom_fixture.mat"));
    ASSERT_TRUE(material.is_custom());

    const auto& desc = material.get_shader_desc();
    EXPECT_EQ(desc.shader_key, "custom_fixture");
    // The value comes from the compiled .zmat parameter table, not the .mat file.
    EXPECT_EQ(desc.param_block_size, 32u);
    ASSERT_EQ(desc.params.size(), 3u);

    bool found_tint = false;
    bool found_metallic = false;
    bool found_roughness = false;
    for (const auto& param : desc.params) {
        if (param.name == "tint") {
            found_tint = true;
            EXPECT_EQ(param.type, MaterialParamType::Vec3);
            EXPECT_EQ(param.offset, 0u);
            EXPECT_EQ(param.size, 12u);
            EXPECT_NEAR(param.values[0], 1.0f, 1e-6f);
            EXPECT_NEAR(param.values[1], 0.5f, 1e-6f);
        } else if (param.name == "metallic_scale") {
            found_metallic = true;
            EXPECT_EQ(param.type, MaterialParamType::Float);
            EXPECT_EQ(param.offset, 12u);
            EXPECT_EQ(param.size, 4u);
            EXPECT_NEAR(param.values[0], 2.0f, 1e-6f);
        } else if (param.name == "roughness_scale") {
            found_roughness = true;
            EXPECT_EQ(param.type, MaterialParamType::Float);
            EXPECT_EQ(param.offset, 16u);
            EXPECT_EQ(param.size, 4u);
            EXPECT_NEAR(param.values[0], 0.5f, 1e-6f);
        }
    }
    EXPECT_TRUE(found_tint);
    EXPECT_TRUE(found_metallic);
    EXPECT_TRUE(found_roughness);

    EXPECT_TRUE(material.get_transparent_enabled());
    EXPECT_TRUE(material.get_environment_enabled());

    const auto pbr = material.get_pbr_params();
    EXPECT_NEAR(pbr.metallic, 0.1f, 1e-6f);
    EXPECT_NEAR(pbr.roughness, 0.8f, 1e-6f);
    EXPECT_NEAR(pbr.ior, 1.4f, 1e-6f);
    EXPECT_NEAR(pbr.clear_coat, 0.0f, 1e-6f);
    EXPECT_NEAR(pbr.clear_coat_roughness, 0.5f, 1e-6f);
}