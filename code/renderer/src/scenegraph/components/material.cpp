//
// Created by root on 2022/8/8.
//

#include <scenegraph/components/material.h>
#include <core/buffer.h>
#include <core/material_package.h>
#include <string.h>
#include <utils/file_helper.h>
#include <platform/virtual_file_system.h>
#include <iostream>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstring>

using namespace zr::sg;

namespace {
    uint64_t fnv1a(const std::string& text, uint64_t hash = 1469598103934665603ull) {
        for (unsigned char c : text) {
            hash ^= c;
            hash *= 1099511628211ull;
        }
        return hash;
    }

    MaterialParamType parse_param_type(const std::string& type) {
        if (type == "int") return MaterialParamType::Int;
        if (type == "vec2") return MaterialParamType::Vec2;
        if (type == "vec3") return MaterialParamType::Vec3;
        if (type == "vec4") return MaterialParamType::Vec4;
        if (type == "mat4") return MaterialParamType::Mat4;
        return MaterialParamType::Float;
    }

    uint32_t param_size(MaterialParamType type) {
        switch (type) {
            case MaterialParamType::Float:
            case MaterialParamType::Int:
                return 4;
            case MaterialParamType::Vec2:
                return 8;
            case MaterialParamType::Vec3:
                return 12;
            case MaterialParamType::Vec4:
                return 16;
            case MaterialParamType::Mat4:
                return 64;
            default:
                return 4;
        }
    }

    const char* param_type_name(MaterialParamType type) {
        switch (type) {
            case MaterialParamType::Int: return "int";
            case MaterialParamType::Vec2: return "vec2";
            case MaterialParamType::Vec3: return "vec3";
            case MaterialParamType::Vec4: return "vec4";
            case MaterialParamType::Mat4: return "mat4";
            default: return "float";
        }
    }

    uint32_t param_value_count(MaterialParamType type) {
        switch (type) {
            case MaterialParamType::Vec2: return 2;
            case MaterialParamType::Vec3: return 3;
            case MaterialParamType::Vec4: return 4;
            case MaterialParamType::Mat4: return 16;
            default: return 1;
        }
    }

    std::string get_file_stem(const std::string& path) {
        size_t slash = path.find_last_of("/\\");
        std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
        size_t dot = name.find_last_of('.');
        return dot == std::string::npos ? name : name.substr(0, dot);
    }
}

bool MaterialShaderDesc::operator<(const MaterialShaderDesc& other) const {
    if (is_custom != other.is_custom) return is_custom < other.is_custom;
    if (lit != other.lit) return lit < other.lit;
    if (builtin != other.builtin) return builtin < other.builtin;
    if (shader_key != other.shader_key) return shader_key < other.shader_key;
    if (shader_package != other.shader_package) {
        return shader_package < other.shader_package;
    }
    if (layout_hash != other.layout_hash) return layout_hash < other.layout_hash;
    if (param_block_size != other.param_block_size) return param_block_size < other.param_block_size;

    if (params.size() != other.params.size()) return params.size() < other.params.size();
    for (size_t i = 0; i < params.size(); ++i) {
        if (params[i].name != other.params[i].name) return params[i].name < other.params[i].name;
        if (params[i].type != other.params[i].type) return params[i].type < other.params[i].type;
        if (params[i].offset != other.params[i].offset) return params[i].offset < other.params[i].offset;
        if (params[i].size != other.params[i].size) return params[i].size < other.params[i].size;
    }

    if (textures.size() != other.textures.size()) return textures.size() < other.textures.size();
    for (size_t i = 0; i < textures.size(); ++i) {
        if (textures[i].name != other.textures[i].name) return textures[i].name < other.textures[i].name;
        if (textures[i].binding != other.textures[i].binding) return textures[i].binding < other.textures[i].binding;
    }
    return false;
}

std::type_index Material::get_type() const
{
    return std::type_index(typeid(Material));
}

void Material::update_texture(TextureType type, std::shared_ptr<Texture> tex)
{
    if (_texs.find(type) == _texs.end())
    {
        _texs.insert(std::make_pair(type, tex));
    }
    else
    {
        _texs[type] = tex;
    }

    if (type == TEXTURE_TYPE_DIFFUSE)
    {
        _ability.enable_texture = tex ? 1 : 0;
    }
    bump_version();
}

void Material::set_custom_shader(const std::string& vertex_shader_path,
                                 const std::string& fragment_shader_path,
                                 const std::string& shader_key,
                                 const std::string& shader_package) {
    _shader_desc.is_custom = true;
    _shader_desc.builtin = false;
    _shader_desc.vertex_shader_path = vertex_shader_path;
    _shader_desc.fragment_shader_path = fragment_shader_path;
    _shader_desc.shader_key = shader_key;
    _shader_desc.shader_package = shader_package;
    compute_custom_layout_hash();
    bump_version();
}

void Material::add_custom_param(const MaterialParam& param) {
    _shader_desc.builtin = false;
    _shader_desc.params.emplace_back(param);
    compute_custom_layout_hash();
    bump_version();
}

void Material::set_custom_texture(const std::string& name, uint32_t binding,
                                  std::shared_ptr<Texture> texture,
                                  const std::string& path) {
    if (binding < core::kCustomMaterialTextureBindingMin ||
        binding > core::kCustomMaterialTextureBindingMax) {
        std::cerr << "custom material texture binding out of range [21, 31]: "
                  << binding << std::endl;
        return;
    }
    if (core::is_engine_reserved_material_binding(binding)) {
        std::cerr << "custom material texture binding " << binding
                  << " is reserved by the engine" << std::endl;
        return;
    }
    _shader_desc.builtin = false;
    auto it = std::find_if(_shader_desc.textures.begin(), _shader_desc.textures.end(),
                           [&](const MaterialTextureSlot& slot) {
                               return slot.name == name;
                           });
    if (it == _shader_desc.textures.end()) {
        _shader_desc.textures.push_back({name, binding, texture, path});
    } else {
        it->binding = binding;
        it->texture = texture;
        if (!path.empty()) {
            it->path = path;
        }
    }
    compute_custom_layout_hash();
    bump_version();
}

void Material::set_custom_layout(const std::vector<MaterialParam>& params,
                                 uint32_t param_block_size) {
    _shader_desc.builtin = false;
    _shader_desc.params = params;
    _shader_desc.param_block_size = param_block_size;
    compute_custom_layout_hash();
    bump_version();
}

void Material::apply_builtin_shader(bool lit) {
    _shader_desc = MaterialShaderDesc{};
    _shader_desc.is_custom = true;
    _shader_desc.builtin = true;
    _shader_desc.lit = lit;
    _shader_desc.shader_key = lit ? "builtin_lit" : "builtin_unlit";
    _shader_desc.shader_package = core::kDefaultMaterialPackage;
    _shader_desc.param_block_size = 0;
    _shader_desc.params.clear();
    _shader_desc.textures.clear();
    _ability.enable_light = lit ? 1 : 0;
    // Populate reflected binding metadata from the default package. When the
    // package is unavailable (for example in a CPU-only test) the shader
    // descriptor simply keeps an empty binding map.
    load_shader_entry(nullptr, _shader_desc.shader_key);
    compute_custom_layout_hash();
    bump_version();
}

void Material::compute_custom_layout_hash() {
    std::stringstream ss;
    ss << _shader_desc.shader_package << "|" << _shader_desc.shader_key
       << "|" << (_shader_desc.lit ? 1 : 0)
       << "|" << _shader_desc.param_block_size
       << "|" << _shader_desc.param_block_binding;
    std::vector<std::string> binding_names;
    binding_names.reserve(_shader_desc.bindings.size());
    for (const auto& pair : _shader_desc.bindings) {
        binding_names.push_back(pair.first);
    }
    std::sort(binding_names.begin(), binding_names.end());
    for (const auto& name : binding_names) {
        ss << "|b:" << name << ":" << _shader_desc.bindings.at(name);
    }
    for (const auto& param : _shader_desc.params) {
        ss << "|p:" << param.name << ":" << static_cast<int>(param.type)
           << ":" << param.offset << ":" << param.size;
    }
    for (const auto& texture : _shader_desc.textures) {
        ss << "|t:" << texture.name << ":" << texture.binding;
    }
    _shader_desc.layout_hash = fnv1a(ss.str());
}

std::vector<uint8_t> Material::build_custom_param_data() const {
    std::vector<uint8_t> data(_shader_desc.param_block_size, 0);
    for (const auto& param : _shader_desc.params) {
        if (param.offset + param.size > data.size()) {
            continue;
        }
        uint8_t* dst = data.data() + param.offset;
        switch (param.type) {
            case MaterialParamType::Int: {
                int32_t value = static_cast<int32_t>(param.values[0]);
                memcpy(dst, &value, sizeof(value));
                break;
            }
            case MaterialParamType::Float:
                memcpy(dst, &param.values[0], sizeof(float));
                break;
            case MaterialParamType::Vec2:
                memcpy(dst, param.values.data(), sizeof(float) * 2);
                break;
            case MaterialParamType::Vec3:
                memcpy(dst, param.values.data(), sizeof(float) * 3);
                break;
            case MaterialParamType::Vec4:
                memcpy(dst, param.values.data(), sizeof(float) * 4);
                break;
            case MaterialParamType::Mat4:
                memcpy(dst, param.values.data(), sizeof(float) * 16);
                break;
        }
    }
    return data;
}

std::vector<uint8_t> Material::get_custom_param_data() const {
    return build_custom_param_data();
}

bool Material::load_shader_entry(
        const std::shared_ptr<const core::MaterialPackage>& package,
        const std::string& shader_key) {
    if (shader_key.empty()) {
        return false;
    }

    std::shared_ptr<const core::MaterialPackage> resolved = package;
    if (!resolved) {
        std::string package_path = _shader_desc.shader_package;
        if (package_path.empty()) {
            package_path = core::kDefaultMaterialPackage;
        }
        resolved = core::MaterialPackage::load(package_path);
    }
    if (!resolved || !resolved->valid()) {
        return false;
    }

    const core::MaterialShaderEntry* entry = resolved->get_shader(shader_key);
    if (!entry) {
        std::cerr << "material shader entry not found: " << shader_key
                  << " in " << resolved->path() << std::endl;
        return false;
    }

    _shader_desc.shader_package = resolved->path();
    _shader_desc.lit = entry->lit();
    _shader_desc.param_block_size = entry->param_block_size();
    _shader_desc.param_block_binding = entry->param_block_binding();
    _shader_desc.bindings.clear();
    for (const auto& binding : entry->bindings()) {
        _shader_desc.bindings[binding.name] = binding.binding;
    }

    size_t matched_params = 0;
    for (const auto& info : entry->params()) {
        auto it = std::find_if(_shader_desc.params.begin(), _shader_desc.params.end(),
                               [&](const MaterialParam& param) {
                                   return param.name == info.name;
                               });
        if (it == _shader_desc.params.end()) {
            continue;
        }
        it->offset = info.offset;
        it->size = info.size;
        ++matched_params;
        if (info.type <= static_cast<uint8_t>(MaterialParamType::Mat4)) {
            it->type = static_cast<MaterialParamType>(info.type);
        }
    }
    if (entry->params().size() != _shader_desc.params.size() ||
        matched_params != entry->params().size()) {
        // The .mat parameter list and the compiled shader's std140 block must
        // agree. Keep the runtime values loaded from the .mat file but report
        // the mismatch so layout drift is visible during asset builds.
        std::cerr << "material parameter layout mismatch for shader '"
                  << shader_key << "' (" << resolved->path()
                  << "): material declares " << _shader_desc.params.size()
                  << " params, package declares " << entry->params().size()
                  << std::endl;
    }
    compute_custom_layout_hash();
    bump_version();
    return true;
}

std::shared_ptr<Texture> Material::get_tex(TextureType type)
{
    if (_texs.find(type) != _texs.end())
    {
        return _texs[type];
    }
    return std::shared_ptr<Texture>();
}

Material::Material(Node *node) : Component(node)
{
    _ability = MaterialAbility();
    _ability.reset();
    _ability.enable_light = 1;
    _ability.enable_blend = 1;
    _ability.enable_depth = 1;
    _ability.enable_depth_write = 1;
    _pbr_params = PbrParams();

    memset(&_frag_uniform_buf_obj, 0, sizeof(_frag_uniform_buf_obj));
    _frag_uniform_buf_obj.jitter_info.x = 1.0f;
    _frag_uniform_buf_obj.base_color_factor = glm::vec4(1.0f);
    _frag_uniform_buf_obj.shadow_params = glm::vec4(1.0f, 0.5f, 0.0f, 1.0f);
    _frag_uniform_buf_obj.texture_params = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);

    // Every material is a custom material. When the user does not provide a
    // shader, the engine's built-in default shader is used.
    apply_builtin_shader(true);
}

void Material::set_light_enabled(bool enabled)
{
    _ability.enable_light = enabled ? 1 : 0;

    if (_shader_desc.builtin && _shader_desc.lit != enabled) {
        _shader_desc.lit = enabled;
        _shader_desc.shader_key = enabled ? "builtin_lit" : "builtin_unlit";
        _shader_desc.shader_package = core::kDefaultMaterialPackage;
        load_shader_entry(nullptr, _shader_desc.shader_key);
        compute_custom_layout_hash();
    }
    bump_version();
}

bool Material::get_light_enabled() const
{
    return _ability.enable_light ? true : false;
}

void Material::set_skin_enabled(bool enabled)
{
    _ability.enable_skin = enabled ? 1 : 0;
    bump_version();
}

bool Material::get_skin_enabled() const
{
    return _ability.enable_skin ? true : false;
}

void Material::set_color_enabled(bool enabled)
{
    _ability.enable_color = enabled ? 1 : 0;
    bump_version();
}

bool Material::get_color_enabled() const
{
    return _ability.enable_color ? true : false;
}

void Material::set_base_color_factor(const glm::vec4& base_color_factor)
{
    _frag_uniform_buf_obj.base_color_factor = base_color_factor;
    bump_version();
}

glm::vec4 Material::get_base_color_factor() const
{
    return _frag_uniform_buf_obj.base_color_factor;
}

void Material::set_pbr_params(PbrParams params)
{
    _pbr_params = params;
    bump_version();
}

void Material::set_environment_enabled(bool enabled)
{
    _ability.enable_environment = enabled ? 1 : 0;
    bump_version();
}
bool Material::get_environment_enabled()
{
    return _ability.enable_environment;
}

bool Material::get_transparent_enabled() const
{
    return _ability.enable_transparent ? true : false;
}

void Material::set_transparent_enabled(bool enabled)
{
    _ability.enable_transparent = enabled ? 1 : 0;
    bump_version();
}

bool Material::get_blend_enabled() const
{
    return _ability.enable_blend ? true : false;
}

void Material::set_blend_enabled(bool enabled)
{
    _ability.enable_blend = enabled ? 1 : 0;
    bump_version();
}

int Material::get_cull_mode() const
{
    return _ability.cull_mode;
}

void Material::set_cull_mode(int cull_mode)
{
    _ability.cull_mode = cull_mode;
    bump_version();
}

bool Material::get_depth_enabled() const
{
    return _ability.enable_depth ? true : false;
}

void Material::set_depth_enabled(bool enabled)
{
    _ability.enable_depth = enabled ? 1 : 0;
    bump_version();
}

bool Material::get_depth_write_enabled() const
{
    return _ability.enable_depth_write ? true : false;
}

void Material::set_depth_write_enabled(bool enabled)
{
    _ability.enable_depth_write = enabled ? 1 : 0;
    bump_version();
}

bool Material::get_uv1_enabled() const
{
    return _ability.enable_uv1 ? true : false;
}

void Material::set_uv1_enabled(bool enabled)
{
    _ability.enable_uv1 = enabled ? 1 : 0;
    bump_version();
}

bool Material::get_two_sided_enabled() const
{
    return _ability.enable_two_sided ? true : false;
}

void Material::set_two_sided_enabled(bool enabled)
{
    _ability.enable_two_sided = enabled ? 1 : 0;
    _frag_uniform_buf_obj.texture_params.w = enabled ? 1.0f : 0.0f;
    bump_version();
}

float Material::get_occlusion_strength() const
{
    return _frag_uniform_buf_obj.texture_params.x;
}

void Material::set_occlusion_strength(float strength)
{
    _frag_uniform_buf_obj.texture_params.x = strength;
    bump_version();
}

void Material::set_occlusion_uv1(bool enabled)
{
    _frag_uniform_buf_obj.texture_params.y = enabled ? 1.0f : 0.0f;
    bump_version();
}

void Material::set_emissive_uv1(bool enabled)
{
    _frag_uniform_buf_obj.texture_params.z = enabled ? 1.0f : 0.0f;
    bump_version();
}

bool Material::get_cast_shadow_enabled() const
{
    return _frag_uniform_buf_obj.shadow_params.w > 0.5f;
}

void Material::set_cast_shadow_enabled(bool enabled)
{
    _frag_uniform_buf_obj.shadow_params.w = enabled ? 1.0f : 0.0f;
    bump_version();
}

bool Material::get_receive_shadow_enabled() const
{
    return _frag_uniform_buf_obj.shadow_params.x > 0.5f;
}

void Material::set_receive_shadow_enabled(bool enabled)
{
    _frag_uniform_buf_obj.shadow_params.x = enabled ? 1.0f : 0.0f;
    bump_version();
}

bool Material::get_alpha_mask_enabled() const
{
    return _frag_uniform_buf_obj.shadow_params.z > 0.5f;
}

void Material::set_alpha_mask_enabled(bool enabled)
{
    _frag_uniform_buf_obj.shadow_params.z = enabled ? 1.0f : 0.0f;
    bump_version();
}

float Material::get_alpha_cutoff() const
{
    return _frag_uniform_buf_obj.shadow_params.y;
}

void Material::set_alpha_cutoff(float cutoff)
{
    _frag_uniform_buf_obj.shadow_params.y = cutoff;
    bump_version();
}

bool Material::save(const std::string &path)
{
    Json::Value mat = tojson();
    Json::StreamWriterBuilder writer;
    std::string jsonString = Json::writeString(writer, mat);
    auto vfs = utils::FileHelper::vfs();
    return vfs && vfs->write_file(path, jsonString);
}

Json::Value Material::tojson()
{
    Json::Value mat(Json::objectValue); // 创建一个空的 JSON 对象
    auto pbr_params = get_pbr_params();
    Json::Value pbr(Json::arrayValue); // 创建一个空的 JSON 对象
    pbr.append(pbr_params.metallic);
    pbr.append(pbr_params.roughness);
    pbr.append(pbr_params.ior);
    pbr.append(pbr_params.clear_coat);
    pbr.append(pbr_params.clear_coat_roughness);
    mat["pbrParams"] = pbr;
    mat["isTransparent"] = get_transparent_enabled();
    mat["isEnvironmentEnabled"] = get_environment_enabled();
    mat["castShadow"] = get_cast_shadow_enabled();
    mat["receiveShadow"] = get_receive_shadow_enabled();
    mat["alphaMask"] = get_alpha_mask_enabled();
    mat["alphaCutoff"] = get_alpha_cutoff();
    auto emissive_color = get_emissive_color();
    Json::Value color(Json::arrayValue); // 创建一个空的 JSON 对象
    color.append(emissive_color.x);
    color.append(emissive_color.y);
    color.append(emissive_color.z);
    color.append(emissive_color.w);
    mat["emissiveColor"] = color;
    auto base_color_factor = get_base_color_factor();
    Json::Value base_color(Json::arrayValue);
    base_color.append(base_color_factor.x);
    base_color.append(base_color_factor.y);
    base_color.append(base_color_factor.z);
    base_color.append(base_color_factor.w);
    mat["baseColorFactor"] = base_color;

    if (_shader_desc.builtin)
    {
        mat["shaderMode"] = "builtin";
        mat["lit"] = _shader_desc.lit;
    }
    else if (_shader_desc.is_custom)
    {
        mat["shaderMode"] = "custom";
        mat["lit"] = _shader_desc.lit;
        if (!_shader_desc.vertex_shader_path.empty())
        {
            mat["vertexShader"] = _shader_desc.vertex_shader_path;
        }
        if (!_shader_desc.fragment_shader_path.empty())
        {
            mat["fragmentShader"] = _shader_desc.fragment_shader_path;
        }
        if (!_shader_desc.shader_key.empty())
        {
            mat["shaderKey"] = _shader_desc.shader_key;
        }
        if (!_shader_desc.shader_package.empty())
        {
            mat["shaderPackage"] = _shader_desc.shader_package;
        }

        Json::Value params(Json::arrayValue);
        for (const auto& param : _shader_desc.params)
        {
            Json::Value json_param(Json::objectValue);
            json_param["name"] = param.name;
            json_param["type"] = param_type_name(param.type);
            json_param["offset"] = param.offset;
            json_param["size"] = param.size;
            Json::Value values(Json::arrayValue);
            uint32_t value_count = param_value_count(param.type);
            for (uint32_t i = 0; i < value_count; ++i)
            {
                values.append(param.values[i]);
            }
            json_param["value"] = values;
            params.append(json_param);
        }
        mat["params"] = params;

        Json::Value textures(Json::arrayValue);
        for (const auto& texture : _shader_desc.textures)
        {
            Json::Value json_texture(Json::objectValue);
            json_texture["name"] = texture.name;
            json_texture["binding"] = texture.binding;
            if (!texture.path.empty())
            {
                json_texture["path"] = texture.path;
            }
            textures.append(json_texture);
        }
        mat["textures"] = textures;
    }

    return mat;
}
void Material::loadjson(Json::Value &json_mat,
                        const std::shared_ptr<const core::MaterialPackage>& package)
{
    auto shader_mode = json_mat.get("shaderMode", "").asString();
    bool is_custom_shader = shader_mode == "custom";
    if (!is_custom_shader && shader_mode != "builtin")
    {
        is_custom_shader = json_mat.isMember("vertexShader") ||
                           json_mat.isMember("fragmentShader");
    }
    if (!is_custom_shader)
    {
        bool lit = json_mat.get("lit", get_light_enabled()).asBool();
        apply_builtin_shader(lit);
    }
    else
    {
        std::string fallback_shader_key = _shader_desc.shader_key;
        _shader_desc = MaterialShaderDesc{};
        _shader_desc.shader_key = fallback_shader_key;
        _shader_desc.is_custom = true;
        _shader_desc.lit = json_mat.get("lit", true).asBool();
        _shader_desc.vertex_shader_path = json_mat.get("vertexShader", "").asString();
        _shader_desc.fragment_shader_path = json_mat.get("fragmentShader", "").asString();
        _shader_desc.shader_package =
            json_mat.get("shaderPackage", core::kDefaultMaterialPackage).asString();
        std::string shader_key = json_mat.get("shaderKey", "").asString();
        if (!shader_key.empty())
        {
            _shader_desc.shader_key = shader_key;
        }
        set_light_enabled(_shader_desc.lit);

        _shader_desc.params.clear();
        auto json_params = json_mat.get("params", Json::Value(Json::arrayValue));
        for (const auto& json_param : json_params)
        {
            MaterialParam param;
            param.name = json_param.get("name", "").asString();
            param.type = parse_param_type(json_param.get("type", "float").asString());
            param.offset = json_param.get("offset", 0).asUInt();
            param.size = json_param.get("size", param_size(param.type)).asUInt();
            auto values = json_param.get("value", Json::Value(Json::arrayValue));
            for (Json::ArrayIndex i = 0; i < values.size() && i < param.values.size(); ++i)
            {
                param.values[i] = values[i].asFloat();
            }
            if (param.size == 0)
            {
                param.size = param_size(param.type);
            }
            _shader_desc.params.emplace_back(param);
        }

        _shader_desc.textures.clear();
        auto json_textures = json_mat.get("textures", Json::Value(Json::arrayValue));
        for (const auto& json_texture : json_textures)
        {
            std::string name = json_texture.get("name", "").asString();
            uint32_t binding = json_texture.get(
                "binding", core::kDefaultCustomMaterialTextureBinding).asUInt();
            std::string path = json_texture.get("path", "").asString();
            std::shared_ptr<Texture> texture;
            if (!path.empty())
            {
                texture = std::make_shared<SingleLayerTexture>(path);
            }
            set_custom_texture(name, binding, texture, path);
        }

        load_shader_entry(package, _shader_desc.shader_key);
        compute_custom_layout_hash();
    }

    auto json_pbr_params = json_mat.get("pbrParams", Json::Value::null);
    if (json_pbr_params != Json::Value::null)
    {
        sg::Material::PbrParams &pbr_params = get_pbr_params();
        pbr_params.metallic = json_pbr_params[0].asFloat();
        pbr_params.roughness = json_pbr_params[1].asFloat();
        pbr_params.ior = json_pbr_params[2].asFloat();
        if (json_pbr_params.size() == 5)
        {
            pbr_params.clear_coat = json_pbr_params[3].asFloat();
            pbr_params.clear_coat_roughness = json_pbr_params[4].asFloat();
        }
    }

    auto json_is_transparent = json_mat.get("isTransparent", Json::Value::null);
    if (json_is_transparent != Json::Value::null)
    {
        set_transparent_enabled(json_is_transparent.asBool());
    }
    auto json_is_env_enabled = json_mat.get("isEnvironmentEnabled", Json::Value::null);
    if (json_is_env_enabled != Json::Value::null)
    {
        set_environment_enabled(json_is_env_enabled.asBool());
    }
    else
    {
        set_environment_enabled(false);
    }
    auto json_cast_shadow = json_mat.get("castShadow", Json::Value::null);
    if (json_cast_shadow != Json::Value::null)
    {
        set_cast_shadow_enabled(json_cast_shadow.asBool());
    }
    auto json_receive_shadow = json_mat.get("receiveShadow", Json::Value::null);
    if (json_receive_shadow != Json::Value::null)
    {
        set_receive_shadow_enabled(json_receive_shadow.asBool());
    }
    auto json_alpha_mask = json_mat.get("alphaMask", Json::Value::null);
    if (json_alpha_mask != Json::Value::null)
    {
        set_alpha_mask_enabled(json_alpha_mask.asBool());
    }
    auto json_alpha_cutoff = json_mat.get("alphaCutoff", Json::Value::null);
    if (json_alpha_cutoff != Json::Value::null)
    {
        set_alpha_cutoff(json_alpha_cutoff.asFloat());
    }
    auto json_emissive_color = json_mat.get("emissiveColor", Json::Value::null);
    if (json_emissive_color != Json::Value::null)
    {
        glm::vec4 color(json_emissive_color[0].asFloat(), json_emissive_color[1].asFloat(), json_emissive_color[2].asFloat(), json_emissive_color[3].asFloat());
        set_emissive_color(color);
    }
    auto json_base_color_factor = json_mat.get("baseColorFactor", Json::Value::null);
    if (json_base_color_factor != Json::Value::null)
    {
        glm::vec4 color(json_base_color_factor[0].asFloat(), json_base_color_factor[1].asFloat(),
                        json_base_color_factor[2].asFloat(), json_base_color_factor[3].asFloat());
        set_base_color_factor(color);
    }
    bump_version();
}
bool Material::load(const std::string &path)
{
    auto vfs = utils::FileHelper::vfs();
    if (!vfs) {
        return false;
    }
    std::string content = vfs->load_content(path.c_str());
    Json::Value json_mat;
    Json::Reader jr;
    if (jr.parse(content, json_mat))
    {
        _shader_desc.shader_key = get_file_stem(path);
        loadjson(json_mat);
        return true;
    }
    return false;
}
