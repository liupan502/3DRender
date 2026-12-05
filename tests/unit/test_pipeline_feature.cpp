#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include <core/pipeline.h>
#include <rhi/rhi_definitions.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>

using namespace zr::core;
using SgVertexAttribute = zr::sg::VertexAttribute;
using RhiVertexAttribute = ::rhi::VertexAttribute;

namespace {

bool less(const PipelineFeature& lhs, const PipelineFeature& rhs) {
    PipelineFeature::PipelineFeatureComp comp;
    return comp(lhs, rhs);
}

bool ordered_strictly(const PipelineFeature& lhs, const PipelineFeature& rhs) {
    return less(lhs, rhs) != less(rhs, lhs);
}

bool contains_define(const std::vector<std::string>& defines,
                     const std::string& needle) {
    return std::any_of(defines.begin(), defines.end(),
                       [&](const std::string& define) {
                           return define.find(needle) != std::string::npos;
                       });
}

std::vector<std::vector<SgVertexAttribute>> default_attrs() {
    std::vector<std::vector<SgVertexAttribute>> attrs(1);
    attrs[0].emplace_back(20, 0, RhiVertexAttribute::Position);
    attrs[0].emplace_back(20, 12, RhiVertexAttribute::UV);
    return attrs;
}

}  // namespace

TEST(PipelineFeatureTest, LightInfoValuesAreUnique) {
    std::map<uint16_t, std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> seen;
    for (uint32_t d = 0; d <= kMaxDirectionalLights; ++d) {
        for (uint32_t p = 0; p <= kMaxPointLights; ++p) {
            for (uint32_t s = 0; s <= kMaxSpotLights; ++s) {
                for (uint32_t env = 0; env <= 1; ++env) {
                    LightInfo info{};
                    info.directional_light_count = d;
                    info.point_light_count = p;
                    info.spot_light_count = s;
                    info.environment_light_count = env;

                    const uint16_t value = info.get_val();
                    auto it = seen.find(value);
                    if (it == seen.end()) {
                        seen.emplace(value, std::make_tuple(d, p, s, env));
                    } else {
                        FAIL() << "LightInfo collision: value " << value
                               << " for d=" << d << " p=" << p << " s=" << s
                               << " env=" << env;
                    }
                }
            }
        }
    }
}

TEST(PipelineFeatureTest, VertexAttributeOrderingIsAsymmetric) {
    for (uint32_t s1 = 1; s1 <= 3; ++s1) {
        for (uint32_t s2 = 1; s2 <= 3; ++s2) {
            for (uint32_t o1 = 0; o1 <= 3; ++o1) {
                for (uint32_t o2 = 0; o2 <= 3; ++o2) {
                    SgVertexAttribute a(s1, o1, RhiVertexAttribute::Position);
                    SgVertexAttribute b(s2, o2, RhiVertexAttribute::Position);
                    EXPECT_FALSE((a < b) && (b < a))
                        << "a(stride=" << s1 << ",offset=" << o1
                        << ") b(stride=" << s2 << ",offset=" << o2 << ")";
                }
            }
        }
    }
}

TEST(PipelineFeatureTest, FeaturesAreStrictlyOrdered) {
    auto material = std::make_shared<zr::sg::Material>(nullptr);
    material->set_cull_mode(2);

    LightInfo light_a{};
    light_a.directional_light_count = 1;
    light_a.point_light_count = 2;

    LightInfo light_b{};
    light_b.directional_light_count = 2;
    light_b.point_light_count = 1;

    PipelineFeature f_a(light_a, material, default_attrs());
    PipelineFeature f_b(light_b, material, default_attrs());
    EXPECT_TRUE(ordered_strictly(f_a, f_b));

    PipelineFeature f_a_copy(light_a, material, default_attrs());
    EXPECT_FALSE(less(f_a, f_a_copy));
    EXPECT_FALSE(less(f_a_copy, f_a));

    auto material_cull_none = std::make_shared<zr::sg::Material>(nullptr);
    material_cull_none->set_cull_mode(0);
    PipelineFeature f_none(light_a, material_cull_none, default_attrs());
    EXPECT_TRUE(ordered_strictly(f_a, f_none));

    std::vector<std::vector<SgVertexAttribute>> attrs_no_uv(1);
    attrs_no_uv[0].emplace_back(12, 0, RhiVertexAttribute::Position);
    PipelineFeature f_no_uv(light_a, material, attrs_no_uv);
    EXPECT_TRUE(ordered_strictly(f_a, f_no_uv));

    PipelineFeature f_one_sample(light_a, material, default_attrs(),
                                 ::rhi::SampleCount::SC_COUNT_1, 1);
    PipelineFeature f_two_samples(light_a, material, default_attrs(),
                                  ::rhi::SampleCount::SC_COUNT_2, 1);
    EXPECT_TRUE(ordered_strictly(f_one_sample, f_two_samples));

    PipelineFeature f_one_attachment(light_a, material, default_attrs(),
                                     ::rhi::SampleCount::SC_COUNT_1, 1);
    PipelineFeature f_two_attachments(light_a, material, default_attrs(),
                                      ::rhi::SampleCount::SC_COUNT_1, 2);
    EXPECT_TRUE(ordered_strictly(f_one_attachment, f_two_attachments));
}

TEST(PipelineFeatureTest, GetValIsDeterministic) {
    auto material = std::make_shared<zr::sg::Material>(nullptr);
    LightInfo light{};
    light.directional_light_count = 1;

    PipelineFeature a(light, material, default_attrs());
    PipelineFeature b(light, material, default_attrs());
    EXPECT_EQ(a.get_val(), b.get_val());
}

TEST(PipelineFeatureTest, DefinesReflectFeatureState) {
    auto material = std::make_shared<zr::sg::Material>(nullptr);
    material->set_skin_enabled(true);
    material->set_color_enabled(true);
    material->set_environment_enabled(true);

    LightInfo light{};
    light.directional_light_count = 2;
    light.point_light_count = 3;
    light.spot_light_count = 1;
    light.environment_light_count = 1;

    PipelineFeature feature(light, material, default_attrs());
    const auto defines = feature.get_defines();

    ASSERT_FALSE(defines.empty());
    EXPECT_EQ(defines.front(), "#version 450\n");
    EXPECT_TRUE(contains_define(defines, "DIRECTIONAL_LIGHT_COUNT 2"));
    EXPECT_TRUE(contains_define(defines, "POINT_LIGHT_COUNT 3"));
    EXPECT_TRUE(contains_define(defines, "SPOT_LIGHT_COUNT 1"));
    EXPECT_TRUE(contains_define(defines, "SKINNING"));
    EXPECT_TRUE(contains_define(defines, "ENVIRONMENT_LIGHT"));
    EXPECT_TRUE(contains_define(defines, "VERTEX_COLOR"));
}