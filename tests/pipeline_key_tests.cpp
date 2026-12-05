#include <core/pipeline.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>

#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

namespace {

int g_failures = 0;

#define EXPECT_TRUE(expr)                                                      \
    do {                                                                       \
        if (!(expr)) {                                                         \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << "  "        \
                      << #expr << "\n";                                        \
            ++g_failures;                                                      \
        }                                                                      \
    } while (false)

#define EXPECT_FALSE(expr) EXPECT_TRUE(!(expr))

bool less(const zr::core::PipelineFeature& lhs,
          const zr::core::PipelineFeature& rhs) {
    zr::core::PipelineFeature::PipelineFeatureComp comp;
    return comp(lhs, rhs);
}

bool ordered_strictly(const zr::core::PipelineFeature& lhs,
                      const zr::core::PipelineFeature& rhs) {
    const bool lt = less(lhs, rhs);
    const bool gt = less(rhs, lhs);
    return lt != gt;
}

void test_light_info_uniqueness() {
    std::map<uint16_t, std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> seen;
    for (uint32_t d = 0; d <= zr::core::kMaxDirectionalLights; ++d) {
        for (uint32_t p = 0; p <= zr::core::kMaxPointLights; ++p) {
            for (uint32_t s = 0; s <= zr::core::kMaxSpotLights; ++s) {
                for (uint32_t env = 0; env <= 1; ++env) {
                    zr::core::LightInfo info{};
                    info.directional_light_count = d;
                    info.point_light_count = p;
                    info.spot_light_count = s;
                    info.environment_light_count = env;

                    const uint16_t val = info.get_val();
                    auto it = seen.find(val);
                    if (it != seen.end()) {
                        std::cerr << "FAIL LightInfo collision: value " << val
                                  << " for d=" << d << " p=" << p << " s=" << s
                                  << " env=" << env << " and d="
                                  << std::get<0>(it->second) << " p="
                                  << std::get<1>(it->second) << " s="
                                  << std::get<2>(it->second) << " env="
                                  << std::get<3>(it->second) << "\n";
                        ++g_failures;
                    } else {
                        seen.emplace(val, std::make_tuple(d, p, s, env));
                    }
                }
            }
        }
    }
}

void test_vertex_attribute_ordering() {
    using SgVertexAttribute = zr::sg::VertexAttribute;
    using RhiVertexAttribute = ::rhi::VertexAttribute;

    for (uint32_t s1 = 1; s1 <= 3; ++s1) {
        for (uint32_t s2 = 1; s2 <= 3; ++s2) {
            for (uint32_t o1 = 0; o1 <= 3; ++o1) {
                for (uint32_t o2 = 0; o2 <= 3; ++o2) {
                    SgVertexAttribute a(s1, o1, RhiVertexAttribute::Position);
                    SgVertexAttribute b(s2, o2, RhiVertexAttribute::Position);
                    const bool ab = a < b;
                    const bool ba = b < a;
                    if (ab && ba) {
                        std::cerr << "FAIL VertexAttribute asymmetry:"
                                  << " a(stride=" << s1 << ",offset=" << o1
                                  << ") b(stride=" << s2 << ",offset=" << o2
                                  << ")\n";
                        ++g_failures;
                    }
                }
            }
        }
    }
}

void test_pipeline_feature_ordering() {
    using zr::core::LightInfo;
    using zr::core::PipelineFeature;
    using zr::sg::Material;
    using SgVertexAttribute = zr::sg::VertexAttribute;
    using RhiVertexAttribute = ::rhi::VertexAttribute;

    std::vector<std::vector<SgVertexAttribute>> attrs;
    attrs.emplace_back();
    attrs[0].emplace_back(20, 0, RhiVertexAttribute::Position);
    attrs[0].emplace_back(20, 12, RhiVertexAttribute::UV);

    auto material = std::make_shared<Material>(nullptr);
    material->set_cull_mode(2);

    LightInfo light_a{};
    light_a.directional_light_count = 1;
    light_a.point_light_count = 2;
    LightInfo light_b{};
    light_b.directional_light_count = 2;
    light_b.point_light_count = 1;

    PipelineFeature f_a(light_a, material, attrs);
    PipelineFeature f_b(light_b, material, attrs);

    EXPECT_TRUE(ordered_strictly(f_a, f_b));

    PipelineFeature f_a_copy(light_a, material, attrs);
    EXPECT_FALSE(less(f_a, f_a_copy));
    EXPECT_FALSE(less(f_a_copy, f_a));

    auto material_cull_none = std::make_shared<Material>(nullptr);
    material_cull_none->set_cull_mode(0);
    PipelineFeature f_none(light_a, material_cull_none, attrs);
    EXPECT_TRUE(ordered_strictly(f_a, f_none));

    std::vector<std::vector<SgVertexAttribute>> attrs_no_uv;
    attrs_no_uv.emplace_back();
    attrs_no_uv[0].emplace_back(12, 0, RhiVertexAttribute::Position);
    PipelineFeature f_no_uv(light_a, material, attrs_no_uv);
    EXPECT_TRUE(ordered_strictly(f_a, f_no_uv));

    PipelineFeature f_one_sample(light_a, material, attrs, ::rhi::SampleCount::SC_COUNT_1, 1);
    PipelineFeature f_two_samples(light_a, material, attrs, ::rhi::SampleCount::SC_COUNT_2, 1);
    EXPECT_TRUE(ordered_strictly(f_one_sample, f_two_samples));

    PipelineFeature f_one_attachment(light_a, material, attrs, ::rhi::SampleCount::SC_COUNT_1, 1);
    PipelineFeature f_two_attachments(light_a, material, attrs, ::rhi::SampleCount::SC_COUNT_1, 2);
    EXPECT_TRUE(ordered_strictly(f_one_attachment, f_two_attachments));
}

}  // namespace

int main() {
    test_light_info_uniqueness();
    test_vertex_attribute_ordering();
    test_pipeline_feature_ordering();

    if (g_failures != 0) {
        std::cerr << g_failures << " pipeline key test(s) failed\n";
        return 1;
    }

    std::cout << "All pipeline key tests passed\n";
    return 0;
}