//
// Created by zhida.ji1 on 2022/8/8.
//

#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#include <scenegraph/components/texture.h>
#include <utils/file_helper.h>
#include <platform/virtual_file_system.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>

using namespace zr::sg;
using namespace zr;

namespace {
uint64_t next_texture_object_id = 1;

bool load_texture_content(const std::string& path, std::string& out) {
    auto vfs = zr::utils::FileHelper::vfs();
    return vfs && vfs->try_load_content(path, out);
}
}

Texture::Texture() : _object_id(next_texture_object_id++) {}

void Texture::set_sampler_config(const TextureSamplerConfig& config) {
    if (_sampler_config == config) {
        return;
    }
    _sampler_config = config;
    ++_content_version;
}

void Texture::set_mipmap_level_count(uint32_t count) {
    if (count == 0 || _tex_contents.empty()) {
        return;
    }
    if (_active_idx >= _tex_contents.size()) {
        return;
    }
    auto& content = _tex_contents[_active_idx];
    if (content.mipmap_level_count == count) {
        return;
    }
    content.mipmap_level_count = count;
    ++_content_version;
}

Texture::~Texture() {
    for (auto& content : _tex_contents) {
        for (auto& img_data_info : content.img_data_infos) {
            if (img_data_info.ptr) {
                if (img_data_info.stbi_allocated) {
                    stbi_image_free(img_data_info.ptr);
                } else {
                    delete[] img_data_info.ptr;
                }
                img_data_info.ptr = nullptr;
            }
        }
        content.img_data_infos.clear();
    }
    _tex_contents.clear();
}

void Texture::add_content(const std::string& path, uint16_t width, uint16_t height, uint16_t depth, rhi::ColorFormat fmt,
    rhi::TextureType st, uint8_t mipmap_level_count) {
    TextureContent tc;
    tc.mipmap_level_count = mipmap_level_count;
    std::string content;
    if (!load_texture_content(path, content) || content.empty()) {
        _valid = false;
        _tex_contents.emplace_back(tc);
        return;
    }
    ImageDataInfo img_data_info;
    img_data_info.mipmap_level = 0;
    img_data_info.layer_idx = 0;
    img_data_info.width = width;
    img_data_info.height = height;
    img_data_info.depth = depth;
    img_data_info.com = 4;
    img_data_info.fmt = fmt;
    img_data_info.ptr = new unsigned char[content.size()];
    img_data_info.data_len = static_cast<uint32_t>(content.size());
    img_data_info.reused = false;
    memcpy(img_data_info.ptr, content.c_str(), sizeof(char) * content.size());
    
    tc.img_data_infos.emplace_back(img_data_info);
    tc.st = st;
    tc.fmt = fmt;
    tc.layer_count = 1;
    _tex_contents.emplace_back(tc);
}

bool Texture::add_content_from_memory(const unsigned char* data, size_t data_len,
    rhi::TextureType st, uint8_t mipmap_level_count, rhi::ColorFormat fmt) {
    TextureContent tc;
    tc.mipmap_level_count = mipmap_level_count;
    ImageDataInfo img_data_info{};
    img_data_info.mipmap_level = 0;
    img_data_info.layer_idx = 0;
    img_data_info.depth = 1;
    img_data_info.fmt = fmt;
    img_data_info.reused = false;
    int source_channels = 0;
    if (data == nullptr || data_len == 0 ||
        data_len > static_cast<size_t>(std::numeric_limits<int>::max())) {
        _valid = false;
        _tex_contents.emplace_back(tc);
        return false;
    }
    img_data_info.ptr = stbi_load_from_memory(data, static_cast<int>(data_len),
        &img_data_info.width, &img_data_info.height, &source_channels, 4);
    img_data_info.stbi_allocated = img_data_info.ptr != nullptr;
    if (img_data_info.ptr == nullptr ||
        img_data_info.width <= 0 || img_data_info.height <= 0) {
        const char* reason = stbi_failure_reason();
        std::cerr << "failed to decode image (" << data_len << " bytes): "
                  << (reason ? reason : "unknown error") << std::endl;
        _valid = false;
        _tex_contents.emplace_back(tc);
        return false;
    }
    img_data_info.com = 4;
    img_data_info.data_len = static_cast<uint32_t>(
        static_cast<uint64_t>(img_data_info.width) *
        static_cast<uint64_t>(img_data_info.height) * 4u);

    tc.img_data_infos.emplace_back(img_data_info);
    tc.st = st;
    tc.fmt = fmt;
    tc.layer_count = 1;
    _tex_contents.emplace_back(tc);
    return true;
}

void Texture::add_content(const std::string& path, rhi::TextureType st, uint8_t mipmap_level_count, rhi::ColorFormat fmt) {
    std::string content;
    if (!load_texture_content(path, content)) {
        std::cerr << "failed to load texture: " << path << std::endl;
        _valid = false;
        _tex_contents.emplace_back(TextureContent{});
        return;
    }
    add_content_from_memory(reinterpret_cast<const unsigned char*>(content.data()),
                            content.size(), st, mipmap_level_count, fmt);
}

void Texture::add_content(const std::vector<std::string> &mipmap_img_paths, rhi::TextureType st, rhi::ColorFormat fmt) {
    TextureContent tc;
    tc.mipmap_level_count = mipmap_img_paths.size();
    for (uint16_t i = 0; i < mipmap_img_paths.size(); i++) {
        std::string content;
        if (!load_texture_content(mipmap_img_paths[i], content)) {
            _valid = false;
            _tex_contents.emplace_back(tc);
            return;
        }
        ImageDataInfo img_data_info{};
        img_data_info.mipmap_level = i;
        img_data_info.layer_idx = 0;
        img_data_info.depth = 1;
        img_data_info.fmt = fmt;
        img_data_info.reused = false;
        int source_channels = 0;
        img_data_info.ptr = stbi_load_from_memory((unsigned char*)content.data(),
            static_cast<int>(content.size()), &img_data_info.width,
            &img_data_info.height, &source_channels, 4);
        img_data_info.stbi_allocated = img_data_info.ptr != nullptr;
        if (img_data_info.ptr == nullptr) {
            _valid = false;
            _tex_contents.emplace_back(tc);
            return;
        }
        img_data_info.com = 4;
        img_data_info.data_len = static_cast<uint32_t>(
            static_cast<uint64_t>(img_data_info.width) *
            static_cast<uint64_t>(img_data_info.height) * 4u);
        tc.img_data_infos.emplace_back(img_data_info);
    }
    tc.st = st;
    tc.fmt = fmt;
    tc.layer_count = 1;
    _tex_contents.emplace_back(tc);
}

void Texture::add_hdr_content(const std::string& path, rhi::ColorFormat pixel_fmt, rhi::ColorFormat tex_fmt, uint8_t mipmap_level_count) {
    TextureContent tc;
    tc.mipmap_level_count = mipmap_level_count;
    std::string content;
    if (!load_texture_content(path, content)) {
        _valid = false;
        _tex_contents.emplace_back(tc);
        return;
    }
    ImageDataInfo img_data_info{};
    img_data_info.mipmap_level = 0;
    img_data_info.layer_idx = 0;
    img_data_info.depth = 1;
    img_data_info.reused = false;
    img_data_info.fmt = pixel_fmt;
    int source_channels = 0;
    uint8_t req_com = 4;
    img_data_info.ptr = (unsigned char*)stbi_loadf_from_memory((unsigned char*)content.data(),
        static_cast<int>(content.size()), &img_data_info.width,
        &img_data_info.height, &source_channels, req_com);
    img_data_info.stbi_allocated = img_data_info.ptr != nullptr;
    if (img_data_info.ptr == nullptr) {
        _valid = false;
        _tex_contents.emplace_back(tc);
        return;
    }
    img_data_info.com = req_com;
    img_data_info.data_len = static_cast<uint32_t>(
        static_cast<uint64_t>(img_data_info.width) *
        static_cast<uint64_t>(img_data_info.height) * req_com * sizeof(float));
    
    tc.img_data_infos.emplace_back(img_data_info);
    tc.st = rhi::TextureType::Texture2D;
    tc.fmt = tex_fmt;
    tc.layer_count = 1;
    _tex_contents.emplace_back(tc);
}

SingleLayerTexture::SingleLayerTexture(const std::string& img_path, uint16_t width, uint16_t height, uint16_t depth, rhi::ColorFormat fmt,
                    rhi::TextureType st, uint8_t mipmap_level_count) {
    add_content(img_path, width, height, depth, fmt, st, mipmap_level_count);
    _active_idx = 0;
}

SingleLayerTexture::SingleLayerTexture(const std::string &img_path, rhi::TextureType st,  uint8_t mipmap_level_count) {
    
    if (img_path.find(".hdr") == std::string::npos) {
        add_content(img_path, st, mipmap_level_count);
    }
    else {
        add_hdr_content(img_path, rhi::ColorFormat::R32G32B32A32_SFLOAT , rhi::ColorFormat::R16G16B16A16_SFLOAT);
    }
    
    _active_idx = 0;
}

SingleLayerTexture::SingleLayerTexture(const std::vector<std::string>& mipmap_img_paths, rhi::TextureType st) {
    add_content(mipmap_img_paths, st);
    _active_idx = 0;
}

SingleLayerTexture::SingleLayerTexture(const unsigned char* data, size_t data_len,
    rhi::TextureType st, uint8_t mipmap_level_count, rhi::ColorFormat fmt) {
    add_content_from_memory(data, data_len, st, mipmap_level_count, fmt);
    _active_idx = 0;
}

MultiLayerTexture::MultiLayerTexture(const std::string &dir_path, const std::string &name_template,
                                     uint32_t count, uint8_t mipmap_level_count) {

    char buf[256] = {0};
    std::string path_template = std::string("%s") + name_template;
    for (uint32_t i = 0; i < count; i++) {
        memset(buf, 0, 256);
        sprintf(buf, path_template.c_str(), dir_path.c_str(), i);
        add_content(std::string(buf), rhi::TextureType::Texture2D, mipmap_level_count);
    }
    _active_idx = 0;
}

void MultiLayerTexture::set_active_idx(uint32_t idx) {
    if (_active_idx != idx) {
        _active_idx = idx;
        ++_content_version;
    }
}

SingleLayerTexture::SingleLayerTexture(int width, int height, int depth, 
    rhi::ColorFormat fmt, rhi::TextureType st,
    uint32_t layer_count, uint32_t mipmap_level_count,
    bool reused) {
    TextureContent tc;
    tc.fmt = fmt;
    tc.layer_count = layer_count;
    tc.mipmap_level_count = mipmap_level_count;
    tc.st = st;

    for (uint8_t i = 0; i < layer_count; i++) {
        for (uint8_t j = 0; j < mipmap_level_count; j++) {
            ImageDataInfo img_data_info;
            img_data_info.fmt = fmt;
            img_data_info.width = width;
            img_data_info.height = height;
            img_data_info.depth = depth;
            img_data_info.ptr = nullptr;
            img_data_info.reused = reused;
            img_data_info.layer_idx = i;
            img_data_info.mipmap_level = j;
            tc.img_data_infos.emplace_back(img_data_info);
        }
    }
    _tex_contents.emplace_back(tc);
    _active_idx = 0;
}

void SingleLayerTexture::update_content(const unsigned char* data, uint32_t data_len, 
            uint32_t layer, uint32_t mipmap_level, uint8_t com) {
    TextureContent& tc = _tex_contents[0];
    int img_data_info_idx = -1;
    for (uint8_t i = 0; i < tc.img_data_infos.size(); i++) {
        auto& img_data_info = tc.img_data_infos[i];
        if (img_data_info.layer_idx != layer) {
            continue;
        }
        if (img_data_info.mipmap_level != mipmap_level) {
            continue;
        }
        img_data_info_idx = i;
        break;
    }
    if (img_data_info_idx < 0) {
        return;
    }

    ImageDataInfo& img_data_info = tc.img_data_infos[img_data_info_idx];
    if (img_data_info.ptr == nullptr) {
        img_data_info.ptr = new unsigned char[data_len];
        img_data_info.data_len = data_len;
        img_data_info.com = com;
    }
    else {
        assert(img_data_info.data_len == data_len);
        assert(img_data_info.com == com);
    }
    memcpy(img_data_info.ptr, data, data_len);
    ++_content_version;
}
