#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include <core/shadow_data.h>
#include <scenegraph/bounding_box.h>

namespace zr {
namespace sg {
class Material;
}
namespace core {
struct MaterialSnapshot;
struct DirectionalShadowSnapshot;
class RenderWorld;

/// Six world-space frustum planes extracted from a light view-projection
/// matrix using the Vulkan/D3D [0,1] NDC depth range. Plane normals point
/// inside the frustum (inside test: dot(plane, vec4(point, 1)) >= 0).
struct ShadowFrustum {
    std::array<glm::vec4, 6> planes{};
    bool valid{false};
};

/// Extract normalized frustum planes from a zero-to-one depth projection
/// matrix (orthographic or perspective, including the shadow y-flip).
bool extract_shadow_frustum_planes(const glm::mat4& light_view_proj,
                                   ShadowFrustum& out);

/// Conservative AABB / frustum intersection: returns true when the bounds
/// are invalid or the frustum is invalid so callers never over-cull unknown
/// geometry.
bool shadow_frustum_intersects_aabb(const ShadowFrustum& frustum,
                                    const sg::BoundingBox& bounds);

/// Orthographic directional light shadow fit. Forward-compatible with future
/// cascade splits: each split can call the same fit with a sub-bounds region.
struct DirectionalShadowFit {
    bool valid{false};
    glm::mat4 light_view{1.0f};
    glm::mat4 light_projection{1.0f};
    glm::mat4 light_view_proj{1.0f};
    glm::vec3 light_direction{0.0f, 0.0f, -1.0f};
    glm::vec3 center{0.0f};
    float half_extent{0.0f};
    float world_texel_size{0.0f};
    float near_plane{0.01f};
    float far_plane{100.0f};
};

/// Clamp a requested per-light cascade count into the supported range.
uint32_t clamp_shadow_cascade_count(uint32_t requested,
                                    uint32_t max_cascades = kMaxShadowCascades);

/// Practical PSSM split scheme: blended logarithmic/linear split distances
/// (view-space far depths) over [camera_near, min(camera_far, max_distance)].
/// `split_lambda` of 1 is fully logarithmic, 0 is fully linear. Degenerate
/// inputs (cascade_count == 1 or a tiny range) fall back to a single cascade.
struct CascadeSplits {
    uint32_t count{0};
    std::array<float, kMaxShadowCascades> far_depths{};
};

CascadeSplits compute_cascade_splits(float camera_near, float camera_far,
                                     float max_distance, uint32_t cascade_count,
                                     float split_lambda = 0.5f);

/// Result of selecting a cascade for a view-space depth. `secondary` may equal
/// `primary` when no blend is active, or `splits.count` to indicate the
/// unshadowed sentinel for the final max-distance fade.
struct CascadeSelection {
    bool shadowed{false};
    uint32_t primary{0};
    uint32_t secondary{0};
    float blend{0.0f};
};

CascadeSelection select_shadow_cascade(float view_depth,
                                       const CascadeSplits& splits,
                                       float blend_fraction);

/// Compute the 8 world-space corners of a camera frustum slice [slice_near,
/// slice_far] (view-space positive distances). Uses the camera view/projection
/// so it matches the engine's perspective convention.
bool compute_camera_frustum_slice_corners(const glm::mat4& camera_view,
                                          const glm::mat4& camera_proj,
                                          float slice_near, float slice_far,
                                          std::array<glm::vec3, 8>& out_corners);

/// Fit an orthographic projection around world_bounds along light_direction
/// (the direction pointing from the scene toward the light). The light-space
/// translation is snapped to whole texels to keep sampling stable.
DirectionalShadowFit compute_directional_shadow_fit(
        const glm::vec3& light_direction,
        const sg::BoundingBox& world_bounds,
        uint32_t map_size);

/// Fit a directional shadow cascade around a camera frustum slice. The light
/// space XY extent is tight around the slice corners; the depth range also
/// covers `scene_bounds` so casters outside the slice still render. The
/// light-space translation is snapped to whole texels and y-flip matches
/// compute_directional_shadow_fit.
DirectionalShadowFit compute_directional_shadow_cascade_fit(
        const glm::vec3& light_direction,
        const std::array<glm::vec3, 8>& frustum_corners,
        const sg::BoundingBox& scene_bounds,
        uint32_t map_size);

/// Perspective spot shadow fit. The cone is derived from the spot outer cone
/// half-angle with a small safety margin and the far plane is clamped to the
/// light range.
struct SpotShadowFit {
    bool valid{false};
    glm::mat4 light_view{1.0f};
    glm::mat4 light_projection{1.0f};
    glm::mat4 light_view_proj{1.0f};
    glm::vec3 light_position{0.0f};
    glm::vec3 light_direction{0.0f, 0.0f, -1.0f};
    float outer_angle_cos{0.0f};
    float inner_angle_cos{0.0f};
    float range{0.0f};
    float near_plane{0.05f};
    float far_plane{0.0f};
};

SpotShadowFit compute_spot_shadow_fit(const glm::vec3& light_position,
                                      const glm::vec3& light_direction,
                                      float outer_angle_cos,
                                      float inner_angle_cos,
                                      float range,
                                      uint32_t map_size);

/// Cube shadow fit: six 90-degree perspective faces (+X,-X,+Y,-Y,+Z,-Z) with
/// the face orientation matching the Vulkan/OpenGL cube map sampling table.
/// The cube faces intentionally do not apply the camera y-flip; callers must
/// compensate the pipeline front-face winding for cube passes.
struct PointShadowFit {
    bool valid{false};
    glm::vec3 light_position{0.0f};
    float range{0.0f};
    float near_plane{0.05f};
    float far_plane{0.0f};
    std::array<glm::mat4, kPointShadowFaceCount> face_light_view{};
    std::array<glm::mat4, kPointShadowFaceCount> face_light_projection{};
    std::array<glm::mat4, kPointShadowFaceCount> face_light_view_proj{};
    std::array<glm::vec3, kPointShadowFaceCount> face_directions{};
};

PointShadowFit compute_point_shadow_fit(const glm::vec3& light_position,
                                        float range,
                                        uint32_t face_size);

/// CPU mirror of the cube map face selection table. Given a direction from
/// the light, returns the cube face index and the (s,t) face coordinate in
/// [0,1].
bool point_cube_face_uv(const glm::vec3& direction, uint32_t& out_face,
                        glm::vec2& out_uv);

/// CPU mirror of the perspective depth reference used by shadow maps. The
/// stored depth is nonlinear (RH_ZO with common near/far planes); `distance`
/// is the depth along the shadow camera forward axis (for point cube faces
/// this is the major-axis component length of the light-to-fragment vector,
/// not the Euclidean distance).
float point_shadow_reference_depth(float distance, float near_plane,
                                   float far_plane);

/// Deterministically assign shadow slots to enabled shadow-casting lights.
/// Enabled lights are compacted in light order into [0, capacity); disabled
/// lights and overflow lights receive kInvalidShadowSlot and fall back to
/// unshadowed rendering.
std::vector<uint32_t> assign_shadow_slots(const std::vector<bool>& enabled,
                                          uint32_t capacity);

/// Material/state selection rule for shadow casters: cast-shadow enabled,
/// opaque casters and alpha-mask materials cast; blended transparent
/// materials do not.
bool is_shadow_caster(const MaterialSnapshot& material, bool transparent);

/// Pack the render-world shadow snapshot into the material shader's
/// ShadowGlobals UBO layout.
ShadowGlobalsData make_shadow_globals(const DirectionalShadowSnapshot& shadow,
                                      ShadowDebugMode debug_mode =
                                          ShadowDebugMode::Off);

/// Extended ShadowGlobals packing including spot and point shadow snapshots.
ShadowGlobalsData make_shadow_globals(
        const DirectionalShadowSnapshot& directional,
        const std::array<SpotShadowSnapshot, kMaxShadowedSpotLights>& spot,
        const std::array<PointShadowSnapshot, kMaxShadowedPointLights>& point,
        ShadowDebugMode debug_mode = ShadowDebugMode::Off);

/// Pack all shadow snapshots from a RenderWorld.
ShadowGlobalsData make_shadow_globals(const RenderWorld& world);

}  // namespace core
}  // namespace zr
