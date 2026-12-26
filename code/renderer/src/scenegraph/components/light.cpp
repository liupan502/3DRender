//
// Created by root on 2022/8/8.
//

#include <scenegraph/components/light.h>
#include <scenegraph/components/texture.h>
#include <core/buffer.h>

#include <iostream>

using namespace zr::sg;

namespace {

bool is_usable_texture(const std::shared_ptr<Texture>& texture) {
    if (!texture || !texture->is_valid() || !texture->has_content()) {
        return false;
    }
    const auto& contents = texture->contents();
    if (texture->active_index() >= contents.size()) {
        return false;
    }
    const auto& content = contents[texture->active_index()];
    if (content.mipmap_level_count == 0 || content.img_data_infos.empty()) {
        return false;
    }
    for (const auto& image : content.img_data_infos) {
        if (image.ptr != nullptr && image.data_len > 0) {
            return true;
        }
    }
    return false;
}

}  // namespace

std::type_index Light::get_type() const {
    return std::type_index(typeid(Light));
}

void EnvironmentLight::set_params(const std::vector<float> &sh_params,
                                  const std::vector<std::string> &pre_filtered_img_paths,
                                  const std::string &dfg_img_path) {
    _sh_params.clear();
    _prefiltered_tex.reset();
    _dfg_tex.reset();
    _valid = false;

    constexpr size_t kShScalarCount = 27;
    if (sh_params.size() != kShScalarCount) {
        std::cerr << "EnvironmentLight::set_params: expected " << kShScalarCount
                  << " SH coefficients but got " << sh_params.size()
                  << "; environment light left invalid" << std::endl;
        bump_version();
        return;
    }

    constexpr float M_SQRT_PI = 1.7724538509f;
    constexpr float M_SQRT_3  = 1.7320508076f;
    constexpr float M_SQRT_5  = 2.2360679775f;
    constexpr float M_SQRT_15 = 3.8729833462f;
    constexpr float A[9] = {
                  1.0f / (2.0f * M_SQRT_PI),    // 0  0
            -M_SQRT_3  / (2.0f * M_SQRT_PI),    // 1 -1
             M_SQRT_3  / (2.0f * M_SQRT_PI),    // 1  0
            -M_SQRT_3  / (2.0f * M_SQRT_PI),    // 1  1
             M_SQRT_15 / (2.0f * M_SQRT_PI),    // 2 -2
            -M_SQRT_15 / (2.0f * M_SQRT_PI),    // 3 -1
             M_SQRT_5  / (4.0f * M_SQRT_PI),    // 3  0
            -M_SQRT_15 / (2.0f * M_SQRT_PI),    // 3  1
             M_SQRT_15 / (4.0f * M_SQRT_PI)     // 3  2
    };

    _sh_params.reserve(9);
    for (uint8_t i = 0; i < 9; i++) {
        glm::vec4 vec(sh_params[i * 3], sh_params[i * 3 + 1], sh_params[i * 3 + 2], 0.0f);
        vec = vec * A[i];
        _sh_params.emplace_back(vec);
    }

    if (pre_filtered_img_paths.empty()) {
        std::cerr << "EnvironmentLight::set_params: no prefiltered environment images"
                  << std::endl;
        bump_version();
        return;
    }

    _prefiltered_tex = std::make_shared<SingleLayerTexture>(
        pre_filtered_img_paths, static_cast<rhi::TextureType>(TEXTURE_SAMPLER_CUBE));
    _dfg_tex = std::make_shared<SingleLayerTexture>(dfg_img_path);

    if (!is_usable_texture(_prefiltered_tex)) {
        std::cerr << "EnvironmentLight::set_params: failed to load prefiltered cube map"
                  << std::endl;
        _prefiltered_tex.reset();
        _dfg_tex.reset();
        _sh_params.clear();
        bump_version();
        return;
    }
    if (!is_usable_texture(_dfg_tex)) {
        std::cerr << "EnvironmentLight::set_params: failed to load DFG texture"
                  << std::endl;
        _prefiltered_tex.reset();
        _dfg_tex.reset();
        _sh_params.clear();
        bump_version();
        return;
    }

    Texture::TextureSamplerConfig cube_sampler;
    cube_sampler.min_filter = rhi::SamplerFilterType::SF_LINEAR;
    cube_sampler.mag_filter = rhi::SamplerFilterType::SF_LINEAR;
    cube_sampler.mipmap_mode = rhi::SamplerMipmapMode::SMM_LINEAR;
    cube_sampler.wrap_u = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
    cube_sampler.wrap_v = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
    cube_sampler.wrap_w = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
    cube_sampler.min_mip_level = 0.0f;
    cube_sampler.max_mip_level = pre_filtered_img_paths.size() > 1
        ? static_cast<float>(pre_filtered_img_paths.size() - 1) : 0.0f;
    _prefiltered_tex->set_sampler_config(cube_sampler);

    Texture::TextureSamplerConfig dfg_sampler;
    dfg_sampler.min_filter = rhi::SamplerFilterType::SF_LINEAR;
    dfg_sampler.mag_filter = rhi::SamplerFilterType::SF_LINEAR;
    dfg_sampler.mipmap_mode = rhi::SamplerMipmapMode::SMM_NEAREST;
    dfg_sampler.wrap_u = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
    dfg_sampler.wrap_v = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
    dfg_sampler.wrap_w = rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
    dfg_sampler.min_mip_level = 0.0f;
    dfg_sampler.max_mip_level = 0.0f;
    _dfg_tex->set_sampler_config(dfg_sampler);

    _valid = true;
    bump_version();
}
