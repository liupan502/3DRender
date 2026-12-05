//
// Single-file material package (.zmat).
//

#include <core/material_package.h>

#include <utils/file_helper.h>

#include <cstring>
#include <fstream>
#include <mutex>

namespace zr {
namespace core {

namespace {

constexpr uint32_t kMagic = 0x54414d5a;  // "ZMAT" little-endian
constexpr uint16_t kFormatVersion = 1;
constexpr uint16_t kHeaderSize = 64;
constexpr uint32_t kShaderEntrySize = 48;
constexpr uint32_t kParamEntrySize = 16;
constexpr uint32_t kVariantEntrySize = 32;

std::mutex g_cache_mutex;
std::unordered_map<std::string, std::shared_ptr<MaterialPackage>> g_cache;

std::string to_full_path(const std::string& path) {
    std::string full = utils::FileHelper::assert_base_dir + path;
#if defined(_WIN32)
    for (char& c : full) {
        if (c == '/') {
            c = '\\';
        }
    }
#endif
    return full;
}

bool read_file(const std::string& full_path, std::vector<uint8_t>& out) {
    std::ifstream input(full_path, std::ios::binary | std::ios::ate);
    if (!input) {
        return false;
    }
    const std::streamoff length = input.tellg();
    if (length <= 0) {
        return false;
    }
    input.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(length));
    if (!input.read(reinterpret_cast<char*>(out.data()), length)) {
        return false;
    }
    return true;
}

}  // namespace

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
        return true;
    }
    return false;
}

std::shared_ptr<const MaterialPackage> MaterialPackage::load(
        const std::string& path) {
    if (path.empty()) {
        return nullptr;
    }

    const std::string full_path = to_full_path(path);
    {
        std::lock_guard<std::mutex> lock(g_cache_mutex);
        auto it = g_cache.find(full_path);
        if (it != g_cache.end()) {
            return it->second;
        }
    }

    std::vector<uint8_t> raw;
    if (!read_file(full_path, raw)) {
        return nullptr;
    }

    std::shared_ptr<MaterialPackage> package(new MaterialPackage());
    package->_path = path;
    package->_storage.resize((raw.size() + 3) / 4, 0);
    std::memcpy(package->_storage.data(), raw.data(), raw.size());
    package->_data = reinterpret_cast<const uint8_t*>(package->_storage.data());
    package->_size = static_cast<uint32_t>(raw.size());

    if (!package->parse()) {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(g_cache_mutex);
    auto inserted = g_cache.emplace(full_path, package);
    return inserted.first->second;
}

bool MaterialPackage::parse() {
    _valid = false;
    if (_data == nullptr || _size < kHeaderSize) {
        return false;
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
        return false;
    }
    if (magic != kMagic || version != kFormatVersion ||
        header_size < kHeaderSize) {
        return false;
    }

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
        return false;
    }
    (void)flags;

    if (manifest_offset < kHeaderSize ||
        manifest_offset + manifest_size > _size ||
        shader_table_offset < kHeaderSize ||
        shader_table_offset + shader_count * kShaderEntrySize > _size ||
        string_table_offset < kHeaderSize ||
        string_table_offset + string_table_size > _size ||
        blob_offset + blob_size > _size || (blob_offset & 0x3u) != 0) {
        return false;
    }

    // Material manifest.
    Json::Reader reader;
    const char* manifest = reinterpret_cast<const char*>(_data + manifest_offset);
    if (!reader.parse(manifest, manifest + manifest_size, _materials, false)) {
        return false;
    }
    if (!_materials.isObject() || !_materials.isMember("materials") ||
        !_materials["materials"].isArray()) {
        return false;
    }
    if (_materials["materials"].size() != material_count) {
        return false;
    }

    const char* string_table = reinterpret_cast<const char*>(
        _data + string_table_offset);
    auto read_string = [&](uint32_t offset, uint32_t length, std::string& out) {
        if (offset + length > string_table_size) {
            return false;
        }
        out.assign(string_table + offset, length);
        return true;
    };

    _shaders.clear();
    _shaders.reserve(shader_count);
    for (uint32_t i = 0; i < shader_count; ++i) {
        const uint32_t base = shader_table_offset + i * kShaderEntrySize;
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
            return false;
        }

        if (param_table_offset < kHeaderSize ||
            param_table_offset + param_count * kParamEntrySize > _size ||
            variant_table_offset < kHeaderSize ||
            variant_table_offset + variant_count * kVariantEntrySize > _size) {
            return false;
        }

        MaterialShaderEntry entry;
        entry._lit = (entry_flags & 0x1u) != 0;
        entry._has_env = (entry_flags & 0x2u) != 0;
        entry._param_block_size = param_block_size;
        entry._source_hash = source_hash;

        std::string shader_key;
        if (!read_string(key_offset, key_length, shader_key)) {
            return false;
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
                return false;
            }
            if (param_block_size != 0 &&
                info.offset + info.size > param_block_size) {
                return false;
            }
            entry._params.emplace_back(std::move(info));
        }

        entry._variants.reserve(variant_count);
        for (uint32_t v = 0; v < variant_count; ++v) {
            const uint32_t variant_base =
                variant_table_offset + v * kVariantEntrySize;
            uint32_t variant_key_offset = 0;
            uint16_t variant_key_length = 0;
            MaterialShaderEntry::VariantEntry variant{};

            std::memcpy(&variant_key_offset, _data + variant_base, 4);
            std::memcpy(&variant_key_length, _data + variant_base + 4, 2);
            std::memcpy(&variant.vert_offset, _data + variant_base + 8, 4);
            std::memcpy(&variant.vert_size, _data + variant_base + 12, 4);
            std::memcpy(&variant.frag_offset, _data + variant_base + 16, 4);
            std::memcpy(&variant.frag_size, _data + variant_base + 20, 4);

            if (variant.vert_offset + variant.vert_size > blob_size ||
                variant.frag_offset + variant.frag_size > blob_size) {
                return false;
            }

            std::string variant_key;
            if (!read_string(variant_key_offset, variant_key_length,
                             variant_key)) {
                return false;
            }
            entry._variants.emplace_back(std::move(variant_key), variant);
        }

        entry._blob = _data + blob_offset;
        entry._blob_size = blob_size;

        if (!_shaders.emplace(std::move(shader_key), std::move(entry)).second) {
            return false;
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