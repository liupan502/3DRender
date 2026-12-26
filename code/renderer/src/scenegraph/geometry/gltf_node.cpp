//
// Created by zhida.ji1 on 2022/10/9.
//

#include <sstream>


#include <scenegraph/geometry/gltf_node.h>
#include <utils/file_helper.h>
#include <platform/virtual_file_system.h>
#include <scenegraph/components/mesh.h>
#include <core/material_package.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/skin.h>
#include <scenegraph/components/animation/animation_manager.h>
#include <scenegraph/components/texture.h>

#ifndef CGLTF_IMPLEMENTATION
#define CGLTF_IMPLEMENTATION
#endif
#include "cgltf/cgltf.h"
#include "../../../../include/renderer/scenegraph/geometry/gltf_node.h"

#include <json/json.h>
#include <utils/log.h>
#include <iostream>
#include <fstream>
#include <functional>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

using namespace zr::sg;

namespace {

bool file_exists(const std::string& relative_path) {
    auto vfs = zr::utils::FileHelper::vfs();
    if (!vfs) {
        return false;
    }
    std::string content;
    return vfs->try_load_content(relative_path, content);
}

const char* cgltf_result_name(cgltf_result result) {
    switch (result) {
        case cgltf_result_success: return "success";
        case cgltf_result_data_too_short: return "data_too_short";
        case cgltf_result_unknown_format: return "unknown_format";
        case cgltf_result_invalid_json: return "invalid_json";
        case cgltf_result_invalid_gltf: return "invalid_gltf";
        case cgltf_result_invalid_options: return "invalid_options";
        case cgltf_result_file_not_found: return "file_not_found";
        case cgltf_result_io_error: return "io_error";
        case cgltf_result_out_of_memory: return "out_of_memory";
        case cgltf_result_legacy_gltf: return "legacy_gltf";
        default: return "unknown";
    }
}

cgltf_result cgltf_read_file(const cgltf_memory_options*,
                             const cgltf_file_options*,
                             const char* path,
                             cgltf_size* size,
                             void** data) {
    auto vfs = zr::utils::FileHelper::vfs();
    std::string content;
    if (!vfs || !vfs->try_load_content(path ? path : "", content)) {
        *size = 0;
        *data = nullptr;
        return cgltf_result_file_not_found;
    }
    void* memory = std::malloc(content.size() ? content.size() : 1);
    if (!memory) {
        *size = 0;
        *data = nullptr;
        return cgltf_result_out_of_memory;
    }
    if (!content.empty()) {
        std::memcpy(memory, content.data(), content.size());
    }
    *size = content.size();
    *data = memory;
    return cgltf_result_success;
}

void cgltf_release_file(const cgltf_memory_options*,
                        const cgltf_file_options*,
                        void* data) {
    std::free(data);
}

int base64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool decode_base64(const char* input, size_t length, std::vector<unsigned char>& out) {
    out.clear();
    out.reserve((length / 4) * 3);
    int buffer = 0;
    int bits = 0;
    for (size_t i = 0; i < length; ++i) {
        const char c = input[i];
        if (c == '=') {
            break;
        }
        const int value = base64_value(c);
        if (value < 0) {
            if (c == '\n' || c == '\r' || c == ' ' || c == '\t') {
                continue;
            }
            return false;
        }
        buffer = (buffer << 6) | value;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<unsigned char>((buffer >> bits) & 0xFF));
        }
    }
    return true;
}

bool is_unsupported_required_extension(const char* extension) {
    static const char* kUnsupported[] = {
        "KHR_draco_mesh_compression",
        "EXT_meshopt_compression",
        "KHR_texture_basisu",
        "EXT_texture_webp",
        "KHR_mesh_quantization",
    };
    if (!extension) {
        return false;
    }
    for (const char* name : kUnsupported) {
        if (std::strcmp(extension, name) == 0) {
            return true;
        }
    }
    return false;
}

// glTF sampler enum values (OpenGL constants stored directly by cgltf).
constexpr int kGltfWrapRepeat = 10497;
constexpr int kGltfWrapClampToEdge = 33071;
constexpr int kGltfWrapMirroredRepeat = 33648;
constexpr int kGltfFilterNearest = 9728;
constexpr int kGltfFilterLinear = 9729;
constexpr int kGltfFilterNearestMipmapNearest = 9984;
constexpr int kGltfFilterLinearMipmapNearest = 9985;
constexpr int kGltfFilterNearestMipmapLinear = 9986;
constexpr int kGltfFilterLinearMipmapLinear = 9987;

rhi::SamplerAddressMode gltf_wrap_mode_to_sampler(int wrap_mode,
                                                  rhi::SamplerAddressMode fallback) {
    switch (wrap_mode) {
        case kGltfWrapClampToEdge:    return rhi::SamplerAddressMode::SAM_CLAMP_EDGE;
        case kGltfWrapMirroredRepeat: return rhi::SamplerAddressMode::SAM_MIRROR_REPEAT;
        case kGltfWrapRepeat:         return rhi::SamplerAddressMode::SAM_REPEAT;
        default:                      return fallback;
    }
}

zr::sg::Texture::TextureSamplerConfig gltf_sampler_to_config(const cgltf_sampler* sampler) {
    zr::sg::Texture::TextureSamplerConfig config;
    // glTF default sampler: REPEAT wrapping and LINEAR min/mag filters.
    // A plain LINEAR min filter does not request mipmaps, so the default
    // configuration clamps the maximum LOD to level 0.
    config.wrap_u = rhi::SamplerAddressMode::SAM_REPEAT;
    config.wrap_v = rhi::SamplerAddressMode::SAM_REPEAT;
    config.wrap_w = rhi::SamplerAddressMode::SAM_REPEAT;
    config.mag_filter = rhi::SamplerFilterType::SF_LINEAR;
    config.min_filter = rhi::SamplerFilterType::SF_LINEAR;
    config.mipmap_mode = rhi::SamplerMipmapMode::SMM_NEAREST;
    config.max_mip_level = 0.0f;

    if (!sampler) {
        return config;
    }

    if (sampler->wrap_s != 0) {
        config.wrap_u = gltf_wrap_mode_to_sampler(
            sampler->wrap_s, rhi::SamplerAddressMode::SAM_REPEAT);
    }
    if (sampler->wrap_t != 0) {
        config.wrap_v = gltf_wrap_mode_to_sampler(
            sampler->wrap_t, rhi::SamplerAddressMode::SAM_REPEAT);
    }
    // glTF 2.0 only defines wrapS/wrapT; wrap_w keeps the REPEAT default.

    switch (sampler->mag_filter) {
        case kGltfFilterNearest:
            config.mag_filter = rhi::SamplerFilterType::SF_NEAREST;
            break;
        case kGltfFilterLinear:
        default:
            config.mag_filter = rhi::SamplerFilterType::SF_LINEAR;
            break;
    }

    switch (sampler->min_filter) {
        case kGltfFilterNearest:
            config.min_filter = rhi::SamplerFilterType::SF_NEAREST;
            config.mipmap_mode = rhi::SamplerMipmapMode::SMM_NEAREST;
            config.max_mip_level = 0.0f;
            break;
        case kGltfFilterLinear:
        case 0:
            config.min_filter = rhi::SamplerFilterType::SF_LINEAR;
            config.mipmap_mode = rhi::SamplerMipmapMode::SMM_NEAREST;
            config.max_mip_level = 0.0f;
            break;
        case kGltfFilterNearestMipmapNearest:
            config.min_filter = rhi::SamplerFilterType::SF_NEAREST;
            config.mipmap_mode = rhi::SamplerMipmapMode::SMM_NEAREST;
            config.max_mip_level = 1000.0f;
            break;
        case kGltfFilterLinearMipmapNearest:
            config.min_filter = rhi::SamplerFilterType::SF_LINEAR;
            config.mipmap_mode = rhi::SamplerMipmapMode::SMM_NEAREST;
            config.max_mip_level = 1000.0f;
            break;
        case kGltfFilterNearestMipmapLinear:
            config.min_filter = rhi::SamplerFilterType::SF_NEAREST;
            config.mipmap_mode = rhi::SamplerMipmapMode::SMM_LINEAR;
            config.max_mip_level = 1000.0f;
            break;
        case kGltfFilterLinearMipmapLinear:
            config.min_filter = rhi::SamplerFilterType::SF_LINEAR;
            config.mipmap_mode = rhi::SamplerMipmapMode::SMM_LINEAR;
            config.max_mip_level = 1000.0f;
            break;
        default:
            config.min_filter = rhi::SamplerFilterType::SF_LINEAR;
            config.mipmap_mode = rhi::SamplerMipmapMode::SMM_NEAREST;
            config.max_mip_level = 0.0f;
            break;
    }
    return config;
}

uint32_t compute_full_mip_level_count(const zr::sg::Texture& texture) {
    if (!texture.has_content()) {
        return 1;
    }
    const auto& contents = texture.contents();
    if (texture.active_index() >= contents.size()) {
        return 1;
    }
    const auto& images = contents[texture.active_index()].img_data_infos;
    if (images.empty()) {
        return 1;
    }
    uint32_t max_dim = 1;
    for (const auto& image : images) {
        const uint32_t width = image.width > 0 ? static_cast<uint32_t>(image.width) : 1u;
        const uint32_t height = image.height > 0 ? static_cast<uint32_t>(image.height) : 1u;
        max_dim = std::max(max_dim, std::max(width, height));
    }
    uint32_t levels = 1;
    while (max_dim > 1) {
        max_dim >>= 1;
        ++levels;
    }
    return levels;
}

}  // namespace

GltfNode::GltfNode(const std::string& path, const std::string& material_file_path, const std::string& name) : Node(name) {
    _gltf_data = nullptr;
    _gltf_path=path;
    _base_dir = platform::VirtualFileSystem::get_dir_name_from_path(path);
    _is_valid = parse_gltf(path);
    if (!_is_valid) {
        std::cerr << "GltfNode failed to load " << path;
        if (!_error.empty()) {
            std::cerr << ": " << _error;
        }
        std::cerr << std::endl;
    }
    if (_is_valid) {
        std::string package_path;
        if (!material_file_path.empty()) {
            package_path = _base_dir + material_file_path;
            auto vfs = utils::FileHelper::vfs();
            if (vfs && vfs->is_directory(package_path)) {
                if (package_path.back() != '/' && package_path.back() != '\\') {
                    package_path += '/';
                }
                package_path += "materials.zmat";
            }
        } else {
            std::string default_package = _base_dir + "materials/materials.zmat";
            if (file_exists(default_package)) {
                package_path = default_package;
            } else if (file_exists(_base_dir + "materials.zmat")) {
                package_path = _base_dir + "materials.zmat";
            }
        }
        if (!package_path.empty()) {
            apply_material_package(package_path);
        }
    }
    _tex_map.clear();
}

bool GltfNode::apply_material_package(const std::string& package_path) {
    auto vfs = utils::FileHelper::vfs();
    auto package = vfs ? core::MaterialPackage::load(*vfs, package_path)
                       : core::MaterialPackage::load(package_path);
    if (!package || !package->valid()) {
        std::cerr << "material package not found or invalid: "
                  << package_path << std::endl;
        return false;
    }

    const Json::Value& mats = package->materials()["materials"];
    _material_path = package_path;

    bool ok = true;
    for (Json::ArrayIndex i = 0; i < mats.size(); i++) {
        Json::Value json_mat = mats[i];
        ok = apply_material_entry(json_mat, package_path, package) && ok;
    }
    return ok;
}

bool GltfNode::apply_material_entry(
        Json::Value& json_mat,
        const std::string& source,
        const std::shared_ptr<const core::MaterialPackage>& package) {
    std::string node_name = json_mat.get("name", "").asString();
    if (node_name.empty()) {
        std::vector<std::shared_ptr<sg::Node>> nodes;
        fetch_nodes(nodes);
        bool applied = false;
        for (auto& node : nodes) {
            if (!node->is_renderable()) {
                continue;
            }
            auto mat = node->get_component<sg::Material>();
            if (!mat) {
                mat = node->add_component<sg::Material>();
            }
            mat->loadjson(json_mat, package);
            applied = true;
        }
        if (!applied) {
            std::cerr << "material has no name and no renderable node: "
                      << source << std::endl;
        }
        return applied;
    }

    auto node = find_node(node_name);
    if (!node) {
        std::cerr << "material node not found: " << node_name
                  << " in " << source << std::endl;
        return false;
    }

    auto mat = node->get_component<sg::Material>();
    if (!mat) {
        mat = node->add_component<sg::Material>();
    }
    mat->loadjson(json_mat, package);
    return true;
}
bool GltfNode::save_external_material() {
    if(_material_path.empty()){
        _material_path=get_name()+".mat";
    }

    auto vfs = utils::FileHelper::vfs();
    if (!vfs) {
        return false;
    }
    bool save_to_directory = vfs->is_directory(_base_dir + _material_path);
    if (!save_to_directory) {
        std::string lower_path = _material_path;
        std::transform(lower_path.begin(), lower_path.end(), lower_path.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        save_to_directory = lower_path.size() < 4 ||
                            lower_path.compare(lower_path.size() - 4, 4, ".mat") != 0;
    }

    if (save_to_directory) {
        vfs->create_directory(_base_dir + _material_path);
        bool ok = true;
        std::function<void(std::shared_ptr<Node>)> save_mat =
            [&](std::shared_ptr<Node> node) {
                auto node_m = node->get_component<sg::Material>();
                if (node_m) {
                    Json::Value mat = node_m->tojson();
                    mat["name"] = node->get_name();

                    std::string file_name = node->get_name();
                    for (char& c : file_name) {
                        if (c == '/' || c == '\\' || c == ':' || c == '*' ||
                            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
                            c = '_';
                        }
                    }
                    if (file_name.empty()) {
                        file_name = "material";
                    }

                    const std::string material_file =
                        _base_dir + _material_path + "/" + file_name + ".mat";
                    Json::StreamWriterBuilder writer;
                    std::string jsonString = Json::writeString(writer, mat);
                    if (!vfs->write_file(material_file, jsonString)) {
                        ok = false;
                    }
                }
                for (auto sub_node : node->children()) {
                    save_mat(sub_node);
                }
            };
        for (auto node : children()) {
            save_mat(node);
        }
        return ok;
    }

    Json::Value root(Json::objectValue); // 创建一个空的 JSON 对象
    Json::Value mats(Json::arrayValue); // 创建一个空的 JSON 数组
    std::function<void(std::shared_ptr<Node>,Json::Value&)> pass_mat=[&](std::shared_ptr<Node> node,Json::Value& mats_t){
        auto node_m= node->get_component<sg::Material>();
        if(node_m){
            Json::Value mat=node_m->tojson();
            mat["name"]=node->get_name();
            mats_t.append(mat);
        }
        for (auto sub_node: node->children())
        {
           pass_mat(sub_node,mats_t);
        }
    };
    for (auto node :children())
    {
        pass_mat(node,mats);
    }
   
    root["mats"]=mats;
    // 输出生成的 JSON 字符串
    Json::StreamWriterBuilder writer;
    std::string jsonString = Json::writeString(writer, root);
    return vfs->write_file(_base_dir + _material_path, jsonString);
}

GltfNode::~GltfNode() {
    if (_gltf_data) {
        cgltf_free(_gltf_data);
        _gltf_data = nullptr;
    }
}

bool GltfNode::parse_attribute(const cgltf_attribute& attribute, std::shared_ptr<Mesh> sg_mesh) {
    const cgltf_accessor* accessor = attribute.data;
    if (!accessor) {
        return true;
    }
    if (attribute.type == cgltf_attribute_type_color &&
        (accessor->component_type != cgltf_component_type_r_32f ||
         accessor->type != cgltf_type_vec4)) {
        // Normalized/integer vertex colors need a dedicated vertex format and
        // are skipped until that conversion path exists.
        return true;
    }
    if ((attribute.type == cgltf_attribute_type_position ||
         attribute.type == cgltf_attribute_type_normal ||
         attribute.type == cgltf_attribute_type_texcoord) &&
        accessor->component_type != cgltf_component_type_r_32f) {
        // Quantized attributes are not yet converted to engine float layouts.
        return true;
    }
    rhi::VertexAttribute sg_attri_type;
    switch(attribute.type) {
        case cgltf_attribute_type_position:
            sg_attri_type = rhi::VertexAttribute::Position;
            break;
        case cgltf_attribute_type_normal:
            sg_attri_type = rhi::VertexAttribute::Normal;
            break;
        case cgltf_attribute_type_texcoord:
            if (attribute.index == 0) {
                sg_attri_type = rhi::VertexAttribute::UV;
            } else if (attribute.index == 1) {
                sg_attri_type = rhi::VertexAttribute::UV2;
            } else {
                return true;
            }
            break;
        case cgltf_attribute_type_color:
            if (attribute.index != 0) {
                return true;
            }
            sg_attri_type = rhi::VertexAttribute::Color;
            break;
        case cgltf_attribute_type_tangent:
            // Tangents are not consumed by the built-in material shader.
            return true;
        case cgltf_attribute_type_joints:
            if (attribute.index != 0) {
                return true;
            }
            if (attribute.data->component_type == cgltf_component_type_r_8u) {
                sg_attri_type = rhi::VertexAttribute::Joint8;
            }
            else {
                sg_attri_type = rhi::VertexAttribute::Joint16;
            }
            break;
        case cgltf_attribute_type_weights:
            if (attribute.index != 0) {
                return true;
            }
            sg_attri_type = rhi::VertexAttribute::Weight;
            break;
        default:
            sg_attri_type = rhi::VertexAttribute::None;
            break;
    }

    // unsupport attribute
    if (sg_attri_type == rhi::VertexAttribute::None) {
        return true;
    }
    if (_buf_view_idx_map.find(attribute.data->buffer_view) == _buf_view_idx_map.end()) {
        _buf_view_idx_map.insert(std::make_pair(attribute.data->buffer_view, _buf_view_idx_map.size()));
        _vertex_attrs.emplace_back(std::vector<VertexAttribute>());
    }

    uint32_t idx = _buf_view_idx_map[attribute.data->buffer_view];

    VertexAttribute vtx_attr(attribute.data->stride, attribute.data->offset, sg_attri_type);
    _vertex_attrs[idx].emplace_back(vtx_attr);
    return true;
}

const uint8_t* GltfNode::buffer_data(const cgltf_buffer* buffer) const {
    if (!buffer || !buffer->data) {
        return nullptr;
    }
    return static_cast<const uint8_t*>(buffer->data);
}

StaticMesh::MeshBuffer GltfNode::get_mesh_buffer(const cgltf_buffer_view *buf_view) {
    StaticMesh::MeshBuffer mesh_buf{};
    if (!buf_view || !buf_view->buffer) {
        return mesh_buf;
    }
    const uint8_t* data = buffer_data(buf_view->buffer);
    if (!data || buf_view->offset + buf_view->size > buf_view->buffer->size) {
        return mesh_buf;
    }
    mesh_buf.len = static_cast<uint32_t>(buf_view->size);
    mesh_buf.ptr = reinterpret_cast<const char*>(data + buf_view->offset);
    return mesh_buf;
}

std::shared_ptr<Texture> GltfNode::get_fallback_texture() {
    if (!_fallback_texture) {
        auto texture = std::make_shared<SingleLayerTexture>(
            1, 1, 1, rhi::ColorFormat::R8G8B8A8_SRGB,
            rhi::TextureType::Texture2D, 1, 1, true);
        const unsigned char white_pixel[4] = {255, 255, 255, 255};
        texture->update_content(white_pixel, 4, 0, 0, 4);
        _fallback_texture = texture;
    }
    return _fallback_texture;
}

void GltfNode::register_skin_node(const cgltf_node* gltf_node,
                                  const std::shared_ptr<sg::Node>& renderable_node) {
    if (!gltf_node || !gltf_node->skin || !renderable_node || !_gltf_data) {
        return;
    }
    for (uint32_t i = 0; i < _gltf_data->skins_count; ++i) {
        if (&_gltf_data->skins[i] == gltf_node->skin) {
            if (i < _skin_nodes_arr.size()) {
                _skin_nodes_arr[i].emplace_back(renderable_node);
            }
            return;
        }
    }
}

bool GltfNode::append_synthetic_attribute(std::shared_ptr<StaticMesh> sg_mesh,
                                          VertexAttribute attribute,
                                          uint32_t vertex_count,
                                          const float* values,
                                          uint32_t value_count) {
    if (!sg_mesh || !values || value_count == 0 || vertex_count == 0) {
        return false;
    }
    const uint32_t stride = value_count * sizeof(float);
    attribute.stride = stride;
    attribute.offset = 0;
    auto data = std::make_shared<std::vector<uint8_t>>(
        static_cast<size_t>(stride) * vertex_count, 0);
    for (uint32_t i = 0; i < vertex_count; ++i) {
        std::memcpy(data->data() + static_cast<size_t>(i) * stride,
                    values, stride);
    }
    _owned_buffers.emplace_back(data);
    _vertex_attrs.emplace_back(std::vector<VertexAttribute>{attribute});
    sg_mesh->add_vtx_mesh_buffer(StaticMesh::MeshBuffer{
        reinterpret_cast<const char*>(data->data()),
        static_cast<uint32_t>(data->size())});
    return true;
}

bool GltfNode::try_parse_mesh(const cgltf_node *gltf_node, std::shared_ptr<Node> sg_node) {
    const cgltf_mesh* mesh = gltf_node ? gltf_node->mesh : nullptr;
    if (!mesh) {
        return true;
    }
    if (mesh->primitives_count == 0 || !mesh->primitives) {
        _error = "mesh has no primitives";
        return false;
    }

    auto parse_primitive = [&](const cgltf_primitive& primitive,
                               uint32_t primitive_index,
                               const std::shared_ptr<Node>& target) -> bool {
        const cgltf_primitive_type mode = primitive.type;
        if (mode != cgltf_primitive_type_triangles &&
            mode != cgltf_primitive_type_triangle_strip &&
            mode != cgltf_primitive_type_triangle_fan) {
            // Points and lines are not supported by the current triangle
            // rasterization pipeline; skip them instead of rejecting a model
            // that also contains renderable triangles.
            return true;
        }
        _buf_view_idx_map.clear();
        _vertex_attrs.clear();
        _cgltf_indice.clear();

        auto sg_mesh = target->add_component<StaticMesh>();
        bool has_position = false;
        bool has_normal = false;
        bool has_uv = false;
        bool has_uv1 = false;
        bool has_color = false;
        uint32_t vertex_count = 0;

        for (uint32_t j = 0; j < primitive.attributes_count; ++j) {
            const cgltf_attribute& attribute = primitive.attributes[j];
            if (attribute.type == cgltf_attribute_type_position) {
                has_position = true;
                vertex_count = static_cast<uint32_t>(attribute.data->count);
            } else if (attribute.type == cgltf_attribute_type_normal) {
                has_normal = true;
            } else if (attribute.type == cgltf_attribute_type_texcoord && attribute.index == 0) {
                has_uv = true;
            } else if (attribute.type == cgltf_attribute_type_texcoord && attribute.index == 1) {
                has_uv1 = true;
            }
            if (!parse_attribute(attribute, sg_mesh)) {
                _error = "failed to parse vertex attribute";
                return false;
            }
        }
        if (!has_position || vertex_count == 0) {
            _error = "primitive has no POSITION data";
            return false;
        }
        has_color = false;
        for (const auto& attrs : _vertex_attrs) {
            for (const auto& attr : attrs) {
                if (attr.type == rhi::VertexAttribute::Color) {
                    has_color = true;
                    break;
                }
            }
            if (has_color) {
                break;
            }
        }

        add_vtx_bufs(sg_mesh);

        if (!has_normal) {
            const float default_normal[3] = {0.0f, 1.0f, 0.0f};
            if (!append_synthetic_attribute(sg_mesh,
                    VertexAttribute(sizeof(float) * 3, 0, rhi::VertexAttribute::Normal),
                    vertex_count, default_normal, 3)) {
                _error = "failed to synthesize NORMAL attribute";
                return false;
            }
        }
        if (!has_uv) {
            const float default_uv[2] = {0.0f, 0.0f};
            if (!append_synthetic_attribute(sg_mesh,
                    VertexAttribute(sizeof(float) * 2, 0, rhi::VertexAttribute::UV),
                    vertex_count, default_uv, 2)) {
                _error = "failed to synthesize TEXCOORD_0 attribute";
                return false;
            }
        }
        if (!has_uv1) {
            const float default_uv1[2] = {0.0f, 0.0f};
            if (!append_synthetic_attribute(sg_mesh,
                    VertexAttribute(sizeof(float) * 2, 0, rhi::VertexAttribute::UV2),
                    vertex_count, default_uv1, 2)) {
                _error = "failed to synthesize TEXCOORD_1 attribute";
                return false;
            }
        }
        sg_mesh->set_vtx_attrs(_vertex_attrs);

        auto read_index_values = [&](const cgltf_accessor* accessor,
                                     std::vector<uint32_t>& values) -> bool {
            if (!accessor || !accessor->buffer_view || !accessor->buffer_view->buffer) {
                return false;
            }
            const uint8_t* base = buffer_data(accessor->buffer_view->buffer);
            if (!base) {
                return false;
            }
            const uint64_t start = static_cast<uint64_t>(accessor->buffer_view->offset) +
                                   static_cast<uint64_t>(accessor->offset);
            if (start > accessor->buffer_view->buffer->size) {
                return false;
            }
            const uint32_t component_size =
                accessor->component_type == cgltf_component_type_r_8u ? 1 :
                accessor->component_type == cgltf_component_type_r_16u ? 2 :
                accessor->component_type == cgltf_component_type_r_32u ? 4 : 0;
            if (component_size == 0) {
                return false;
            }
            const uint32_t stride = accessor->stride
                ? static_cast<uint32_t>(accessor->stride) : component_size;
            const uint64_t required = start +
                static_cast<uint64_t>(stride) * (accessor->count ? accessor->count - 1 : 0) +
                component_size;
            if (required > accessor->buffer_view->buffer->size) {
                return false;
            }
            values.resize(accessor->count);
            const uint8_t* ptr = base + start;
            for (cgltf_size i = 0; i < accessor->count; ++i) {
                const uint8_t* item = ptr + static_cast<size_t>(i) * stride;
                switch (accessor->component_type) {
                    case cgltf_component_type_r_8u:
                        values[i] = *item;
                        break;
                    case cgltf_component_type_r_16u: {
                        uint16_t value = 0;
                        std::memcpy(&value, item, sizeof(value));
                        values[i] = value;
                        break;
                    }
                    case cgltf_component_type_r_32u: {
                        uint32_t value = 0;
                        std::memcpy(&value, item, sizeof(value));
                        values[i] = value;
                        break;
                    }
                    default:
                        return false;
                }
            }
            return true;
        };

        auto make_index_buffer = [&](const std::vector<uint32_t>& values,
                                     rhi::IndexFormat format,
                                     StaticMesh::MeshBuffer& out_buffer) -> bool {
            if (values.empty()) {
                return false;
            }
            auto bytes = std::make_shared<std::vector<uint8_t>>();
            if (format == rhi::IndexFormat::UINT16) {
                for (uint32_t value : values) {
                    if (value > std::numeric_limits<uint16_t>::max()) {
                        _error = "index value exceeds uint16 range";
                        return false;
                    }
                }
                bytes->resize(values.size() * sizeof(uint16_t));
                auto* dst = reinterpret_cast<uint16_t*>(bytes->data());
                for (size_t i = 0; i < values.size(); ++i) {
                    dst[i] = static_cast<uint16_t>(values[i]);
                }
            } else {
                bytes->resize(values.size() * sizeof(uint32_t));
                std::memcpy(bytes->data(), values.data(), bytes->size());
            }
            _owned_buffers.emplace_back(bytes);
            out_buffer.ptr = reinterpret_cast<const char*>(bytes->data());
            out_buffer.len = static_cast<uint32_t>(bytes->size());
            return true;
        };

        StaticMesh::MeshBuffer index_buffer{};
        uint32_t index_count = 0;
        rhi::IndexFormat index_format = rhi::IndexFormat::UINT16;
        bool index_buffer_ready = false;

        if (mode == cgltf_primitive_type_triangles && primitive.indices != nullptr) {
            const cgltf_accessor* accessor = primitive.indices;
            if (!accessor->buffer_view || !accessor->buffer_view->buffer) {
                _error = "index accessor has no buffer view";
                return false;
            }
            const cgltf_component_type component_type = accessor->component_type;
            if (component_type == cgltf_component_type_r_16u ||
                component_type == cgltf_component_type_r_32u) {
                index_buffer = get_mesh_buffer(accessor->buffer_view);
                const uint64_t offset = static_cast<uint64_t>(accessor->offset);
                const uint32_t component_size =
                    component_type == cgltf_component_type_r_16u ? 2 : 4;
                if (index_buffer.ptr == nullptr || index_buffer.len < offset +
                        static_cast<uint64_t>(accessor->count) * component_size) {
                    _error = "index buffer out of range";
                    return false;
                }
                index_buffer.ptr += offset;
                index_buffer.len = static_cast<uint32_t>(
                    static_cast<uint64_t>(accessor->count) * component_size);
                index_count = static_cast<uint32_t>(accessor->count);
                index_format = component_type == cgltf_component_type_r_16u
                    ? rhi::IndexFormat::UINT16 : rhi::IndexFormat::UINT32;
                index_buffer_ready = true;
            } else if (component_type == cgltf_component_type_r_8u) {
                std::vector<uint32_t> values;
                if (!read_index_values(accessor, values)) {
                    _error = "failed to read uint8 index buffer";
                    return false;
                }
                index_format = rhi::IndexFormat::UINT16;
                if (!make_index_buffer(values, index_format, index_buffer)) {
                    _error = "failed to convert uint8 indices";
                    return false;
                }
                index_count = static_cast<uint32_t>(values.size());
                index_buffer_ready = true;
            } else {
                _error = "unsupported index component type";
                return false;
            }
        } else {
            std::vector<uint32_t> source_indices;
            if (primitive.indices != nullptr) {
                if (!read_index_values(primitive.indices, source_indices)) {
                    _error = "failed to read index accessor";
                    return false;
                }
            } else {
                source_indices.resize(vertex_count);
                for (uint32_t i = 0; i < vertex_count; ++i) {
                    source_indices[i] = i;
                }
            }

            std::vector<uint32_t> triangles;
            if (mode == cgltf_primitive_type_triangles) {
                const size_t drawable = source_indices.size() - (source_indices.size() % 3);
                triangles.assign(source_indices.begin(), source_indices.begin() + drawable);
            } else if (mode == cgltf_primitive_type_triangle_strip) {
                if (source_indices.size() >= 3) {
                    triangles.reserve((source_indices.size() - 2) * 3);
                    for (size_t i = 0; i + 2 < source_indices.size(); ++i) {
                        if ((i & 1u) == 0) {
                            triangles.push_back(source_indices[i]);
                            triangles.push_back(source_indices[i + 1]);
                            triangles.push_back(source_indices[i + 2]);
                        } else {
                            triangles.push_back(source_indices[i + 1]);
                            triangles.push_back(source_indices[i]);
                            triangles.push_back(source_indices[i + 2]);
                        }
                    }
                }
            } else {
                if (source_indices.size() >= 3) {
                    triangles.reserve((source_indices.size() - 2) * 3);
                    for (size_t i = 0; i + 2 < source_indices.size(); ++i) {
                        triangles.push_back(source_indices[0]);
                        triangles.push_back(source_indices[i + 1]);
                        triangles.push_back(source_indices[i + 2]);
                    }
                }
            }
            if (triangles.empty()) {
                _error = "primitive has no drawable triangles";
                return false;
            }
            index_format = primitive.indices != nullptr
                ? ((primitive.indices->component_type == cgltf_component_type_r_32u)
                    ? rhi::IndexFormat::UINT32 : rhi::IndexFormat::UINT16)
                : (vertex_count > std::numeric_limits<uint16_t>::max()
                    ? rhi::IndexFormat::UINT32 : rhi::IndexFormat::UINT16);
            if (!make_index_buffer(triangles, index_format, index_buffer)) {
                _error = "failed to generate index buffer";
                return false;
            }
            index_count = static_cast<uint32_t>(triangles.size());
            index_buffer_ready = true;
        }

        if (!index_buffer_ready) {
            return false;
        }
        sg_mesh->set_indice_mesh_buffer(index_buffer);
        sg_mesh->set_indice_count(index_count);
        sg_mesh->set_index_format(index_format);
        sg_mesh->compute_local_bounds();

        if (!try_parse_material(primitive.material, target)) {
            return false;
        }
        auto material = target->get_component<Material>();
        if (material && has_color) {
            material->set_color_enabled(true);
        }
        register_skin_node(gltf_node, target);
        return true;
    };

    if (mesh->primitives_count == 1) {
        return parse_primitive(mesh->primitives[0], 0, sg_node);
    }
    for (uint32_t i = 0; i < mesh->primitives_count; ++i) {
        std::stringstream name;
        name << create_sub_node_name(get_node_idx(gltf_node))
             << "_primitive_" << i;
        auto primitive_node = sg_node->add_child(name.str());
        if (!parse_primitive(mesh->primitives[i], i, primitive_node)) {
            return false;
        }
    }
    return true;
}

void GltfNode::add_vtx_bufs(std::shared_ptr<StaticMesh> sg_mesh) {
    std::vector<cgltf_buffer_view*> buf_views(_vertex_attrs.size(), nullptr);
    for (const auto& pair : _buf_view_idx_map) {
        if (pair.second < buf_views.size()) {
            buf_views[pair.second] = pair.first;
        }
    }

    std::vector<std::vector<VertexAttribute>> new_attrs;
    std::vector<StaticMesh::MeshBuffer> new_buffers;

    for (size_t i = 0; i < _vertex_attrs.size(); ++i) {
        cgltf_buffer_view* view = i < buf_views.size() ? buf_views[i] : nullptr;
        if (!view) {
            continue;
        }
        const uint32_t stride = view->stride ? static_cast<uint32_t>(view->stride) : 1u;
        const StaticMesh::MeshBuffer full_buffer = get_mesh_buffer(view);
        if (!full_buffer.ptr) {
            _error = "vertex buffer view is missing";
            return;
        }

        std::vector<VertexAttribute> stable_attrs;
        std::vector<StaticMesh::MeshBuffer> split_buffers;
        for (const VertexAttribute& original : _vertex_attrs[i]) {
            VertexAttribute attr = original;
            const bool needs_split = attr.offset > 0 &&
                (attr.offset >= stride || attr.offset > 2047u);
            if (!needs_split) {
                stable_attrs.push_back(attr);
                continue;
            }
            if (attr.offset >= full_buffer.len) {
                _error = "vertex attribute offset is out of range";
                return;
            }
            StaticMesh::MeshBuffer split = full_buffer;
            split.ptr += attr.offset;
            split.len -= attr.offset;
            attr.offset = 0;
            new_attrs.emplace_back(std::vector<VertexAttribute>{attr});
            new_buffers.emplace_back(split);
        }
        if (!stable_attrs.empty()) {
            new_attrs.emplace_back(std::move(stable_attrs));
            new_buffers.emplace_back(full_buffer);
        }
    }

    _vertex_attrs = std::move(new_attrs);
    for (const auto& buffer : new_buffers) {
        sg_mesh->add_vtx_mesh_buffer(buffer);
    }
}

bool GltfNode::try_parse_transform(const cgltf_node *gltf_node, std::shared_ptr<Node> sg_node) {

    std::shared_ptr<Transform> transform = sg_node->get_component<Transform>();
    if (gltf_node->has_rotation) {
        transform->set_rotation(glm::quat(
                gltf_node->rotation[3], gltf_node->rotation[0],
                gltf_node->rotation[1], gltf_node->rotation[2]));
    }

    if (gltf_node->has_scale) {
        transform->set_scale(glm::vec3(gltf_node->scale[0], gltf_node->scale[1], gltf_node->scale[2]));
    }

    if (gltf_node->has_translation) {
        transform->set_translation(glm::vec3(gltf_node->translation[0],
                                             gltf_node->translation[1], gltf_node->translation[2]));
    }

    if (gltf_node->has_matrix) {
        const float* ptr = gltf_node->matrix;
        glm::mat4 mat = glm::mat4(
                glm::vec4(ptr[0], ptr[1], ptr[2], ptr[3]),
                glm::vec4(ptr[4], ptr[5], ptr[6], ptr[7]),
                glm::vec4(ptr[8], ptr[9], ptr[10], ptr[11]),
                glm::vec4(ptr[12], ptr[13], ptr[14], ptr[15]));
        transform->set_matrix(mat);
    }
    return true;
}

void GltfNode::parse_skin(const cgltf_skin &skin, std::shared_ptr<sg::Skin> sg_skin) {
    if (!skin.inverse_bind_matrices || !skin.inverse_bind_matrices->buffer_view ||
        !skin.inverse_bind_matrices->buffer_view->buffer) {
        _error = "skin has no inverse bind matrices";
        return;
    }
    const cgltf_accessor* ibm = skin.inverse_bind_matrices;
    const cgltf_buffer_view* view = ibm->buffer_view;
    const uint8_t* base = buffer_data(view->buffer);
    const uint64_t offset = static_cast<uint64_t>(ibm->offset) +
                            static_cast<uint64_t>(view->offset);
    const uint32_t size = static_cast<uint32_t>(ibm->stride * ibm->count);
    if (!base || offset + size > view->buffer->size) {
        _error = "skin inverse bind matrices are out of range";
        return;
    }
    uint8_t* data_ptr = const_cast<uint8_t*>(base + offset);
    sg_skin->set_inverse_bind_mats_info(data_ptr, size);

    std::vector<std::shared_ptr<sg::Node>> joint_nodes;
    for (uint32_t idx = 0; idx < skin.joints_count; idx++) {
        std::string node_name = create_sub_node_name(get_node_idx(skin.joints[idx]));
        auto node = find_node(node_name);
        if (!node) {
            continue;
        }
        node->set_is_joint(true);
        joint_nodes.emplace_back(node);
    }
    sg_skin->set_joint_nodes(joint_nodes);
}

bool GltfNode::try_parse_skins() {
    if (!_gltf_data->skins_count) {
        return true;
    }

    for (uint32_t i = 0; i < _gltf_data->skins_count; i++) {
        const cgltf_skin& skin = _gltf_data->skins[i];

        for (uint32_t j = 0; j < _skin_nodes_arr[i].size(); j++) {
            std::shared_ptr<sg::Skin> sg_skin = _skin_nodes_arr[i][j]->add_component<sg::Skin>();
            parse_skin(skin, sg_skin);
            auto mat = _skin_nodes_arr[i][j]->get_component<Material>();
            if (!mat) {
                mat = _skin_nodes_arr[i][j]->add_component<Material>();
            }
            mat->set_skin_enabled(true);
        }
    }

    return true;
}

bool GltfNode::try_parse_weight(const cgltf_node *gltf_node, std::shared_ptr<Node> sg_node) {
    return true;
}

bool GltfNode::try_parse_material(const cgltf_material *gltf_material, std::shared_ptr<Node> sg_node) {
    if (!gltf_material) {
        auto sg_material = sg_node->add_component<Material>();
        sg_material->set_light_enabled(true);
        sg_material->set_environment_enabled(false);
        // glTF materials default to single-sided (doubleSided = false).
        sg_material->set_cull_mode(2);
        sg_material->set_two_sided_enabled(false);
        sg_node->set_rendering_side(RENDERING_FRONT_SIDE);
        sg_material->update_texture(TEXTURE_TYPE_DIFFUSE, get_fallback_texture());
        return true;
    }

    std::shared_ptr<Material> sg_material = sg_node->add_component<Material>();
    sg_material->set_light_enabled(!gltf_material->unlit);
    sg_material->set_environment_enabled(false);

    const cgltf_float* base_color_factor = gltf_material->pbr_metallic_roughness.base_color_factor;
    sg_material->set_base_color_factor(glm::vec4(base_color_factor[0], base_color_factor[1],
                                                 base_color_factor[2], base_color_factor[3]));

    // cgltf zero-initializes omitted emissiveFactor to the glTF default [0,0,0].
    const cgltf_float* emissive_factor = gltf_material->emissive_factor;
    sg_material->set_emissive_color(glm::vec4(emissive_factor[0], emissive_factor[1],
                                              emissive_factor[2], 1.0f));

    // cgltf initializes omitted metallic/roughness factors to the glTF default 1.0.
    Material::PbrParams pbr_params;
    pbr_params.metallic = gltf_material->pbr_metallic_roughness.metallic_factor;
    pbr_params.roughness = gltf_material->pbr_metallic_roughness.roughness_factor;
    sg_material->set_pbr_params(pbr_params);

    if (gltf_material->alpha_mode == cgltf_alpha_mode_blend) {
        // BLEND goes through the sorted transparent pass without depth writes
        // so overlapping transparent surfaces composite correctly.
        sg_material->set_transparent_enabled(true);
        sg_material->set_blend_enabled(true);
        sg_material->set_depth_write_enabled(false);
    } else if (gltf_material->alpha_mode == cgltf_alpha_mode_mask) {
        // MASK is alpha-tested in the opaque queue: no blending, depth writes on.
        sg_material->set_transparent_enabled(false);
        sg_material->set_blend_enabled(false);
        sg_material->set_alpha_mask_enabled(true);
        sg_material->set_alpha_cutoff(gltf_material->alpha_cutoff);
        sg_material->set_depth_write_enabled(true);
    } else {
        // OPAQUE stays in the opaque queue with blending disabled.
        sg_material->set_transparent_enabled(false);
        sg_material->set_blend_enabled(false);
        sg_material->set_depth_write_enabled(true);
    }
    sg_material->set_cull_mode(gltf_material->double_sided ? 0 : 2);
    // Enable the shader-side back-face normal flip for doubleSided materials;
    // explicit single-sided materials keep it disabled.
    sg_material->set_two_sided_enabled(gltf_material->double_sided);
    // Track glTF doubleSided on the renderable node so the transparent
    // categorization can route it to the two-pass double-sided transparent
    // queue.
    sg_node->set_rendering_side(gltf_material->double_sided
        ? RENDERING_DOUBLE_SIDE : RENDERING_FRONT_SIDE);

    cgltf_texture* gltf_tex = gltf_material->pbr_metallic_roughness.base_color_texture.texture;
    if (gltf_tex) {
        auto sg_diff_tex = get_texture(gltf_tex);
        if (!sg_diff_tex) {
            if (_error.empty()) {
                _error = "failed to load base color texture";
            }
            return false;
        }
        sg_material->update_texture(TEXTURE_TYPE_DIFFUSE, sg_diff_tex);
    } else {
        sg_material->update_texture(TEXTURE_TYPE_DIFFUSE, get_fallback_texture());
    }

    // LittlestTokyo's emissiveTexture uses TEXCOORD_0, matching the engine's
    // current UV0-only material pipeline.
    cgltf_texture* gltf_emissive_tex = gltf_material->emissive_texture.texture;
    if (gltf_emissive_tex) {
        auto sg_emissive_tex = get_texture(gltf_emissive_tex);
        if (!sg_emissive_tex) {
            if (_error.empty()) {
                _error = "failed to load emissive texture";
            }
            return false;
        }
        sg_material->update_texture(TEXTURE_TYPE_EMISSIVE, sg_emissive_tex);
    }

    const cgltf_texture_view& occlusion_view = gltf_material->occlusion_texture;
    sg_material->set_occlusion_strength(occlusion_view.scale);
    if (occlusion_view.texcoord == 1) {
        sg_material->set_occlusion_uv1(true);
        sg_material->set_uv1_enabled(true);
    } else {
        sg_material->set_occlusion_uv1(false);
    }
    if (occlusion_view.texture) {
        auto sg_occlusion_tex = get_texture(occlusion_view.texture);
        if (!sg_occlusion_tex) {
            if (_error.empty()) {
                _error = "failed to load occlusion texture";
            }
            return false;
        }
        sg_material->update_texture(TEXTURE_TYPE_OCCLUSION, sg_occlusion_tex);
    }

    return true;
}

bool GltfNode::parse_node(const cgltf_node *gltf_node, std::shared_ptr<Node> sg_node) {

    // parse children nodes
    for (uint32_t i = 0; i < gltf_node->children_count; i++) {
        std::string sub_node_name = create_sub_node_name(get_node_idx(gltf_node->children[i]));
        std::shared_ptr<Node> child_node = std::make_shared<Node>(sub_node_name);
        if (!parse_node(gltf_node->children[i], child_node)) {
            return false;
        }
        sg_node->add_child(child_node);
    }
    if (!try_parse_mesh(gltf_node, sg_node)) {
        return false;
    }
    try_parse_transform(gltf_node, sg_node);
    // try_parse_skin(gltf_node, sg_node);
    try_parse_animations(gltf_node, sg_node);
    return true;
}

bool GltfNode::parse_scene(const cgltf_scene* scene) {
    if (!scene) {
        return false;
    }

    if (_gltf_data->skins_count > 0) {
        _skin_nodes_arr = std::vector<std::vector<std::shared_ptr<sg::Node>>>(
                _gltf_data->skins_count, std::vector<std::shared_ptr<sg::Node>>());
    }
    for (uint32_t i = 0; i < scene->nodes_count; i++) {
        std::string node_name = create_sub_node_name(get_node_idx(scene->nodes[i]));
        if (find_node(node_name)) {
            continue;
        }
        std::shared_ptr<Node> node = std::make_shared<Node>(node_name);
              if (!parse_node(scene->nodes[i], node)) {
            return false;
        }
        add_child(node);
    }

    try_parse_skins();
    return true;
}

bool GltfNode::parse_gltf(const std::string& path) {
    auto vfs = utils::FileHelper::vfs();
    if (!vfs || !vfs->try_load_content(path, _gltf_file_data) ||
        _gltf_file_data.empty()) {
        _error = "failed to read glTF file";
        return false;
    }

    cgltf_options options{};
    options.file.read = &cgltf_read_file;
    options.file.release = &cgltf_release_file;

    cgltf_result ret = cgltf_parse(&options, _gltf_file_data.data(),
                                   _gltf_file_data.size(), &_gltf_data);
    if (ret != cgltf_result_success) {
        _error = std::string("cgltf_parse failed: ") + cgltf_result_name(ret);
        return false;
    }

    ret = cgltf_load_buffers(&options, _gltf_data, _base_dir.c_str());
    if (ret != cgltf_result_success) {
        _error = std::string("cgltf_load_buffers failed: ") + cgltf_result_name(ret);
        return false;
    }

    for (cgltf_size i = 0; i < _gltf_data->extensions_required_count; ++i) {
        const char* extension = _gltf_data->extensions_required[i];
        if (is_unsupported_required_extension(extension)) {
            _error = std::string("unsupported required extension: ") + extension;
            return false;
        }
    }

    const cgltf_scene* scene = _gltf_data->scene;
    if (!scene && _gltf_data->scenes_count > 0) {
        scene = &_gltf_data->scenes[0];
    }
    if (!scene) {
        _error = "glTF has no scene";
        return false;
    }
    if (!parse_scene(scene)) {
        if (_error.empty()) {
            _error = "failed to parse glTF scene";
        }
        return false;
    }
    return true;
}

void GltfNode::try_parse_animations(const cgltf_node* node, std::shared_ptr<sg::Node> sg_node) {
    if (_gltf_data->animations_count <= 0) {
        return;
    }

    std::vector<std::vector<cgltf_animation_channel>> channels(_gltf_data->animations_count, std::vector<cgltf_animation_channel>());
    for (uint32_t i = 0; i < _gltf_data->animations_count; i++) {
        const cgltf_animation& animation = _gltf_data->animations[i];
        for (uint32_t j = 0; j < animation.channels_count; j++) {
            const cgltf_animation_channel & channel = animation.channels[j];
            if (channel.target_node != node) {
                continue;
            }
            channels[i].emplace_back(channel);
        }
    }

    auto animation_mgr = sg_node->get_component<AnimationManager>();
    if (!animation_mgr) {
        animation_mgr = sg_node->add_component<AnimationManager>();
        animation_mgr = sg_node->get_component<AnimationManager>();
    }
    for (uint32_t i = 0; i < channels.size(); i++) {
        if (channels[i].size() == 0) {
            continue;
        }
        std::string animation_name = "";
        if (_gltf_data->animations[i].name != nullptr) {
            animation_name = _gltf_data->animations[i].name;
        }
        auto animation = std::make_shared<Animation>(animation_name);
        animation_mgr->add_animation(i, animation);
        for (uint32_t j = 0; j < channels[i].size(); j++) {
            const cgltf_animation_channel  channel = channels[i][j];
            std::shared_ptr<AnimationChannel> sg_channel = std::make_shared<AnimationChannel>();
            parse_animation_channel(channel, sg_channel);
            animation->add_channel(sg_channel);
        }
    }
}

void GltfNode::parse_animation_channel(const cgltf_animation_channel& channel,
                             std::shared_ptr<AnimationChannel> sg_channel) {
    switch (channel.target_path) {
        case cgltf_animation_path_type_translation:
            sg_channel->set_type(ANIMATION_CHANNEL_TYPE_TRANSLATION);
            break;
        case cgltf_animation_path_type_rotation:
            sg_channel->set_type(ANIMATION_CHANNEL_TYPE_ROTATION);
            break;
        case cgltf_animation_path_type_scale:
            sg_channel->set_type(ANIMATION_CHANNEL_TYPE_SCALE);
            break;
        case cgltf_animation_path_type_weights:
            sg_channel->set_type(ANIMATION_CHANNEL_TYPE_WEIGHT);
            break;
        default:
            sg_channel->set_type(ANIMATION_CHANNEL_TYPE_NONE);
            break;
    }

    switch (channel.sampler->interpolation) {
        case cgltf_interpolation_type_linear:
            sg_channel->set_interpolation_type(ANIMATION_INTERPOLATION_TYPE_LINEAR);
            break;
        case cgltf_interpolation_type_step:
            sg_channel->set_interpolation_type(ANIMATION_INTERPOLATION_TYPE_STEP);
            break;
        case cgltf_interpolation_type_cubic_spline:
            sg_channel->set_interpolation_type(ANIMATION_INTERPOLATION_TYPE_CUBIC_SPLINE);
            break;
        default:
            sg_channel->set_interpolation_type(ANIMATION_INTERPOLATION_TYPE_NONE);
            break;
    }


    auto input = channel.sampler->input;
    const uint8_t* input_data = input && input->buffer_view
        ? buffer_data(input->buffer_view->buffer) : nullptr;
    if (!input_data) {
        _error = "animation input buffer is missing";
        return;
    }
    const uint64_t input_offset = static_cast<uint64_t>(input->offset) +
                                  static_cast<uint64_t>(input->buffer_view->offset);
    const uint64_t input_size = static_cast<uint64_t>(input->stride) * input->count;
    if (input_offset + input_size > input->buffer_view->buffer->size) {
        _error = "animation input buffer is out of range";
        return;
    }
    sg_channel->set_input_buf(const_cast<uint8_t*>(input_data + input_offset),
                              static_cast<uint32_t>(input_size),
                              input->stride, input->count);

    auto output = channel.sampler->output;
    const uint8_t* output_data = output && output->buffer_view
        ? buffer_data(output->buffer_view->buffer) : nullptr;
    if (!output_data) {
        _error = "animation output buffer is missing";
        return;
    }
    const uint64_t output_offset = static_cast<uint64_t>(output->offset) +
                                   static_cast<uint64_t>(output->buffer_view->offset);
    const uint64_t output_size = static_cast<uint64_t>(output->stride) * output->count;
    if (output_offset + output_size > output->buffer_view->buffer->size) {
        _error = "animation output buffer is out of range";
        return;
    }
    sg_channel->set_output_buf(const_cast<uint8_t*>(output_data + output_offset),
                               static_cast<uint32_t>(output_size),
                               output->stride, output->count);
}

std::string GltfNode::create_sub_node_name(uint32_t idx) {
    auto sub_node = _gltf_data->nodes[idx];
    std::stringstream ss;

    if (sub_node.name) {
        ss << sub_node.name;
    }
    else {
        ss << get_name() << "_";
        ss << idx;
    }
    return ss.str();
}

uint32_t GltfNode::get_node_idx(const cgltf_node *node) {
    uint32_t idx = 0;
    for (; idx < _gltf_data->nodes_count; idx++) {
        if (&(_gltf_data->nodes[idx]) == node) {
            break;
        }
    }
    return idx;
}

std::shared_ptr<Texture> GltfNode::get_texture(cgltf_texture* gltf_tex) {
    if (!gltf_tex || !gltf_tex->image) {
        return nullptr;
    }
    cgltf_image* gltf_img = gltf_tex->image;
    const zr::sg::Texture::TextureSamplerConfig sampler_config =
        gltf_sampler_to_config(gltf_tex->sampler);
    std::stringstream key_stream;
    if (gltf_img->buffer_view) {
        key_stream << "buffer_view:" << static_cast<const void*>(gltf_img->buffer_view);
    } else if (gltf_img->uri) {
        key_stream << "uri:" << gltf_img->uri;
    } else {
        key_stream << "image:" << static_cast<const void*>(gltf_img);
    }
    // Sampler settings are part of the cache identity so the same image used
    // with different samplers produces distinct textures.
    key_stream << "|sampler:"
               << static_cast<int>(sampler_config.wrap_u) << ","
               << static_cast<int>(sampler_config.wrap_v) << ","
               << static_cast<int>(sampler_config.wrap_w) << ","
               << static_cast<int>(sampler_config.min_filter) << ","
               << static_cast<int>(sampler_config.mag_filter) << ","
               << static_cast<int>(sampler_config.mipmap_mode) << ","
               << sampler_config.min_mip_level << ","
               << sampler_config.max_mip_level;
    const std::string cache_key = key_stream.str();
    auto cached = _tex_map.find(cache_key);
    if (cached != _tex_map.end()) {
        return cached->second;
    }

    std::shared_ptr<Texture> texture;
    if (gltf_img->buffer_view) {
        const cgltf_buffer_view* view = gltf_img->buffer_view;
        const uint8_t* data = view->buffer ? buffer_data(view->buffer) : nullptr;
        if (!data || view->offset + view->size > view->buffer->size) {
            _error = "embedded image buffer view is out of range";
            _tex_map[cache_key] = nullptr;
            return nullptr;
        }
        texture = std::make_shared<SingleLayerTexture>(
            data + view->offset, static_cast<size_t>(view->size));
    } else if (gltf_img->uri && std::strncmp(gltf_img->uri, "data:", 5) == 0) {
        const char* comma = std::strchr(gltf_img->uri, ',');
        if (!comma || comma - gltf_img->uri < 7 ||
            std::strncmp(comma - 7, ";base64", 7) != 0) {
            _error = "unsupported data URI image encoding";
            _tex_map[cache_key] = nullptr;
            return nullptr;
        }
        std::vector<unsigned char> bytes;
        if (!decode_base64(comma + 1, std::strlen(comma + 1), bytes) || bytes.empty()) {
            _error = "failed to decode base64 image data";
            _tex_map[cache_key] = nullptr;
            return nullptr;
        }
        texture = std::make_shared<SingleLayerTexture>(
            bytes.data(), bytes.size());
    } else if (gltf_img->uri) {
        std::string uri = gltf_img->uri;
        cgltf_decode_uri(uri.data());
        const std::string path = _base_dir + uri;
        texture = std::make_shared<SingleLayerTexture>(path);
    } else {
        _error = "image has neither URI nor buffer view";
        _tex_map[cache_key] = nullptr;
        return nullptr;
    }

    if (!texture || !texture->is_valid()) {
        if (_error.empty()) {
            _error = "failed to decode image";
        }
        _tex_map[cache_key] = nullptr;
        return nullptr;
    }
    texture->set_sampler_config(sampler_config);
    if (texture->has_content()) {
        const auto& contents = texture->contents();
        if (texture->active_index() < contents.size() &&
            contents[texture->active_index()].st == rhi::TextureType::Texture2D) {
            // Request the full mip chain; only level 0 is uploaded and the
            // backend generates the remaining levels via blits.
            texture->set_mipmap_level_count(compute_full_mip_level_count(*texture));
        }
    }
    _tex_map[cache_key] = texture;
    return texture;
}


