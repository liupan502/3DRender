#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <rhi/rhi_definitions.h>
#include <rhi/rhi_resource.h>

namespace zr {
namespace core {

/// Pipeline-affecting vertex input binding description (stable, hashable).
struct PipelineVertexBinding {
    uint32_t binding{0};
    uint32_t stride{0};
    rhi::VertexInputRate input_rate{rhi::VertexInputRate::VIR_VERTEX};

    bool operator==(const PipelineVertexBinding& rhs) const {
        return binding == rhs.binding && stride == rhs.stride &&
               input_rate == rhs.input_rate;
    }
};

/// Pipeline-affecting vertex input attribute description (stable, hashable).
struct PipelineVertexAttribute {
    uint32_t location{0};
    uint32_t binding{0};
    uint32_t offset{0};
    rhi::ColorFormat format{rhi::ColorFormat::None};

    bool operator==(const PipelineVertexAttribute& rhs) const {
        return location == rhs.location && binding == rhs.binding &&
               offset == rhs.offset && format == rhs.format;
    }
};

/// Explicit graphics pipeline state descriptor. Every field that can change
/// the generated Vulkan pipeline is part of the key so pipeline caching and
/// deduplication are deterministic.
struct PipelineKey {
    // Shader identity.
    std::string shader_package;
    std::string shader_key;
    std::string variant_key;
    std::string vertex_entry_point{"main"};
    std::string fragment_entry_point{"main"};

    // Descriptor layout identity.
    uint64_t descriptor_layout_id{0};

    // Vertex input layout.
    std::vector<PipelineVertexBinding> vertex_bindings;
    std::vector<PipelineVertexAttribute> vertex_attributes;

    // Input assembly.
    rhi::PrimitiveTopology topology{rhi::PrimitiveTopology::PT_TRIANGLE_LIST};
    bool primitive_restart_enable{false};

    // Rasterization.
    rhi::PolygonMode polygon_mode{rhi::PolygonMode::PM_FILL};
    rhi::CullMode cull_mode{rhi::CullMode::CM_BACK};
    rhi::FrontFace front_face{rhi::FrontFace::FF_COUNTER_CLOCKWISE};
    bool depth_clamp_enable{false};
    float line_width{1.0f};

    // Multisampling.
    rhi::SampleCount sample_count{rhi::SampleCount::SC_COUNT_1};

    // Depth/stencil.
    bool depth_test_enable{true};
    bool depth_write_enable{true};
    rhi::CompareOp depth_compare_op{rhi::CompareOp::CO_LESS};

    // Depth bias rasterization state (defaults off).
    bool depth_bias_enable{false};
    float depth_bias_constant_factor{0.0f};
    float depth_bias_slope_scale{0.0f};
    float depth_bias_clamp{0.0f};

    // Color blend state (one entry per color attachment).
    std::vector<rhi::ColorBlendAttachmentState> color_blend_attachments;

    // Render-target attachment formats / count.
    std::vector<rhi::ColorFormat> color_formats;
    rhi::ColorFormat depth_format{rhi::ColorFormat::None};
    bool has_depth_attachment{false};
    uint32_t subpass{0};

    // Pipeline layout push constants.
    std::vector<rhi::PushConstantRange> push_constant_ranges;

    bool operator==(const PipelineKey& rhs) const;
    bool operator!=(const PipelineKey& rhs) const { return !(*this == rhs); }

    /// Stable 64-bit hash (FNV-1a), independent of platform/std::hash.
    uint64_t hash() const;
};

struct PipelineKeyHash {
    size_t operator()(const PipelineKey& key) const {
        return static_cast<size_t>(key.hash());
    }
};

/// Stable descriptor layout id for a key (helper for tests/diagnostics).
uint64_t hash_pipeline_descriptor_layout(const PipelineKey& key);

}  // namespace core
}  // namespace zr
