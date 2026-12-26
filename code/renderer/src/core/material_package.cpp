//
// Single-file material package (.zmat).
//

#include <core/material_package.h>
#include <core/shadow_data.h>

#include <platform/virtual_file_system.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <sstream>

namespace zr {
namespace core {

namespace {

constexpr uint32_t kMagic = 0x54414d5a;  // "ZMAT" little-endian
constexpr uint16_t kFormatVersionV1 = 1;
constexpr uint16_t kFormatVersionV2 = 2;
constexpr uint16_t kHeaderSize = 64;
constexpr uint32_t kShaderEntrySizeV1 = 48;
constexpr uint32_t kShaderEntrySizeV2 = 64;
constexpr uint32_t kParamEntrySize = 16;
constexpr uint32_t kVariantEntrySizeV1 = 32;
constexpr uint32_t kVariantEntrySizeV2 = 48;
constexpr uint32_t kBindingEntrySize = 24;
constexpr uint32_t kPushConstantEntrySize = 12;

constexpr uint16_t kFlagLit = 1u << 0;
constexpr uint16_t kFlagHasEnv = 1u << 1;
constexpr uint16_t kFlagVertexStage = 1u << 2;
constexpr uint16_t kFlagFragmentStage = 1u << 3;
constexpr uint32_t kHeaderFlagBindingMetadata = 1u << 0;

constexpr uint16_t kDescriptorTypeSampler = 1;
constexpr uint16_t kDescriptorTypeUniformBuffer = 2;
constexpr uint16_t kStageVertex = 0x1;
constexpr uint16_t kStageFragment = 0x2;

constexpr uint32_t kLegacyMaxDirectionalLights = 5;

bool set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
    return false;
}

ShaderBindingInfo make_binding(const char* name, uint16_t set, uint16_t binding,
                               uint16_t type, uint16_t stage, uint32_t count) {
    ShaderBindingInfo info;
    info.name = name;
    info.set = set;
    info.binding = binding;
    info.descriptor_type = type;
    info.stage_flags = stage;
    info.descriptor_count = count;
    return info;
}

std::vector<ShaderBindingInfo> legacy_bindings_for_variant(
        const std::string& variant_key, bool lit, uint32_t param_block_size) {
    std::vector<ShaderBindingInfo> bindings;
    const bool skin = variant_key.find("_sk1") != std::string::npos;
    const bool env = lit && variant_key.find("_env1") != std::string::npos;

    bindings.push_back(make_binding("ubo_arr", 0, 0, kDescriptorTypeUniformBuffer,
                                    kStageVertex, 1));
    bindings.push_back(make_binding("velocity_ubo_arr", 0, 25,
                                    kDescriptorTypeUniformBuffer, kStageVertex, 1));
    bindings.push_back(make_binding("tex_sampler", 0, 10, kDescriptorTypeSampler,
                                    kStageFragment, 1));
    bindings.push_back(make_binding("frag_uni_buf", 0, 18,
                                    kDescriptorTypeUniformBuffer, kStageFragment, 1));
    if (skin) {
        bindings.push_back(make_binding("u_matrix_palettes", 0, 2,
                                        kDescriptorTypeUniformBuffer, kStageVertex, 1));
    }
    if (param_block_size > 0) {
        bindings.push_back(make_binding("material_params", 0, 20,
                                        kDescriptorTypeUniformBuffer, kStageFragment, 1));
    }
    if (lit) {
        bindings.push_back(make_binding("point_lights", 0, 11,
                                        kDescriptorTypeUniformBuffer, kStageFragment, 1));
        bindings.push_back(make_binding("spot_lights", 0, 12,
                                        kDescriptorTypeUniformBuffer, kStageFragment, 1));
        bindings.push_back(make_binding("directional_light_infos", 0, 13,
                                        kDescriptorTypeUniformBuffer, kStageFragment,
                                        kLegacyMaxDirectionalLights));
        bindings.push_back(make_binding("pbr_pixel_params", 0, 14,
                                        kDescriptorTypeUniformBuffer, kStageFragment, 1));
        bindings.push_back(make_binding("light_globals", 0, 19,
                                        kDescriptorTypeUniformBuffer, kStageFragment, 1));
        bindings.push_back(make_binding("shadow_map", 0, 8,
                                        kDescriptorTypeSampler, kStageFragment, 1));
        bindings.push_back(make_binding("shadow_globals", 0, 9,
                                        kDescriptorTypeUniformBuffer, kStageFragment, 1));
        bindings.push_back(make_binding(
            "spot_shadow_map", 0, kShadowMaterialBindingSpotMap,
            kDescriptorTypeSampler, kStageFragment, 1));
        bindings.push_back(make_binding(
            "point_shadow_map", 0, kShadowMaterialBindingPointMap,
            kDescriptorTypeSampler, kStageFragment, 1));
        bindings.push_back(make_binding(
            "shadow_map_raw", 0, kShadowMaterialBindingDirectionalRaw,
            kDescriptorTypeSampler, kStageFragment, 1));
        bindings.push_back(make_binding(
            "spot_shadow_map_raw", 0, kShadowMaterialBindingSpotRaw,
            kDescriptorTypeSampler, kStageFragment, 1));
        bindings.push_back(make_binding(
            "point_shadow_map_raw", 0, kShadowMaterialBindingPointRaw,
            kDescriptorTypeSampler, kStageFragment, 1));
    }
    if (env) {
        bindings.push_back(make_binding("env_tex_sampler", 0, 15,
                                        kDescriptorTypeSampler, kStageFragment, 1));
        bindings.push_back(make_binding("dfg_tex_sampler", 0, 16,
                                        kDescriptorTypeSampler, kStageFragment, 1));
        bindings.push_back(make_binding("ibl", 0, 17,
                                        kDescriptorTypeUniformBuffer, kStageFragment, 1));
    }
    std::sort(bindings.begin(), bindings.end(),
              [](const ShaderBindingInfo& lhs, const ShaderBindingInfo& rhs) {
                  if (lhs.set != rhs.set) return lhs.set < rhs.set;
                  if (lhs.binding != rhs.binding) return lhs.binding < rhs.binding;
                  return lhs.name < rhs.name;
              });
    return bindings;
}

void merge_binding_into(std::vector<ShaderBindingInfo>& all,
                        const ShaderBindingInfo& info) {
    for (auto& existing : all) {
        if (existing.set == info.set && existing.binding == info.binding) {
            existing.stage_flags =
                static_cast<uint16_t>(existing.stage_flags | info.stage_flags);
            existing.descriptor_count =
                std::max(existing.descriptor_count, info.descriptor_count);
            return;
        }
    }
    all.push_back(info);
}

}  // namespace

bool is_engine_reserved_material_binding(uint32_t binding) {
    if (binding >= kShadowMaterialBindingReservedMin &&
        binding <= kShadowMaterialBindingReservedMax) {
        return true;
    }
    if (binding >= kEngineMaterialReservedMin &&
        binding <= kEngineMaterialReservedMax) {
        return true;
    }
    switch (binding) {
        case 0:
        case 2:
        case 8:
        case 9:
        case 25:
            return true;
        default:
            return binding >= 10 && binding <= 20;
    }
}

bool validate_custom_texture_bindings(
        const std::vector<ShaderBindingInfo>& reflected_bindings,
        const std::vector<MaterialTextureBindingRef>& textures,
        std::string* error) {
    std::vector<std::pair<uint32_t, std::string>> seen;
    for (const auto& texture : textures) {
        if (texture.binding < kCustomMaterialTextureBindingMin ||
            texture.binding > kCustomMaterialTextureBindingMax) {
            return set_error(
                error,
                "custom material texture '" + texture.name + "' binding " +
                    std::to_string(texture.binding) +
                    " is outside the allowed range [21, 31]");
        }
        if (is_engine_reserved_material_binding(texture.binding)) {
            return set_error(
                error,
                "custom material texture '" + texture.name + "' binding " +
                    std::to_string(texture.binding) +
                    " collides with an engine-reserved binding");
        }
        for (const auto& binding : reflected_bindings) {
            if (binding.set != 0 || binding.binding != texture.binding) {
                continue;
            }
            if (binding.descriptor_type != kDescriptorTypeSampler ||
                binding.name != texture.name) {
                return set_error(
                    error,
                    "custom material texture '" + texture.name +
                        "' binding " + std::to_string(texture.binding) +
                        " collides with reflected binding '" + binding.name +
                        "'");
            }
        }
        for (const auto& prior : seen) {
            if (prior.first == texture.binding) {
                return set_error(
                    error,
                    "custom material textures '" + prior.second + "' and '" +
                        texture.name + "' share binding " +
                        std::to_string(texture.binding));
            }
        }
        seen.emplace_back(texture.binding, texture.name);
    }
    return true;
}

bool MaterialShaderEntry::get_variant(
        const std::string& key, MaterialShaderVariantView& out) const {
    for (const auto& pair : _variants) {
        if (pair.first != key) {
            continue;
        }
        const VariantEntry& entry = pair.second;
        if (entry.vert_offset + entry.vert_size > _blob_size ||
            entry.frag_offset + entry.frag_size > _blob_size) {
            return false;
        }
        out.vert = _blob + entry.vert_offset;
        out.vert_size = entry.vert_size;
        out.frag = _blob + entry.frag_offset;
        out.frag_size = entry.frag_size;
        out.bindings = &entry.bindings;
        out.push_constants = &entry.push_constants;
        return true;
    }
    return false;
}

bool MaterialShaderEntry::find_binding(const std::string& name,
                                       uint32_t& out_binding) const {
    for (const auto& binding : _bindings) {
        if (binding.name == name) {
            out_binding = binding.binding;
            return true;
        }
    }
    return false;
}

std::shared_ptr<const MaterialPackage> MaterialPackage::load(
        const std::string& path, std::string* error) {
    auto vfs = platform::VirtualFileSystem::active();
    if (!vfs) {
        set_error(error, "no active virtual file system");
        return nullptr;
    }
    return vfs->material_package_cache().load(*vfs, path, error);
}

std::shared_ptr<const MaterialPackage> MaterialPackage::load(
        const platform::VirtualFileSystem& vfs,
        const std::string& path, std::string* error) {
    return vfs.material_package_cache().load(vfs, path, error);
}

std::shared_ptr<const MaterialPackage> MaterialPackage::reload(
        const std::string& path, std::string* error) {
    auto vfs = platform::VirtualFileSystem::active();
    if (!vfs) {
        set_error(error, "no active virtual file system");
        return nullptr;
    }
    return vfs->material_package_cache().reload(*vfs, path, error);
}

std::shared_ptr<MaterialPackage> MaterialPackage::parse_package(
        const std::string& path, const std::string& raw, std::string* error) {
    if (raw.empty()) {
        set_error(error, "cannot read material package: " + path);
        return nullptr;
    }
    std::shared_ptr<MaterialPackage> package(new MaterialPackage());
    package->_path = path;
    package->_storage.resize((raw.size() + 3) / 4, 0);
    std::memcpy(package->_storage.data(), raw.data(), raw.size());
    package->_data = reinterpret_cast<const uint8_t*>(package->_storage.data());
    package->_size = static_cast<uint32_t>(raw.size());

    std::string parse_error;
    if (!package->parse(&parse_error)) {
        set_error(error, path + ": " + parse_error);
        return nullptr;
    }
    return package;
}

std::shared_ptr<const MaterialPackage> MaterialPackageCache::load(
        const platform::VirtualFileSystem& vfs,
        const std::string& path, std::string* error) {
    if (path.empty()) {
        set_error(error, "empty material package path");
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(_mutex);
        auto it = _packages.find(path);
        if (it != _packages.end()) {
            return it->second;
        }
    }

    std::string raw;
    if (!vfs.try_load_content(path, raw) || raw.empty()) {
        set_error(error, "cannot read material package: " + path);
        return nullptr;
    }
    std::shared_ptr<MaterialPackage> package =
        MaterialPackage::parse_package(path, raw, error);
    if (!package) {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(_mutex);
    auto inserted = _packages.emplace(path, package);
    return inserted.first->second;
}

std::shared_ptr<const MaterialPackage> MaterialPackageCache::reload(
        const platform::VirtualFileSystem& vfs,
        const std::string& path, std::string* error) {
    erase(path);
    return load(vfs, path, error);
}

void MaterialPackageCache::erase(const std::string& path) {
    std::lock_guard<std::mutex> lock(_mutex);
    _packages.erase(path);
}

void MaterialPackageCache::clear() {
    std::lock_guard<std::mutex> lock(_mutex);
    _packages.clear();
}

bool MaterialPackageCache::contains(const std::string& path) const {
    std::lock_guard<std::mutex> lock(_mutex);
    return _packages.find(path) != _packages.end();
}

size_t MaterialPackageCache::size() const {
    std::lock_guard<std::mutex> lock(_mutex);
    return _packages.size();
}

bool MaterialPackage::parse(std::string* error) {
    _valid = false;
    _format_version = 0;
    _has_binding_metadata = false;
    if (_data == nullptr || _size < kHeaderSize) {
        return set_error(error, "file is smaller than the .zmat header");
    }

    auto read_u16 = [&](uint32_t offset, uint16_t& value) {
        if (offset + 2 > _size) {
            return false;
        }
        std::memcpy(&value, _data + offset, sizeof(value));
        return true;
    };
    auto read_u32 = [&](uint32_t offset, uint32_t& value) {
        if (offset + 4 > _size) {
            return false;
        }
        std::memcpy(&value, _data + offset, sizeof(value));
        return true;
    };
    auto read_u64 = [&](uint32_t offset, uint64_t& value) {
        if (offset + 8 > _size) {
            return false;
        }
        std::memcpy(&value, _data + offset, sizeof(value));
        return true;
    };

    uint32_t magic = 0;
    uint16_t version = 0;
    uint16_t header_size = 0;
    if (!read_u32(0, magic) || !read_u16(4, version) ||
        !read_u16(6, header_size)) {
        return set_error(error, "truncated header");
    }
    if (magic != kMagic) {
        return set_error(error, "bad magic (not a .zmat package)");
    }
    if (version != kFormatVersionV1 && version != kFormatVersionV2) {
        return set_error(error, "unsupported package format version " +
                                   std::to_string(version));
    }
    if (header_size < kHeaderSize) {
        return set_error(error, "invalid header size");
    }
    _format_version = version;

    uint32_t flags = 0;
    uint32_t material_count = 0;
    uint32_t manifest_offset = 0;
    uint32_t manifest_size = 0;
    uint32_t shader_count = 0;
    uint32_t shader_table_offset = 0;
    uint32_t string_table_offset = 0;
    uint32_t string_table_size = 0;
    uint32_t blob_offset = 0;
    uint32_t blob_size = 0;

    if (!read_u32(8, flags) || !read_u32(12, material_count) ||
        !read_u32(16, manifest_offset) || !read_u32(20, manifest_size) ||
        !read_u32(24, shader_count) ||
        !read_u32(28, shader_table_offset) ||
        !read_u32(32, string_table_offset) ||
        !read_u32(36, string_table_size) || !read_u32(40, blob_offset) ||
        !read_u32(44, blob_size)) {
        return set_error(error, "truncated header fields");
    }
    _has_binding_metadata =
        version >= kFormatVersionV2 && (flags & kHeaderFlagBindingMetadata) != 0;

    const uint32_t shader_entry_size =
        version == kFormatVersionV2 ? kShaderEntrySizeV2 : kShaderEntrySizeV1;
    const uint32_t variant_entry_size =
        version == kFormatVersionV2 ? kVariantEntrySizeV2 : kVariantEntrySizeV1;

    if (manifest_offset < kHeaderSize ||
        manifest_size > _size || manifest_offset > _size - manifest_size ||
        shader_table_offset < kHeaderSize || shader_table_offset > _size ||
        shader_count > (_size - shader_table_offset) / shader_entry_size ||
        string_table_offset < kHeaderSize ||
        string_table_size > _size || string_table_offset > _size - string_table_size ||
        blob_offset > _size || blob_size > _size - blob_offset ||
        (blob_offset & 0x3u) != 0) {
        return set_error(error, "package section out of bounds");
    }

    // Material manifest.
    Json::Reader reader;
    const char* manifest = reinterpret_cast<const char*>(_data + manifest_offset);
    if (!reader.parse(manifest, manifest + manifest_size, _materials, false)) {
        return set_error(error, "failed to parse material manifest JSON");
    }
    if (!_materials.isObject() || !_materials.isMember("materials") ||
        !_materials["materials"].isArray()) {
        return set_error(error, "manifest has no materials array");
    }
    if (_materials["materials"].size() != material_count) {
        return set_error(error, "manifest material count mismatch");
    }

    const char* string_table = reinterpret_cast<const char*>(
        _data + string_table_offset);
    auto read_string = [&](uint32_t offset, uint32_t length, std::string& out) {
        if (offset > string_table_size ||
            length > string_table_size - offset) {
            return false;
        }
        out.assign(string_table + offset, length);
        return true;
    };

    _shaders.clear();
    _shaders.reserve(shader_count);
    for (uint32_t i = 0; i < shader_count; ++i) {
        const uint32_t base = shader_table_offset + i * shader_entry_size;
        uint32_t key_offset = 0;
        uint16_t key_length = 0;
        uint16_t entry_flags = 0;
        uint32_t param_count = 0;
        uint32_t param_block_size = 0;
        uint32_t variant_count = 0;
        uint32_t param_table_offset = 0;
        uint32_t variant_table_offset = 0;
        uint64_t source_hash = 0;

        std::memcpy(&key_offset, _data + base, 4);
        std::memcpy(&key_length, _data + base + 4, 2);
        std::memcpy(&entry_flags, _data + base + 6, 2);
        std::memcpy(&param_count, _data + base + 8, 4);
        std::memcpy(&param_block_size, _data + base + 12, 4);
        std::memcpy(&variant_count, _data + base + 16, 4);
        std::memcpy(&param_table_offset, _data + base + 20, 4);
        std::memcpy(&variant_table_offset, _data + base + 24, 4);
        if (!read_u64(base + 28, source_hash)) {
            return set_error(error, "truncated shader entry source hash");
        }

        if (param_table_offset < kHeaderSize || param_table_offset > _size ||
            param_count > (_size - param_table_offset) / kParamEntrySize ||
            variant_table_offset < kHeaderSize || variant_table_offset > _size ||
            variant_count > (_size - variant_table_offset) / variant_entry_size) {
            return set_error(error, "shader entry table out of bounds");
        }

        MaterialShaderEntry entry;
        entry._lit = (entry_flags & kFlagLit) != 0;
        entry._has_env = (entry_flags & kFlagHasEnv) != 0;
        entry._param_block_size = param_block_size;
        entry._source_hash = source_hash;

        std::string shader_key;
        if (!read_string(key_offset, key_length, shader_key)) {
            return set_error(error, "shader key string out of bounds");
        }

        if (version == kFormatVersionV2) {
            uint32_t vert_entry_offset = 0;
            uint16_t vert_entry_length = 0;
            uint32_t frag_entry_offset = 0;
            uint16_t frag_entry_length = 0;
            uint16_t param_block_binding = 0;
            std::memcpy(&vert_entry_offset, _data + base + 36, 4);
            std::memcpy(&vert_entry_length, _data + base + 40, 2);
            std::memcpy(&frag_entry_offset, _data + base + 42, 4);
            std::memcpy(&frag_entry_length, _data + base + 46, 2);
            std::memcpy(&param_block_binding, _data + base + 48, 2);
            if (!read_string(vert_entry_offset, vert_entry_length,
                             entry._vert_entry) ||
                !read_string(frag_entry_offset, frag_entry_length,
                             entry._frag_entry)) {
                return set_error(error, "shader stage entry point out of bounds");
            }
            entry._has_vertex_stage =
                (entry_flags & kFlagVertexStage) != 0 ||
                vert_entry_length > 0;
            entry._has_fragment_stage =
                (entry_flags & kFlagFragmentStage) != 0 ||
                frag_entry_length > 0;
            entry._param_block_binding = param_block_binding;
        } else {
            entry._has_vertex_stage = true;
            entry._has_fragment_stage = true;
            entry._vert_entry = "main";
            entry._frag_entry = "main";
            entry._param_block_binding = param_block_size > 0 ? 20 : 0;
        }

        entry._params.reserve(param_count);
        for (uint32_t p = 0; p < param_count; ++p) {
            const uint32_t param_base =
                param_table_offset + p * kParamEntrySize;
            uint32_t name_offset = 0;
            uint16_t name_length = 0;
            uint8_t type = 0;
            uint32_t offset = 0;
            uint32_t size = 0;

            std::memcpy(&name_offset, _data + param_base, 4);
            std::memcpy(&name_length, _data + param_base + 4, 2);
            type = _data[param_base + 6];
            std::memcpy(&offset, _data + param_base + 8, 4);
            std::memcpy(&size, _data + param_base + 12, 4);

            ShaderParamInfo info;
            info.type = type;
            info.offset = offset;
            info.size = size;
            if (!read_string(name_offset, name_length, info.name)) {
                return set_error(error, "parameter name string out of bounds");
            }
            if (param_block_size != 0 &&
                (info.offset > param_block_size ||
                 info.size > param_block_size - info.offset)) {
                return set_error(error, "parameter layout exceeds param block size");
            }
            entry._params.emplace_back(std::move(info));
        }

        entry._variants.reserve(variant_count);
        for (uint32_t v = 0; v < variant_count; ++v) {
            const uint32_t variant_base =
                variant_table_offset + v * variant_entry_size;
            uint32_t variant_key_offset = 0;
            uint16_t variant_key_length = 0;
            MaterialShaderEntry::VariantEntry variant{};

            std::memcpy(&variant_key_offset, _data + variant_base, 4);
            std::memcpy(&variant_key_length, _data + variant_base + 4, 2);
            std::memcpy(&variant.vert_offset, _data + variant_base + 8, 4);
            std::memcpy(&variant.vert_size, _data + variant_base + 12, 4);
            std::memcpy(&variant.frag_offset, _data + variant_base + 16, 4);
            std::memcpy(&variant.frag_size, _data + variant_base + 20, 4);

            if (variant.vert_offset > blob_size ||
                variant.vert_size > blob_size - variant.vert_offset ||
                variant.frag_offset > blob_size ||
                variant.frag_size > blob_size - variant.frag_offset) {
                return set_error(error, "variant SPIR-V blob out of bounds");
            }

            std::string variant_key;
            if (!read_string(variant_key_offset, variant_key_length,
                             variant_key)) {
                return set_error(error, "variant key string out of bounds");
            }

            if (version == kFormatVersionV2) {
                uint32_t binding_offset = 0;
                uint32_t binding_count = 0;
                uint32_t push_offset = 0;
                uint32_t push_count = 0;
                std::memcpy(&binding_offset, _data + variant_base + 24, 4);
                std::memcpy(&binding_count, _data + variant_base + 28, 4);
                std::memcpy(&push_offset, _data + variant_base + 32, 4);
                std::memcpy(&push_count, _data + variant_base + 36, 4);

                if (binding_offset < kHeaderSize || binding_offset > _size ||
                    binding_count > (_size - binding_offset) / kBindingEntrySize ||
                    push_offset < kHeaderSize || push_offset > _size ||
                    push_count > (_size - push_offset) / kPushConstantEntrySize) {
                    return set_error(error, "variant binding metadata out of bounds");
                }

                variant.bindings.reserve(binding_count);
                for (uint32_t b = 0; b < binding_count; ++b) {
                    const uint32_t binding_base =
                        binding_offset + b * kBindingEntrySize;
                    uint32_t name_offset = 0;
                    uint16_t name_length = 0;
                    ShaderBindingInfo info;

                    std::memcpy(&name_offset, _data + binding_base, 4);
                    std::memcpy(&name_length, _data + binding_base + 4, 2);
                    std::memcpy(&info.set, _data + binding_base + 6, 2);
                    std::memcpy(&info.binding, _data + binding_base + 8, 2);
                    std::memcpy(&info.descriptor_type, _data + binding_base + 10, 2);
                    std::memcpy(&info.stage_flags, _data + binding_base + 12, 2);
                    std::memcpy(&info.descriptor_count, _data + binding_base + 16, 4);

                    if (!read_string(name_offset, name_length, info.name)) {
                        return set_error(error, "binding name string out of bounds");
                    }
                    if ((info.descriptor_type != kDescriptorTypeSampler &&
                         info.descriptor_type != kDescriptorTypeUniformBuffer) ||
                        info.descriptor_count == 0) {
                        return set_error(error, "invalid reflected binding metadata");
                    }
                    merge_binding_into(entry._bindings, info);
                    variant.bindings.emplace_back(std::move(info));
                }

                variant.push_constants.reserve(push_count);
                for (uint32_t p = 0; p < push_count; ++p) {
                    const uint32_t push_base =
                        push_offset + p * kPushConstantEntrySize;
                    ShaderPushConstantInfo info;
                    uint32_t stage_flags = 0;
                    std::memcpy(&info.offset, _data + push_base, 4);
                    std::memcpy(&info.size, _data + push_base + 4, 4);
                    std::memcpy(&stage_flags, _data + push_base + 8, 4);
                    info.stage_flags = static_cast<uint16_t>(stage_flags);
                    variant.push_constants.emplace_back(info);
                }
            } else {
                // Backward compatibility: format version 1 had no explicit
                // binding table. Synthesize the legacy material layout so old
                // packages keep working with the metadata-driven pipeline path.
                variant.bindings = legacy_bindings_for_variant(
                    variant_key, entry._lit, entry._param_block_size);
                for (const auto& binding : variant.bindings) {
                    merge_binding_into(entry._bindings, binding);
                }
            }

            entry._variants.emplace_back(std::move(variant_key),
                                         std::move(variant));
        }

        std::sort(entry._bindings.begin(), entry._bindings.end(),
                  [](const ShaderBindingInfo& lhs, const ShaderBindingInfo& rhs) {
                      if (lhs.set != rhs.set) return lhs.set < rhs.set;
                      if (lhs.binding != rhs.binding) return lhs.binding < rhs.binding;
                      return lhs.name < rhs.name;
                  });

        entry._blob = _data + blob_offset;
        entry._blob_size = blob_size;

        if (!_shaders.emplace(std::move(shader_key), std::move(entry)).second) {
            return set_error(error, "duplicate shader key in package");
        }
    }

    _valid = true;
    return true;
}

const MaterialShaderEntry* MaterialPackage::get_shader(
        const std::string& key) const {
    if (!_valid) {
        return nullptr;
    }
    auto it = _shaders.find(key);
    return it == _shaders.end() ? nullptr : &it->second;
}

}  // namespace core
}  // namespace zr
