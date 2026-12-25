//
// Created by zhida.ji1 on 2022/11/7.
//

#include <scenegraph/components/skin.h>
#include <glm/glm.hpp>
#include <scenegraph/node.h>

using namespace zr::sg;

Skin::Skin(const Skin& skin) : Component(skin){
    _inverse_bind_mats = skin._inverse_bind_mats;
    _joint_nodes = skin._joint_nodes;
}

void Skin::set_inverse_bind_mats_info(uint8_t* mats_ptr, uint32_t len) {
    uint32_t count = len / sizeof(glm::mat4);
    _inverse_bind_mats.clear();
    for (uint32_t i = 0; i < count; i++) {
        float* ptr = (float*)(mats_ptr + i * sizeof(glm::mat4));
        glm::mat4 mat = glm::mat4(
                glm::vec4(ptr[0], ptr[1], ptr[2], ptr[3]),
                glm::vec4(ptr[4], ptr[5], ptr[6], ptr[7]),
                glm::vec4(ptr[8], ptr[9], ptr[10], ptr[11]),
                glm::vec4(ptr[12], ptr[13], ptr[14], ptr[15]));
        _inverse_bind_mats.emplace_back(mat);
    }
    bump_version();
}

