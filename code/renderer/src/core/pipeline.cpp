//
// Created by zhida.ji1 on 2022/8/9.
//
#include <core/pipeline.h>
#include <core/descriptor.h>
#include <core/material_package.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <utils/log.h>
#include <utils/shader_generator.h>

#include <string>
#include <sstream>

using namespace zr::core;

Pipeline::Pipeline(rhi::RHI& rhi, PipelineFeature feature) : _rhi(&rhi), _feature(feature) {
}

static rhi::ColorFormat get_rhi_data_format(rhi::VertexAttribute type) {
    return rhi::get_vertex_attribute_format(type);
}

static rhi::CullMode to_rhi_cull_mode(uint32_t cull_mode) {
    switch (cull_mode) {
        case 0:  return rhi::CullMode::CM_NONE;
        case 1:  return rhi::CullMode::CM_FRONT;
        case 2:  return rhi::CullMode::CM_BACK;
        case 3:  return rhi::CullMode::CM_FRONT_AND_BACK;
        default: return rhi::CullMode::CM_BACK;
    }
}

void BasePipeline::build_rhi_pipeline() {
    auto ability = _feature.get_material_ability();

    // All materials are custom materials (the engine's built-in default is just
    // another custom material), so the shader is always selected by the
    // material shader descriptor and the per-feature variant key.
    const auto& shader_desc = _feature.get_custom_shader_desc();
    const std::string variant_key =
        zr::utils::ShaderGenerator::compute_variant_key(_feature);
    auto shader_package =
        zr::core::MaterialPackage::load(shader_desc.shader_package);
    const zr::core::MaterialShaderEntry* shader_entry =
        shader_package ? shader_package->get_shader(shader_desc.shader_key)
                       : nullptr;
    zr::core::MaterialShaderVariantView variant;
    if (!shader_package || !shader_entry ||
        shader_entry->lit() != shader_desc.lit ||
        !shader_entry->get_variant(variant_key, variant)) {
        LOGD("material shader variant not found: %s#%s (%s)",
             shader_desc.shader_package.c_str(),
             shader_desc.shader_key.c_str(), variant_key.c_str());
        return;
    }

    // shader stages
    {
        rhi::ShaderModuleCreateInfo ci{};
        ci.type = rhi::ShaderModuleType::SMT_VERTEX;
        ci.content = const_cast<uint8_t*>(variant.vert);
        ci.len = variant.vert_size;
        ci.is_bin = true;
        _ci.vertex_shader = _rhi->create_shader_module(ci);
    }
    {
        rhi::ShaderModuleCreateInfo ci{};
        ci.type = rhi::ShaderModuleType::SMT_FRAGMENT;
        ci.content = const_cast<uint8_t*>(variant.frag);
        ci.len = variant.frag_size;
        ci.is_bin = true;
        _ci.fragment_shader = _rhi->create_shader_module(ci);
    }

    // vertex input
    _ci.vertex_bindings.clear();
    _ci.vertex_attributes.clear();
    auto attrs = _feature.get_attrs();
    for (uint32_t i = 0; i < attrs.size(); i++) {
        if (attrs[i].empty()) {
            continue;
        }
        rhi::VertexBindingDesc binding{};
        binding.binding = i;
        binding.stride = attrs[i][0].stride;
        binding.input_rate = rhi::VertexInputRate::VIR_VERTEX;
        _ci.vertex_bindings.emplace_back(binding);

        for (const auto& attr : attrs[i]) {
            rhi::VertexAttributeDesc desc{};
            desc.location = attr.location;
            desc.binding = i;
            desc.format = get_rhi_data_format(attr.type);
            desc.offset = attr.offset;
            _ci.vertex_attributes.emplace_back(desc);
        }
    }

    // fixed states
    _ci.topology = rhi::PrimitiveTopology::PT_TRIANGLE_LIST;
    _ci.primitive_restart_enable = false;
    _ci.polygon_mode = rhi::PolygonMode::PM_FILL;
    _ci.cull_mode = to_rhi_cull_mode(ability.cull_mode);
    _ci.front_face = rhi::FrontFace::FF_COUNTER_CLOCKWISE;
    _ci.depth_clamp_enable = false;
    _ci.line_width = 1.0f;
    _ci.depth_test_enable = ability.enable_depth;
    _ci.depth_write_enable = true;
    _ci.depth_compare_op = rhi::CompareOp::CO_LESS;
    _ci.sample_count = _feature.get_sample_count();

    // color blend attachments
    _ci.color_blend_attachments.clear();
    bool blend_enable = ability.enable_transparent ? true : (ability.enable_blend != 0);
    for (uint32_t i = 0; i < _feature.get_color_attachment_count(); i++) {
        rhi::ColorBlendAttachmentState state{};
        state.blend_enable = blend_enable;
        state.src_color_factor = rhi::BlendFactor::BF_SRC_ALPHA;
        state.dst_color_factor = rhi::BlendFactor::BF_ONE_MINUS_SRC_ALPHA;
        state.color_blend_op = rhi::BlendOp::BO_ADD;
        state.src_alpha_factor = rhi::BlendFactor::BF_ZERO;
        state.dst_alpha_factor = rhi::BlendFactor::BF_ONE;
        state.alpha_blend_op = rhi::BlendOp::BO_ADD;
        state.color_write_mask = 0xF;
        _ci.color_blend_attachments.emplace_back(state);
    }

    _ci.viewport = {0, 0, 0, 0};
    _ci.descriptor_set_layout = _desc_layout->get_rhi_layout();
    _rhi_pipeline = _rhi->create_graphics_pipeline(_ci);
}

BasePipeline::BasePipeline(rhi::RHI& rhi, PipelineFeature feature) : Pipeline(rhi, feature) {
    _desc_layout = std::make_shared<BaseDescriptorLayout>(*_rhi, feature);
    build_rhi_pipeline();
}

std::shared_ptr<DescriptorSet> Pipeline::get_available_desc_set() {
    return std::make_shared<DescriptorSet>(*_rhi, _desc_layout->get_rhi_layout());
}

uint16_t LightInfo::get_val() {
    // Pack the light counts into a stable key:
    // directional: 3 bits, point: 2 bits, spot: 2 bits, environment: 1 bit.
    uint16_t val = static_cast<uint16_t>(directional_light_count & 0x7u);
    val = static_cast<uint16_t>((val << 2) | (point_light_count & 0x3u));
    val = static_cast<uint16_t>((val << 2) | (spot_light_count & 0x3u));
    val = static_cast<uint16_t>((val << 1) | (environment_light_count & 0x1u));
    return val;
}

uint64_t PipelineFeature::get_val() {
    uint64_t val = _light_info.get_val();
    val = (val << 32) | static_cast<uint64_t>(_material_ability.get_val());
    val = (val << 4) | (static_cast<uint64_t>(_sample_count) & 0xFull);
    val = (val << 8) | (static_cast<uint64_t>(_color_attachment_count) & 0xFFull);
    val ^= _custom_shader_desc.layout_hash;
    return val;
}

std::vector<std::string> PipelineFeature::get_defines() const {
    std::vector<std::string> defines;
    defines.emplace_back("#version 450\n");
    std::stringstream ss;
    if (_light_info.point_light_count > 0) {
        ss.str("");
        ss << "#define POINT_LIGHT_COUNT " << _light_info.point_light_count << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_light_info.directional_light_count > 0) {
        ss.str("");
        ss << "#define DIRECTIONAL_LIGHT_COUNT " << _light_info.directional_light_count << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_light_info.spot_light_count > 0) {
        ss.str("");
        ss << "#define SPOT_LIGHT_COUNT " << _light_info.spot_light_count << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_material_ability.enable_skin) {
        ss.str("");
        ss << "#define  SKINNING" << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_material_ability.enable_environment && _light_info.environment_light_count > 0) {
        ss.str("");
        ss << "#define  ENVIRONMENT_LIGHT" << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_material_ability.enable_color) {
        ss.str("");
        ss << "#define  VERTEX_COLOR" << std::endl;
        defines.emplace_back(ss.str());
    }
    return defines;
}

bool PipelineFeature::PipelineFeatureComp::operator()(const PipelineFeature &lhs,
                                                      const PipelineFeature &rhs) const {
    if (lhs.get_light_info().get_val() < rhs.get_light_info().get_val()) {
        return true;
    }
    else if (lhs.get_light_info().get_val() > rhs.get_light_info().get_val()) {
        return false;
    }

    if (lhs._material_ability.get_val() < rhs._material_ability.get_val()) {
        return true;
    }
    else if (lhs._material_ability.get_val() > rhs._material_ability.get_val()) {
        return false;
    }

    if (lhs._custom_shader_desc < rhs._custom_shader_desc) {
        return true;
    }
    else if (rhs._custom_shader_desc < lhs._custom_shader_desc) {
        return false;
    }

    if (lhs._sample_count < rhs._sample_count) {
        return true;
    }
    else if (lhs._sample_count > rhs._sample_count) {
        return false;
    }

    if (lhs._color_attachment_count < rhs._color_attachment_count) {
        return true;
    }
    else if (lhs._color_attachment_count > rhs._color_attachment_count) {
        return false;
    }

    if (lhs.get_attrs() < rhs.get_attrs()) {
        return true;
    }
    else if (lhs.get_attrs() > rhs.get_attrs()) {
        return false;
    }

    return false;
}

bool LightInfo::has_light() {
    return (directional_light_count > 0) || (spot_light_count > 0) || (point_light_count > 0);
}

PipelineFeature::PipelineFeature(LightInfo light_info, std::shared_ptr<sg::Material> material,
                std::vector<std::vector<sg::VertexAttribute>> vtx_attrs,
                rhi::SampleCount sample_count, uint32_t color_attachment_count,
                int cull_mode_override) :
                            _light_info(light_info), _vtx_attrs(vtx_attrs),
                            _sample_count(sample_count),
                            _color_attachment_count(color_attachment_count){
    if (material) {
        _material_ability = material->get_ability();
        _custom_shader_desc = material->get_shader_desc();
    }
    if (cull_mode_override >= 0) {
        _material_ability.cull_mode = static_cast<uint32_t>(cull_mode_override) & 0x3u;
    }
}
