#pragma once

#include <vector>

#include <rhi/rhi_resource.h>
#include <core/descriptor.h>
#include <core/pipeline_key.h>

namespace zr {
namespace core {
namespace shader_layouts {

/// Shared engine-shader metadata. Kept in one place so pass renderers do not
/// scatter descriptor binding numbers; material shaders get the same data from
/// the compiled .zmat package.
struct EngineShaderLayout {
    DescriptorLayoutDesc descriptor_layout;
    std::vector<rhi::PushConstantRange> push_constants;
};

EngineShaderLayout quad_output();
EngineShaderLayout bloom_downsample();
EngineShaderLayout bloom_upsample();
EngineShaderLayout color_grading();
EngineShaderLayout taa();
EngineShaderLayout sky_transmittance();
EngineShaderLayout sky_view();

std::vector<PipelineVertexBinding> quad_vertex_bindings();
std::vector<PipelineVertexAttribute> quad_vertex_attributes();

/// Well-known reflected binding names used by pass renderers.
inline constexpr const char* kQuadTexture = "tex_sampler";
inline constexpr const char* kBloomSourceTexture = "source_sampler";
inline constexpr const char* kColorGradingColor = "color";
inline constexpr const char* kColorGradingBloom = "bloom";
inline constexpr const char* kColorGradingLut = "lut_sampler";
inline constexpr const char* kTaaColor = "color_sampler";
inline constexpr const char* kTaaDepth = "depth_sampler";
inline constexpr const char* kTaaHistory = "history_sampler";
inline constexpr const char* kTaaInfo = "taa_info";
inline constexpr const char* kTaaVelocity = "velocity_sampler";
inline constexpr const char* kSkyRenderInfo = "sky_render_info";
inline constexpr const char* kSkyTransmittance = "transmittance_tex";

}  // namespace shader_layouts
}  // namespace core
}  // namespace zr
