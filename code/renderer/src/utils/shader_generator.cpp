//
// Created by zhida.ji1 on 2022/9/14.
//
#include <utils/shader_generator.h>
#include <core/pipeline.h>
#include <sstream>

using namespace zr::utils;

std::string ShaderGenerator::compute_variant_key(const core::PipelineFeature& feature) {
    auto light_info = feature.get_light_info();
    auto ability = feature.get_material_ability();
    const bool lit = feature.get_custom_shader_desc().lit;

    uint32_t sk = ability.enable_skin ? 1 : 0;
    uint32_t env =
        (lit && ability.enable_environment && light_info.environment_light_count > 0) ? 1 : 0;
    uint32_t vc = ability.enable_color ? 1 : 0;
    uint32_t uv1 = ability.enable_uv1 ? 1 : 0;

    std::stringstream ss;
    ss << "lit" << (lit ? 1 : 0)
       << "_sk" << sk << "_env" << env << "_vc" << vc;
    if (uv1) {
        ss << "_uv1";
    }
    return ss.str();
}

std::string ShaderGenerator::get_simple_shader_path(const std::string& shader_name) {
    return std::string("shaders/spv/") + shader_name + ".spv";
}
