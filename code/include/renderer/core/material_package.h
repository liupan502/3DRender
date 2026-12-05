//
// Single-file material package (.zmat).
//
// One package contains the material manifest (JSON) plus every compiled
// shader entry referenced by those materials.
//

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <json/json.h>

namespace zr {
namespace core {

/// Package used by the engine's built-in default materials.
inline constexpr const char* kDefaultMaterialPackage =
    "shaders/spv/material/materials.zmat";

/// std140 parameter metadata stored in the package parameter table.
struct ShaderParamInfo {
    std::string name;
    uint8_t type{0};  // 0 float, 1 int, 2 vec2, 3 vec3, 4 vec4, 5 mat4
    uint32_t offset{0};
    uint32_t size{0};
};

/// Views into the package SPIR-V blob for one shader variant.
struct MaterialShaderVariantView {
    const uint8_t* vert{nullptr};
    uint32_t vert_size{0};
    const uint8_t* frag{nullptr};
    uint32_t frag_size{0};
};

class MaterialPackage;

/// One unique compiled shader referenced by one or more materials.
class MaterialShaderEntry {
public:
    bool lit() const { return _lit; }
    bool has_environment() const { return _has_env; }
    uint32_t param_block_size() const { return _param_block_size; }
    const std::vector<ShaderParamInfo>& params() const { return _params; }
    uint64_t source_hash() const { return _source_hash; }

    /// Look up a variant by its key (e.g. "lit1_sk0_env0_vc0").
    bool get_variant(const std::string& key,
                     MaterialShaderVariantView& out) const;

private:
    friend class MaterialPackage;

    struct VariantEntry {
        uint32_t vert_offset{0};
        uint32_t vert_size{0};
        uint32_t frag_offset{0};
        uint32_t frag_size{0};
    };

    bool _lit{false};
    bool _has_env{false};
    uint32_t _param_block_size{0};
    uint64_t _source_hash{0};
    std::vector<ShaderParamInfo> _params;
    std::vector<std::pair<std::string, VariantEntry>> _variants;
    const uint8_t* _blob{nullptr};
    uint32_t _blob_size{0};
};

/// Parses and caches compiled .zmat material packages.
///
/// The loader never asserts on missing files; load() returns nullptr when the
/// file cannot be read or parsed. Successful loads are cached and shared for
/// the lifetime of the process.
class MaterialPackage {
public:
    /// Load (or fetch from cache) a .zmat package. `path` is relative to
    /// FileHelper::assert_base_dir.
    static std::shared_ptr<const MaterialPackage> load(const std::string& path);

    bool valid() const { return _valid; }
    const std::string& path() const { return _path; }

    /// Material manifest entries (JSON array under "materials").
    const Json::Value& materials() const { return _materials; }

    /// Find a compiled shader by key. Returns nullptr when absent.
    const MaterialShaderEntry* get_shader(const std::string& key) const;

private:
    bool parse();

    std::string _path;

    // Raw file content stored as 32-bit words so the blob base is 4-byte
    // aligned, which SPIR-V requires.
    std::vector<uint32_t> _storage;
    const uint8_t* _data{nullptr};
    uint32_t _size{0};

    bool _valid{false};
    Json::Value _materials;
    std::unordered_map<std::string, MaterialShaderEntry> _shaders;
};

}  // namespace core
}  // namespace zr