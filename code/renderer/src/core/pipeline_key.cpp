#include <core/pipeline_key.h>

#include <cstring>

namespace zr {
namespace core {

namespace {

constexpr uint64_t kFnvOffset = 1469598103934665603ull;
constexpr uint64_t kFnvPrime = 1099511628211ull;

void hash_mix(uint64_t& hash, uint64_t value) {
    hash ^= value;
    hash *= kFnvPrime;
}

void hash_bytes(uint64_t& hash, const void* data, size_t size) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= kFnvPrime;
    }
}

void hash_string(uint64_t& hash, const std::string& value) {
    hash_mix(hash, value.size());
    hash_bytes(hash, value.data(), value.size());
}

bool blend_equal(const rhi::ColorBlendAttachmentState& lhs,
                 const rhi::ColorBlendAttachmentState& rhs) {
    return lhs.blend_enable == rhs.blend_enable &&
           lhs.src_color_factor == rhs.src_color_factor &&
           lhs.dst_color_factor == rhs.dst_color_factor &&
           lhs.color_blend_op == rhs.color_blend_op &&
           lhs.src_alpha_factor == rhs.src_alpha_factor &&
           lhs.dst_alpha_factor == rhs.dst_alpha_factor &&
           lhs.alpha_blend_op == rhs.alpha_blend_op &&
           lhs.color_write_mask == rhs.color_write_mask;
}

void hash_blend(uint64_t& hash, const rhi::ColorBlendAttachmentState& state) {
    hash_mix(hash, state.blend_enable ? 1u : 0u);
    hash_mix(hash, static_cast<uint64_t>(state.src_color_factor));
    hash_mix(hash, static_cast<uint64_t>(state.dst_color_factor));
    hash_mix(hash, static_cast<uint64_t>(state.color_blend_op));
    hash_mix(hash, static_cast<uint64_t>(state.src_alpha_factor));
    hash_mix(hash, static_cast<uint64_t>(state.dst_alpha_factor));
    hash_mix(hash, static_cast<uint64_t>(state.alpha_blend_op));
    hash_mix(hash, state.color_write_mask);
}

}  // namespace

bool PipelineKey::operator==(const PipelineKey& rhs) const {
    if (shader_package != rhs.shader_package ||
        shader_key != rhs.shader_key ||
        variant_key != rhs.variant_key ||
        vertex_entry_point != rhs.vertex_entry_point ||
        fragment_entry_point != rhs.fragment_entry_point ||
        descriptor_layout_id != rhs.descriptor_layout_id) {
        return false;
    }
    if (vertex_bindings != rhs.vertex_bindings ||
        vertex_attributes != rhs.vertex_attributes) {
        return false;
    }
    if (topology != rhs.topology ||
        primitive_restart_enable != rhs.primitive_restart_enable ||
        polygon_mode != rhs.polygon_mode ||
        cull_mode != rhs.cull_mode ||
        front_face != rhs.front_face ||
        depth_clamp_enable != rhs.depth_clamp_enable ||
        line_width != rhs.line_width ||
        sample_count != rhs.sample_count ||
        depth_test_enable != rhs.depth_test_enable ||
        depth_write_enable != rhs.depth_write_enable ||
        depth_compare_op != rhs.depth_compare_op ||
        depth_bias_enable != rhs.depth_bias_enable ||
        depth_bias_constant_factor != rhs.depth_bias_constant_factor ||
        depth_bias_slope_scale != rhs.depth_bias_slope_scale ||
        depth_bias_clamp != rhs.depth_bias_clamp) {
        return false;
    }
    if (color_blend_attachments.size() != rhs.color_blend_attachments.size()) {
        return false;
    }
    for (size_t i = 0; i < color_blend_attachments.size(); ++i) {
        if (!blend_equal(color_blend_attachments[i],
                         rhs.color_blend_attachments[i])) {
            return false;
        }
    }
    if (color_formats != rhs.color_formats ||
        depth_format != rhs.depth_format ||
        has_depth_attachment != rhs.has_depth_attachment ||
        subpass != rhs.subpass ||
        push_constant_ranges != rhs.push_constant_ranges) {
        return false;
    }
    return true;
}

uint64_t PipelineKey::hash() const {
    uint64_t hash = kFnvOffset;
    hash_string(hash, shader_package);
    hash_string(hash, shader_key);
    hash_string(hash, variant_key);
    hash_string(hash, vertex_entry_point);
    hash_string(hash, fragment_entry_point);
    hash_mix(hash, descriptor_layout_id);

    hash_mix(hash, vertex_bindings.size());
    for (const auto& binding : vertex_bindings) {
        hash_mix(hash, binding.binding);
        hash_mix(hash, binding.stride);
        hash_mix(hash, static_cast<uint64_t>(binding.input_rate));
    }
    hash_mix(hash, vertex_attributes.size());
    for (const auto& attribute : vertex_attributes) {
        hash_mix(hash, attribute.location);
        hash_mix(hash, attribute.binding);
        hash_mix(hash, attribute.offset);
        hash_mix(hash, static_cast<uint64_t>(attribute.format));
    }

    hash_mix(hash, static_cast<uint64_t>(topology));
    hash_mix(hash, primitive_restart_enable ? 1u : 0u);
    hash_mix(hash, static_cast<uint64_t>(polygon_mode));
    hash_mix(hash, static_cast<uint64_t>(cull_mode));
    hash_mix(hash, static_cast<uint64_t>(front_face));
    hash_mix(hash, depth_clamp_enable ? 1u : 0u);
    uint32_t line_width_bits = 0;
    std::memcpy(&line_width_bits, &line_width, sizeof(line_width_bits));
    hash_mix(hash, line_width_bits);
    hash_mix(hash, static_cast<uint64_t>(sample_count));
    hash_mix(hash, depth_test_enable ? 1u : 0u);
    hash_mix(hash, depth_write_enable ? 1u : 0u);
    hash_mix(hash, static_cast<uint64_t>(depth_compare_op));
    hash_mix(hash, depth_bias_enable ? 1u : 0u);
    uint32_t bias_bits = 0;
    std::memcpy(&bias_bits, &depth_bias_constant_factor, sizeof(bias_bits));
    hash_mix(hash, bias_bits);
    std::memcpy(&bias_bits, &depth_bias_slope_scale, sizeof(bias_bits));
    hash_mix(hash, bias_bits);
    std::memcpy(&bias_bits, &depth_bias_clamp, sizeof(bias_bits));
    hash_mix(hash, bias_bits);

    hash_mix(hash, color_blend_attachments.size());
    for (const auto& attachment : color_blend_attachments) {
        hash_blend(hash, attachment);
    }

    hash_mix(hash, color_formats.size());
    for (const auto& format : color_formats) {
        hash_mix(hash, static_cast<uint64_t>(format));
    }
    hash_mix(hash, static_cast<uint64_t>(depth_format));
    hash_mix(hash, has_depth_attachment ? 1u : 0u);
    hash_mix(hash, subpass);

    hash_mix(hash, push_constant_ranges.size());
    for (const auto& range : push_constant_ranges) {
        hash_mix(hash, static_cast<uint64_t>(range.stage));
        hash_mix(hash, range.offset);
        hash_mix(hash, range.size);
    }
    return hash;
}

uint64_t hash_pipeline_descriptor_layout(const PipelineKey& key) {
    uint64_t hash = kFnvOffset;
    hash_mix(hash, key.descriptor_layout_id);
    return hash;
}

}  // namespace core
}  // namespace zr
