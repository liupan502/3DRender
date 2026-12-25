//
// Created by zhida.ji1 on 2022/8/9.
//
#include <core/pipeline.h>
#include <core/descriptor.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <utils/log.h>

#include <string>
#include <sstream>

using namespace zr::core;

Pipeline::Pipeline(rhi::RHI& rhi, const PipelineKey& key,
                   std::shared_ptr<DescriptorLayout> desc_layout,
                   rhi::GraphicsPipelineCreateInfo ci)
    : _desc_layout(std::move(desc_layout)),
      _rhi(&rhi),
      _key(key),
      _ci(std::move(ci)) {
    _rhi_pipeline = _rhi->create_graphics_pipeline(_ci);
}

std::shared_ptr<DescriptorSet> Pipeline::get_available_desc_set() {
    if (!_rhi || !_desc_layout) {
        return nullptr;
    }
    return std::make_shared<DescriptorSet>(*_rhi, _desc_layout);
}

uint16_t LightInfo::get_val() const {
    // Pack the light counts into a stable key:
    // directional: 3 bits, point: 2 bits, spot: 2 bits, environment: 1 bit.
    uint16_t val = static_cast<uint16_t>(directional_light_count & 0x7u);
    val = static_cast<uint16_t>((val << 2) | (point_light_count & 0x3u));
    val = static_cast<uint16_t>((val << 2) | (spot_light_count & 0x3u));
    val = static_cast<uint16_t>((val << 1) | (environment_light_count & 0x1u));
    return val;
}

uint64_t PipelineFeature::get_val() const {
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

bool LightInfo::has_light() const {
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
