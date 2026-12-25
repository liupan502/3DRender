//
// Created by zhida.ji1 on 2022/9/26.
//

#pragma once
#include "node.h"
#include <memory>
#include <scenegraph/components/light.h>
#include <scenegraph/components/camera.h>
#include <scenegraph/components/material.h>

#define MAX_DIRECTIOANL_LIGHT_NUM 5
#define MAX_SPOT_LIGHT_NUM 3
#define MAX_POINT_LIGHT_NUM 3

namespace zr{
    namespace core {
        struct LightInfo;
    }
    namespace sg{
        class Texture;
        class LightManager{
        public:
            LightManager() = default;
            core::LightInfo get_light_info();

            void set_light_nodes(LightType light_type, const std::vector<std::shared_ptr<Node>> light_nodes);

            std::shared_ptr<Texture> get_dfg_tex() const;
            std::shared_ptr<Texture> get_prefiltered_tex() const;

            inline const std::vector<std::shared_ptr<Node>>& get_directional_light_nodes() const { return _directional_light_nodes; }
            inline const std::vector<std::shared_ptr<Node>>& get_point_light_nodes() const { return _point_light_nodes; }
            inline const std::vector<std::shared_ptr<Node>>& get_spot_light_nodes() const { return _spot_light_nodes; }
            inline const std::vector<std::shared_ptr<Node>>& get_environment_light_nodes() const { return _environment_light_nodes; }
        private:
            std::vector<std::shared_ptr<Node>> _directional_light_nodes;
            std::vector<std::shared_ptr<Node>> _spot_light_nodes;
            std::vector<std::shared_ptr<Node>> _point_light_nodes;
            std::vector<std::shared_ptr<Node>> _environment_light_nodes;
        };
    }
}
