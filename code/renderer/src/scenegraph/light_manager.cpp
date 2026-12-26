//
// Created by zhida.ji1 on 2022/9/26.
//
#include <scenegraph/light_manager.h>
#include <core/pipeline.h>
#include <scenegraph/components/transform.h>

using namespace zr::sg;

zr::core::LightInfo LightManager::get_light_info() {
    core::LightInfo light_info{};
    light_info.directional_light_count = _directional_light_nodes.size();
    light_info.spot_light_count = _spot_light_nodes.size();
    light_info.point_light_count = _point_light_nodes.size();
    light_info.environment_light_count = _environment_light_nodes.size();
    return light_info;
}

void LightManager::set_light_nodes(LightType light_type,
                                   const std::vector<std::shared_ptr<Node>> light_nodes) {
    switch (light_type) {
        case LIGHT_TYPE_DIRECTIONAL:
            _directional_light_nodes = light_nodes;
            break;
        case LIGHT_TYPE_POINT:
            _point_light_nodes = light_nodes;
            break;
        case LIGHT_TYPE_SPOT:
            _spot_light_nodes = light_nodes;
            break;
        case LIGHT_TYPE_ENVIRONMENT:
            _environment_light_nodes = light_nodes;
            break;
        default:
            break;
    }
}

std::shared_ptr<Texture> LightManager::get_dfg_tex() const {
    if (_environment_light_nodes.size() == 0 || !_environment_light_nodes[0]) {
        return nullptr;
    }
    auto env = _environment_light_nodes[0]->get_component<EnvironmentLight>();
    return env ? env->get_dfg_tex() : nullptr;
}

std::shared_ptr<Texture> LightManager::get_prefiltered_tex() const {
    if (_environment_light_nodes.size() == 0 || !_environment_light_nodes[0]) {
        return nullptr;
    }
    auto env = _environment_light_nodes[0]->get_component<EnvironmentLight>();
    return env ? env->get_prefiltered_tex() : nullptr;
}
