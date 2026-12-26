//
// Single-file material package (.zmat).
//
// One package contains the material manifest (JSON) plus every compiled
// shader entry referenced by those materials.
//

#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <json/json.h>

namespace zr {
namespace platform {
class VirtualFileSystem;
}
namespace core {

/// Package used by the engine's built-in default materials.
inline constexpr const char* kDefaultMaterialPackage =
    "shaders/spv/material/materials.zmat";

/// Legacy custom-material texture binding range. New engine bindings must be
/// placed in an explicitly reserved range instead of overlapping [21, 31].
inline constexpr uint32_t kCustomMaterialTextureBindingMin = 21;
inline constexpr uint32_t kCustomMaterialTextureBindingMax = 31;
inline constexpr uint32_t kDefaultCustomMaterialTextureBinding = 21;
inline constexpr uint32_t kEngineMaterialEmissiveTextureBinding = 39;
inline constexpr uint32_t kEngineMaterialOcclusionTextureBinding = 40;
inline constexpr uint32_t kEngineMaterialReservedMin = 39;
inline constexpr uint32_t kEngineMaterialReservedMax = 40;

/// std140 parameter metadata stored in the package parameter table.
struct ShaderParamInfo {
    std::string name;
    uint8_t type{0};  // 0 float, 1 int, 2 vec2, 3 vec3, 4 vec4, 5 mat4
    uint32_t offset{0};
    uint32_t size{0};
};

/// Reflected descriptor binding metadata stored in the package binding table.
struct ShaderBindingInfo {
    std::string name;
    uint16_t set{0};
    uint16_t binding{0};
    uint16_t descriptor_type{0};  // matches rhi::DescriptorType
    uint16_t stage_flags{0};      // matches rhi::ShaderStageType bits
    uint32_t descriptor_count{0};
};

/// Returns true when a material descriptor binding is owned by the engine and
/// must not be used by a custom .mat texture. Besides the base bindings
/// (0, 2, 8, 9, 10..20, 25) this covers the shadow reserved range [32, 38].
bool is_engine_reserved_material_binding(uint32_t binding);

/// Minimal texture binding description used to validate .mat texture slots
/// against a compiled shader variant's reflected bindings.
struct MaterialTextureBindingRef {
    std::string name;
    uint32_t binding{0};
};

/// Validate custom material texture bindings against the allowed range, the
/// engine-reserved set and a variant's reflected binding list. Returns false
/// and fills `error` with a clear reason when a collision is detected.
bool validate_custom_texture_bindings(
    const std::vector<ShaderBindingInfo>& reflected_bindings,
    const std::vector<MaterialTextureBindingRef>& textures,
    std::string* error = nullptr);

/// Reflected push constant range stored in the package push constant table.
struct ShaderPushConstantInfo {
    uint32_t offset{0};
    uint32_t size{0};
    uint16_t stage_flags{0};  // matches rhi::ShaderStageType bits
};

/// Views into the package SPIR-V blob for one shader variant.
struct MaterialShaderVariantView {
    const uint8_t* vert{nullptr};
    uint32_t vert_size{0};
    const uint8_t* frag{nullptr};
    uint32_t frag_size{0};
    const std::vector<ShaderBindingInfo>* bindings{nullptr};
    const std::vector<ShaderPushConstantInfo>* push_constants{nullptr};
};

class MaterialPackage;

/// One unique compiled shader referenced by one or more materials.
class MaterialShaderEntry {
public:
    bool lit() const { return _lit; }
    bool has_environment() const { return _has_env; }
    uint32_t param_block_size() const { return _param_block_size; }
    uint32_t param_block_binding() const { return _param_block_binding; }
    const std::vector<ShaderParamInfo>& params() const { return _params; }
    uint64_t source_hash() const { return _source_hash; }

    bool has_vertex_stage() const { return _has_vertex_stage; }
    bool has_fragment_stage() const { return _has_fragment_stage; }
    const std::string& vertex_entry_point() const { return _vert_entry; }
    const std::string& fragment_entry_point() const { return _frag_entry; }

    /// Union of reflected bindings across all variants of this shader.
    const std::vector<ShaderBindingInfo>& bindings() const { return _bindings; }
    /// Find a reflected binding number by name (returns false when absent).
    bool find_binding(const std::string& name, uint32_t& out_binding) const;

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
        std::vector<ShaderBindingInfo> bindings;
        std::vector<ShaderPushConstantInfo> push_constants;
    };

    bool _lit{false};
    bool _has_env{false};
    uint32_t _param_block_size{0};
    uint32_t _param_block_binding{0};
    uint64_t _source_hash{0};
    bool _has_vertex_stage{true};
    bool _has_fragment_stage{true};
    std::string _vert_entry{"main"};
    std::string _frag_entry{"main"};
    std::vector<ShaderParamInfo> _params;
    std::vector<ShaderBindingInfo> _bindings;
    std::vector<std::pair<std::string, VariantEntry>> _variants;
    const uint8_t* _blob{nullptr};
    uint32_t _blob_size{0};
};

/// Scoped cache for parsed .zmat material packages. Owned by a
/// VirtualFileSystem/AssetManager so cache lifetime is tied to the engine
/// context instead of process-global static state.
class MaterialPackageCache {
public:
    MaterialPackageCache() = default;
    ~MaterialPackageCache() = default;

    MaterialPackageCache(const MaterialPackageCache&) = delete;
    MaterialPackageCache& operator=(const MaterialPackageCache&) = delete;

    std::shared_ptr<const MaterialPackage> load(
        const platform::VirtualFileSystem& vfs,
        const std::string& path,
        std::string* error = nullptr);
    /// Drop any cached package and re-read from the VFS.
    std::shared_ptr<const MaterialPackage> reload(
        const platform::VirtualFileSystem& vfs,
        const std::string& path,
        std::string* error = nullptr);
    void erase(const std::string& path);
    void clear();
    bool contains(const std::string& path) const;
    size_t size() const;

private:
    mutable std::mutex _mutex;
    std::unordered_map<std::string, std::shared_ptr<const MaterialPackage>> _packages;
};

/// Parses compiled .zmat material packages.
///
/// The loader never asserts on missing files; load() returns nullptr when the
/// file cannot be read or parsed. Cache ownership lives on the
/// VirtualFileSystem/AssetManager; the two-argument static overload uses the
/// active VFS compatibility context.
class MaterialPackage {
public:
    /// Load (or fetch from active VFS cache) a .zmat package. `path` is
    /// resolved through the active Platform VFS. When `error` is non-null it
    /// receives a human readable reason on failure.
    static std::shared_ptr<const MaterialPackage> load(
        const std::string& path, std::string* error = nullptr);

    /// Load (or fetch from the given VFS's scoped cache) a .zmat package.
    static std::shared_ptr<const MaterialPackage> load(
        const platform::VirtualFileSystem& vfs,
        const std::string& path,
        std::string* error = nullptr);

    /// Explicitly re-read a package through the active VFS cache.
    static std::shared_ptr<const MaterialPackage> reload(
        const std::string& path, std::string* error = nullptr);

    bool valid() const { return _valid; }
    const std::string& path() const { return _path; }
    uint16_t format_version() const { return _format_version; }
    bool has_binding_metadata() const { return _has_binding_metadata; }

    /// Material manifest entries (JSON array under "materials").
    const Json::Value& materials() const { return _materials; }

    /// Find a compiled shader by key. Returns nullptr when absent.
    const MaterialShaderEntry* get_shader(const std::string& key) const;

private:
    friend class MaterialPackageCache;
    bool parse(std::string* error);
    static std::shared_ptr<MaterialPackage> parse_package(
        const std::string& path, const std::string& raw, std::string* error);

    std::string _path;

    // Raw file content stored as 32-bit words so the blob base is 4-byte
    // aligned, which SPIR-V requires.
    std::vector<uint32_t> _storage;
    const uint8_t* _data{nullptr};
    uint32_t _size{0};

    bool _valid{false};
    uint16_t _format_version{0};
    bool _has_binding_metadata{false};
    Json::Value _materials;
    std::unordered_map<std::string, MaterialShaderEntry> _shaders;
};

}  // namespace core
}  // namespace zr