#pragma once

#include <array>
#include <cstdint>

#include <glm/glm.hpp>

namespace zr {
namespace core {

/// Maximum number of cascades supported by the shadow pipeline and shader
/// layouts. Per-light ShadowSettings::cascade_count is clamped to 1..max.
inline constexpr uint32_t kMaxShadowCascades = 4;

/// Fixed-capacity shadow slot budgets for non-directional lights. These match
/// the engine light limits (kMaxSpotLights / kMaxPointLights = 3). Enabled
/// shadow-casting lights are selected deterministically in light order; the
/// first N enabled lights receive slots 0..N-1 and any overflow lights fall
/// back to unshadowed rendering.
inline constexpr uint32_t kMaxShadowedSpotLights = 3;
inline constexpr uint32_t kMaxShadowedPointLights = 3;
inline constexpr uint32_t kPointShadowFaceCount = 6;

/// Sentinel slot returned by shadow slot assignment for lights that are
/// disabled or overflow the fixed budget.
inline constexpr uint32_t kInvalidShadowSlot = UINT32_MAX;

/// Shadow pass UBO slots form one flat index space: directional cascades use
/// the first kMaxShadowCascades slots, spot lights follow, and point cube faces
/// use six slots per point light cube. The main pass uses descriptor-set
/// variant 0; shadow pass variants are (ubo slot + 1).
inline constexpr uint32_t kMaxShadowUboSlots =
    kMaxShadowCascades +
    kMaxShadowedSpotLights +
    kMaxShadowedPointLights * kPointShadowFaceCount;

inline constexpr uint32_t shadow_directional_ubo_slot(uint32_t cascade) {
    return cascade < kMaxShadowCascades ? cascade : kMaxShadowCascades - 1;
}

inline constexpr uint32_t shadow_spot_ubo_slot(uint32_t slot) {
    return kMaxShadowCascades +
           (slot < kMaxShadowedSpotLights ? slot : kMaxShadowedSpotLights - 1);
}

inline constexpr uint32_t shadow_point_ubo_slot(uint32_t cube_slot,
                                                uint32_t face) {
    const uint32_t cube = cube_slot < kMaxShadowedPointLights
        ? cube_slot : kMaxShadowedPointLights - 1;
    const uint32_t clamped_face = face < kPointShadowFaceCount
        ? face : kPointShadowFaceCount - 1;
    return kMaxShadowCascades + kMaxShadowedSpotLights +
           cube * kPointShadowFaceCount + clamped_face;
}

/// Engine-reserved material descriptor bindings for the shadow system.
/// The legacy custom-material texture range [21, 31] belongs to user textures,
/// so shadow sampler bindings added after the base directional shadow map live
/// in the high reserved range [32, 38]. Keep these values in sync with
/// code/shaders/material/shadow.frag and material_package.cpp.
inline constexpr uint32_t kShadowMaterialBindingSpotMap = 32;
inline constexpr uint32_t kShadowMaterialBindingPointMap = 33;
inline constexpr uint32_t kShadowMaterialBindingDirectionalRaw = 34;
inline constexpr uint32_t kShadowMaterialBindingSpotRaw = 35;
inline constexpr uint32_t kShadowMaterialBindingPointRaw = 36;
inline constexpr uint32_t kShadowMaterialBindingReservedMin = 32;
inline constexpr uint32_t kShadowMaterialBindingReservedMax = 38;

static_assert(kShadowMaterialBindingReservedMin > 31,
              "shadow material bindings must stay outside custom texture range");
static_assert(kShadowMaterialBindingSpotMap >= kShadowMaterialBindingReservedMin &&
              kShadowMaterialBindingSpotMap <= kShadowMaterialBindingReservedMax,
              "shadow material binding out of reserved range");
static_assert(kShadowMaterialBindingPointMap >= kShadowMaterialBindingReservedMin &&
              kShadowMaterialBindingPointMap <= kShadowMaterialBindingReservedMax,
              "shadow material binding out of reserved range");
static_assert(kShadowMaterialBindingDirectionalRaw >= kShadowMaterialBindingReservedMin &&
              kShadowMaterialBindingDirectionalRaw <= kShadowMaterialBindingReservedMax,
              "shadow material binding out of reserved range");
static_assert(kShadowMaterialBindingSpotRaw >= kShadowMaterialBindingReservedMin &&
              kShadowMaterialBindingSpotRaw <= kShadowMaterialBindingReservedMax,
              "shadow material binding out of reserved range");
static_assert(kShadowMaterialBindingPointRaw >= kShadowMaterialBindingReservedMin &&
              kShadowMaterialBindingPointRaw <= kShadowMaterialBindingReservedMax,
              "shadow material binding out of reserved range");

/// Upper bound accepted for shadow map resolutions. Larger configuration
/// values are clamped to avoid accidental huge allocations; zero remains a
/// valid "disabled / no shadow map" value.
inline constexpr uint32_t kMaxShadowMapResolution = 8192;

inline constexpr uint32_t normalize_shadow_map_resolution(uint32_t size) {
    return size > kMaxShadowMapResolution ? kMaxShadowMapResolution : size;
}

/// Debug visualization mode for the shadow system. Values match the debug mode
/// packed into ShadowGlobals::cascade_info.z and consumed by material shaders
/// (CascadeTint) and the debug overlay pass (AtlasPreview).
enum class ShadowDebugMode : uint32_t {
    Off = 0,
    CascadeTint = 1,
    AtlasPreview = 2,
};

inline constexpr uint32_t shadow_debug_mode_to_uint(ShadowDebugMode mode) {
    return static_cast<uint32_t>(mode);
}

inline constexpr bool is_valid_shadow_debug_mode(ShadowDebugMode mode) {
    return mode == ShadowDebugMode::Off ||
           mode == ShadowDebugMode::CascadeTint ||
           mode == ShadowDebugMode::AtlasPreview;
}

/// Coerce an out-of-range debug mode back to the safe Off default.
inline constexpr ShadowDebugMode normalize_shadow_debug_mode(
        ShadowDebugMode mode) {
    return is_valid_shadow_debug_mode(mode) ? mode : ShadowDebugMode::Off;
}

/// Clamp the renderer-wide cascade cap to 1..kMaxShadowCascades; zero selects
/// the maximum (the historical default).
inline constexpr uint32_t normalize_shadow_max_cascades(uint32_t count) {
    if (count == 0) {
        return kMaxShadowCascades;
    }
    return count > kMaxShadowCascades ? kMaxShadowCascades : count;
}

/// Shadow filter quality preset. Pcf keeps the original fixed-radius PCF
/// sampling (default, byte-for-byte compatible with G1-G3 rendering). Pcss
/// enables blocker search + variable penumbra PCF in material/shadow.frag.
enum class ShadowQuality : uint32_t {
    Pcf = 0,
    Pcss = 1,
};

inline constexpr uint32_t shadow_quality_to_uint(ShadowQuality quality) {
    return static_cast<uint32_t>(quality);
}

inline constexpr bool is_valid_shadow_quality(ShadowQuality quality) {
    return quality == ShadowQuality::Pcf || quality == ShadowQuality::Pcss;
}

/// Coerce an out-of-range quality value (for example from a hand-written
/// config cast) back to the safe default PCF filter.
inline constexpr ShadowQuality normalize_shadow_quality(ShadowQuality quality) {
    return is_valid_shadow_quality(quality) ? quality : ShadowQuality::Pcf;
}

/// Resolve the effective filter for one light. Per-light overrides only take
/// effect when explicitly enabled, so the renderer-wide preset governs lights
/// that do not opt out.
inline constexpr ShadowQuality resolve_shadow_quality(
        ShadowQuality global_quality, ShadowQuality light_quality,
        bool use_light_override) {
    return normalize_shadow_quality(
        use_light_override ? light_quality : global_quality);
}

/// Default PCSS light source radius in world units. Only consumed when the
/// effective quality for a light is ShadowQuality::Pcss.
inline constexpr float kDefaultShadowLightSize = 1.0f;

/// Snapshot of one shadow-casting spot light. The light index addresses
/// world.lights.spot; slot_index addresses the layer inside the spot shadow
/// map array.
struct SpotShadowSnapshot {
    bool enabled{false};
    uint32_t light_index{UINT32_MAX};
    uint32_t slot_index{UINT32_MAX};
    uint32_t map_size{1024};
    glm::mat4 light_view_proj{1.0f};
    glm::vec3 light_position{0.0f};
    glm::vec3 light_direction{0.0f, 0.0f, -1.0f};
    float range{0.0f};
    float near_plane{0.05f};
    float far_plane{0.0f};
    float inner_angle_cos{0.0f};
    float outer_angle_cos{0.0f};
    float depth_bias{0.0015f};
    float normal_bias{0.02f};
    float softness{1.0f};
    float light_size{kDefaultShadowLightSize};
    ShadowQuality quality{ShadowQuality::Pcf};
};

/// Snapshot of one shadow-casting point light. The light index addresses
/// world.lights.point. base_array_layer is the raw face index into the cube
/// array texture (slot_index * 6); cube_layer is the cube index used by
/// samplerCubeArrayShadow.
struct PointShadowSnapshot {
    bool enabled{false};
    uint32_t light_index{UINT32_MAX};
    uint32_t slot_index{UINT32_MAX};
    uint32_t base_array_layer{0};
    uint32_t cube_layer{0};
    uint32_t map_size{512};
    glm::vec3 light_position{0.0f};
    float range{0.0f};
    float near_plane{0.05f};
    float far_plane{0.0f};
    std::array<glm::mat4, kPointShadowFaceCount> face_light_view{};
    std::array<glm::mat4, kPointShadowFaceCount> face_light_projection{};
    std::array<glm::mat4, kPointShadowFaceCount> face_light_view_proj{};
    float depth_bias{0.0015f};
    float normal_bias{0.02f};
    float softness{1.0f};
    float light_size{kDefaultShadowLightSize};
    ShadowQuality quality{ShadowQuality::Pcf};
};

/// Global shadow parameters bound to material shaders. Layout matches the
/// std140 ShadowGlobals block in code/shaders/material/shadow.frag.
struct ShadowGlobalsData {
    /// Per-cascade light view-projection matrices (cascade 0..3).
    std::array<glm::mat4, kMaxShadowCascades> light_view_proj;
    /// Camera view matrix used to compute view-space depth for cascade
    /// selection and max-distance clipping.
    glm::mat4 camera_view{1.0f};
    /// x = active shadow count (0 disables sampling), y = depth bias,
    /// z = normal bias, w = PCF softness radius in texels. Directional only.
    glm::vec4 params{0.0f};
    /// x = shadow map resolution, y = max distance, z = shadowed directional
    /// light index, w = caster count.
    glm::vec4 params2{0.0f};
    /// x..w = view-space far split distances of cascades 0..3.
    glm::vec4 split_depths{0.0f};
    /// x = cascade count, y = cascade blend fraction, z = debug mode,
    /// w = reserved.
    glm::vec4 cascade_info{0.0f};
    /// Spot shadow view-projection matrices indexed by spot light index.
    std::array<glm::mat4, kMaxShadowedSpotLights> spot_light_view_proj{};
    /// Per spot light: x = enabled (0/1), y = shadow array layer,
    /// z = depth bias, w = normal bias.
    std::array<glm::vec4, kMaxShadowedSpotLights> spot_shadow_params{};
    /// Per spot light: x = PCF softness, y = shadow map size, z/w reserved.
    std::array<glm::vec4, kMaxShadowedSpotLights> spot_shadow_params2{};
    /// Per point light: x = enabled (0/1), y = cube layer index,
    /// z = near plane, w = far plane.
    std::array<glm::vec4, kMaxShadowedPointLights> point_shadow_params{};
    /// Per point light: x = depth bias, y = normal bias, z = PCF softness,
    /// w = face map size.
    std::array<glm::vec4, kMaxShadowedPointLights> point_shadow_params2{};
    /// PCSS parameters. Slot 0 = directional, slots 1..3 = spot lights (by
    /// light index), slots 4..6 = point lights (by light index). Each entry:
    /// x = effective quality (0 = PCF, 1 = PCSS), y = light_size (world
    /// units), z/w = near/far planes (directional cascade 0 / spot / point).
    std::array<glm::vec4,
               1 + kMaxShadowedSpotLights + kMaxShadowedPointLights>
        pcss_params{};
};

inline constexpr uint32_t kShadowPcssDirectionalIndex = 0;
inline constexpr uint32_t kShadowPcssSpotIndexBase = 1;
inline constexpr uint32_t kShadowPcssPointIndexBase =
    1 + kMaxShadowedSpotLights;

static_assert(sizeof(ShadowGlobalsData) == 880,
              "ShadowGlobalsData must match the std140 shader block size");

/// Per-caster shadow pass parameters. Layout matches ShadowUBO in
/// code/shaders/shadow.*.
struct ShadowUniformBufferObject {
    glm::mat4 light_view_proj{1.0f};
    /// x = alpha cutoff, y = base color alpha, z = texture bound (0/1),
    /// w = alpha cutout enabled (0/1).
    glm::vec4 params{0.0f};
};

inline ShadowUniformBufferObject make_shadow_caster_ubo(
        const glm::mat4& light_view_proj,
        float alpha_cutoff,
        float base_color_alpha,
        bool has_diffuse_texture,
        bool alpha_cutout) {
    ShadowUniformBufferObject ubo;
    ubo.light_view_proj = light_view_proj;
    ubo.params = glm::vec4(alpha_cutoff,
                           base_color_alpha,
                           has_diffuse_texture ? 1.0f : 0.0f,
                           alpha_cutout ? 1.0f : 0.0f);
    return ubo;
}

/// CPU mirror of the shadow fragment alpha-cutout test.
inline bool shadow_alpha_should_discard(
        const ShadowUniformBufferObject& ubo,
        float texture_alpha,
        float vertex_color_alpha) {
    if (ubo.params.w < 0.5f) {
        return false;
    }
    float alpha = ubo.params.y;
    if (ubo.params.z > 0.5f) {
        alpha *= texture_alpha;
    }
    alpha *= vertex_color_alpha;
    return alpha < ubo.params.x;
}

}  // namespace core
}  // namespace zr
