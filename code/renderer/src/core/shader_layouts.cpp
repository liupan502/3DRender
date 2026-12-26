#include <core/shader_layouts.h>

namespace zr {
namespace core {
namespace shader_layouts {

namespace {

DescriptorBindingDesc binding_desc(const char* name, uint32_t binding,
                                   rhi::DescriptorType type,
                                   rhi::ShaderStageType stage = rhi::ShaderStageType::SST_FRAGMENT,
                                   uint32_t count = 1) {
    DescriptorBindingDesc desc;
    desc.name = name;
    desc.set = 0;
    desc.binding = binding;
    desc.type = type;
    desc.count = count;
    desc.stage = stage;
    return desc;
}

EngineShaderLayout make_layout(std::vector<DescriptorBindingDesc> bindings,
                               std::vector<rhi::PushConstantRange> push = {}) {
    EngineShaderLayout layout;
    layout.descriptor_layout.bindings = std::move(bindings);
    layout.descriptor_layout.canonicalize();
    layout.push_constants = std::move(push);
    return layout;
}

constexpr uint32_t kBloomDownSamplePushSize = 12;  // 3 floats
constexpr uint32_t kBloomUpSamplePushSize = 32;    // vec4 + float padded

}  // namespace

EngineShaderLayout quad_output() {
    return make_layout({
        binding_desc(kQuadTexture, 0, rhi::DescriptorType::DT_SAMPLER_2D),
    });
}

EngineShaderLayout bloom_downsample() {
    return make_layout({
        binding_desc(kBloomSourceTexture, 50, rhi::DescriptorType::DT_SAMPLER_2D),
    }, {
        rhi::PushConstantRange{rhi::ShaderStageType::SST_FRAGMENT, 0,
                               kBloomDownSamplePushSize},
    });
}

EngineShaderLayout bloom_upsample() {
    return make_layout({
        binding_desc(kBloomSourceTexture, 60, rhi::DescriptorType::DT_SAMPLER_2D),
    }, {
        rhi::PushConstantRange{rhi::ShaderStageType::SST_FRAGMENT, 0,
                               kBloomUpSamplePushSize},
    });
}

EngineShaderLayout color_grading() {
    return make_layout({
        binding_desc(kColorGradingColor, 0, rhi::DescriptorType::DT_SAMPLER_2D),
        binding_desc(kColorGradingBloom, 1, rhi::DescriptorType::DT_SAMPLER_2D),
        binding_desc(kColorGradingLut, 2, rhi::DescriptorType::DT_SAMPLER_2D),
    }, {
        rhi::PushConstantRange{rhi::ShaderStageType::SST_FRAGMENT, 0,
                               static_cast<uint32_t>(sizeof(float))},
    });
}

EngineShaderLayout taa() {
    return make_layout({
        binding_desc(kTaaColor, 0, rhi::DescriptorType::DT_SAMPLER_2D),
        binding_desc(kTaaDepth, 1, rhi::DescriptorType::DT_SAMPLER_2D),
        binding_desc(kTaaHistory, 2, rhi::DescriptorType::DT_SAMPLER_2D),
        binding_desc(kTaaInfo, 3, rhi::DescriptorType::DT_UNIFORM_BUFFER),
        binding_desc(kTaaVelocity, 4, rhi::DescriptorType::DT_SAMPLER_2D),
    });
}

EngineShaderLayout sky_transmittance() {
    return make_layout({
        binding_desc(kSkyRenderInfo, 0, rhi::DescriptorType::DT_UNIFORM_BUFFER),
    });
}

EngineShaderLayout sky_view() {
    return make_layout({
        binding_desc(kSkyRenderInfo, 0, rhi::DescriptorType::DT_UNIFORM_BUFFER),
        binding_desc(kSkyTransmittance, 1, rhi::DescriptorType::DT_SAMPLER_2D),
    });
}

EngineShaderLayout shadow(bool skinning) {
    std::vector<DescriptorBindingDesc> bindings = {
        binding_desc(kShadowUbo, 0, rhi::DescriptorType::DT_UNIFORM_BUFFER,
                     static_cast<rhi::ShaderStageType>(
                         static_cast<uint8_t>(rhi::ShaderStageType::SST_VERTEX) |
                         static_cast<uint8_t>(rhi::ShaderStageType::SST_FRAGMENT))),
        binding_desc(kShadowTexture, 1, rhi::DescriptorType::DT_SAMPLER_2D),
    };
    if (skinning) {
        bindings.push_back(binding_desc(
            kShadowMatrixPalettes, 2, rhi::DescriptorType::DT_UNIFORM_BUFFER,
            rhi::ShaderStageType::SST_VERTEX));
    }
    return make_layout(std::move(bindings));
}

EngineShaderLayout shadow_debug() {
    return make_layout({
        binding_desc(kShadowDebugAtlas, 0, rhi::DescriptorType::DT_SAMPLER_2D),
    });
}

std::vector<PipelineVertexBinding> quad_vertex_bindings() {
    PipelineVertexBinding binding;
    binding.binding = 0;
    binding.stride = sizeof(float) * 2;
    binding.input_rate = rhi::VertexInputRate::VIR_VERTEX;
    return {binding};
}

std::vector<PipelineVertexAttribute> quad_vertex_attributes() {
    PipelineVertexAttribute attribute;
    attribute.location = 0;
    attribute.binding = 0;
    attribute.offset = 0;
    attribute.format = rhi::ColorFormat::R32G32_SFLOAT;
    return {attribute};
}

}  // namespace shader_layouts
}  // namespace core
}  // namespace zr
