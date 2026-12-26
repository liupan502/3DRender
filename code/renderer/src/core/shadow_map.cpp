#include <core/shadow_map.h>

#include <core/render_world.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace zr {
namespace core {

namespace {

glm::vec3 safe_normalize(const glm::vec3& value, const glm::vec3& fallback) {
    const float length_sq = glm::dot(value, value);
    if (length_sq <= 1e-8f) {
        return fallback;
    }
    return value / std::sqrt(length_sq);
}

bool is_finite_vec3(const glm::vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
           std::isfinite(value.z);
}

}  // namespace

bool extract_shadow_frustum_planes(const glm::mat4& light_view_proj,
                                   ShadowFrustum& out) {
    out = ShadowFrustum{};
    const glm::mat4& m = light_view_proj;
    // GLM matrices are column-major: row i is (m[0][i], m[1][i], m[2][i],
    // m[3][i]). Clip coordinates are row . (x, y, z, 1).
    const glm::vec4 row0(m[0][0], m[1][0], m[2][0], m[3][0]);
    const glm::vec4 row1(m[0][1], m[1][1], m[2][1], m[3][1]);
    const glm::vec4 row2(m[0][2], m[1][2], m[2][2], m[3][2]);
    const glm::vec4 row3(m[0][3], m[1][3], m[2][3], m[3][3]);

    // Vulkan/D3D zero-to-one depth: inside when -w <= x <= w, -w <= y <= w
    // and 0 <= z <= w.
    const glm::vec4 raw_planes[6] = {
        row3 + row0,
        row3 - row0,
        row3 + row1,
        row3 - row1,
        row2,
        row3 - row2,
    };
    for (int i = 0; i < 6; ++i) {
        const float len = glm::length(glm::vec3(raw_planes[i]));
        if (!(len > 1e-8f) || !std::isfinite(len)) {
            return false;
        }
        const glm::vec4 plane = raw_planes[i] / len;
        if (!std::isfinite(plane.x) || !std::isfinite(plane.y) ||
            !std::isfinite(plane.z) || !std::isfinite(plane.w)) {
            return false;
        }
        out.planes[i] = plane;
    }
    out.valid = true;
    return true;
}

bool shadow_frustum_intersects_aabb(const ShadowFrustum& frustum,
                                    const sg::BoundingBox& bounds) {
    // Conservative inclusion when either input is invalid: unknown bounds or
    // a degenerate light matrix must never over-cull a caster.
    if (!frustum.valid || !bounds.valid) {
        return true;
    }
    const glm::vec3 center = bounds.center();
    const glm::vec3 half_extent = (bounds.max - bounds.min) * 0.5f;
    for (const glm::vec4& plane : frustum.planes) {
        const float center_distance =
            plane.x * center.x + plane.y * center.y + plane.z * center.z +
            plane.w;
        const float radius =
            std::abs(plane.x) * half_extent.x +
            std::abs(plane.y) * half_extent.y +
            std::abs(plane.z) * half_extent.z;
        if (center_distance + radius < 0.0f) {
            return false;
        }
    }
    return true;
}

uint32_t clamp_shadow_cascade_count(uint32_t requested,
                                    uint32_t max_cascades) {
    const uint32_t upper = std::max(1u, std::min(
        max_cascades == 0 ? kMaxShadowCascades : max_cascades,
        kMaxShadowCascades));
    return std::clamp(requested == 0 ? 1u : requested, 1u, upper);
}

CascadeSplits compute_cascade_splits(float camera_near, float camera_far,
                                     float max_distance, uint32_t cascade_count,
                                     float split_lambda) {
    CascadeSplits splits;
    const uint32_t requested_count = clamp_shadow_cascade_count(cascade_count);

    const float near_plane = std::max(camera_near, 1e-4f);
    float far_limit = camera_far;
    if (max_distance > 0.0f) {
        far_limit = std::min(far_limit, max_distance);
    }
    if (!(far_limit > near_plane) || !std::isfinite(far_limit)) {
        // Tiny or degenerate range: keep a single safe cascade rather than
        // producing non-monotonic or NaN splits.
        const float fallback_far = std::isfinite(far_limit)
            ? std::max(far_limit, near_plane + 1e-3f)
            : near_plane + 1e-3f;
        splits.count = 1;
        splits.far_depths[0] = fallback_far;
        return splits;
    }

    const float range = far_limit - near_plane;
    if (requested_count == 1 || range <= 1e-3f) {
        splits.count = 1;
        splits.far_depths[0] = far_limit;
        return splits;
    }

    const float lambda = std::clamp(split_lambda, 0.0f, 1.0f);
    float previous = near_plane;
    for (uint32_t i = 0; i < requested_count; ++i) {
        const float p = static_cast<float>(i + 1) /
                        static_cast<float>(requested_count);
        const float log_split =
            near_plane * std::pow(far_limit / near_plane, p);
        const float linear_split = near_plane + range * p;
        float split = lambda * log_split + (1.0f - lambda) * linear_split;
        if (i + 1 == requested_count) {
            split = far_limit;
        } else {
            split = std::clamp(split, previous + 1e-5f, far_limit);
        }
        splits.far_depths[i] = split;
        previous = split;
    }
    splits.count = requested_count;
    return splits;
}

CascadeSelection select_shadow_cascade(float view_depth,
                                       const CascadeSplits& splits,
                                       float blend_fraction) {
    CascadeSelection selection;
    if (splits.count == 0) {
        return selection;
    }
    const uint32_t count = std::min(splits.count, kMaxShadowCascades);
    const float depth = std::max(view_depth, 0.0f);
    const float last_split = splits.far_depths[count - 1];
    if (depth > last_split) {
        return selection;
    }

    uint32_t primary = count - 1;
    for (uint32_t i = 0; i < count; ++i) {
        if (depth <= splits.far_depths[i]) {
            primary = i;
            break;
        }
    }

    selection.shadowed = true;
    selection.primary = primary;
    selection.secondary = primary;
    selection.blend = 0.0f;

    const float band_fraction = std::clamp(blend_fraction, 0.0f, 0.5f);
    if (band_fraction <= 0.0f) {
        return selection;
    }
    const float near_split = primary == 0 ? 0.0f : splits.far_depths[primary - 1];
    const float far_split = splits.far_depths[primary];
    const float range = std::max(far_split - near_split, 1e-6f);
    const float band = range * band_fraction;
    if (depth <= far_split - band) {
        return selection;
    }
    selection.blend = std::clamp((depth - (far_split - band)) / band,
                                 0.0f, 1.0f);
    // For the final cascade the secondary index is the unshadowed sentinel
    // (count), which fades shadows out towards max_distance.
    selection.secondary = primary + 1;
    return selection;
}

bool compute_camera_frustum_slice_corners(const glm::mat4& camera_view,
                                          const glm::mat4& camera_proj,
                                          float slice_near, float slice_far,
                                          std::array<glm::vec3, 8>& out_corners) {
    if (!(slice_far > slice_near) || !std::isfinite(slice_near) ||
        !std::isfinite(slice_far)) {
        return false;
    }
    const float near_distance = std::max(slice_near, 1e-4f);
    const float far_distance = slice_far;

    glm::mat4 inv_proj;
    glm::mat4 inv_view;
    try {
        inv_proj = glm::inverse(camera_proj);
        inv_view = glm::inverse(camera_view);
    } catch (...) {
        return false;
    }

    // The engine's perspective projection uses the OpenGL [-1, 1] depth
    // convention (glm::perspective without GLM_FORCE_DEPTH_ZERO_TO_ONE).
    // Probe it and fall back to [0, 1] if a projection uses zero-to-one depth.
    float near_ndc_z = -1.0f;
    auto view_point_at_ndc = [&](float nx, float ny, float nz,
                                 glm::vec3& out) -> bool {
        const glm::vec4 p = inv_proj * glm::vec4(nx, ny, nz, 1.0f);
        if (std::abs(p.w) <= 1e-8f) {
            return false;
        }
        out = glm::vec3(p / p.w);
        return is_finite_vec3(out);
    };
    glm::vec3 probe;
    if (!view_point_at_ndc(0.0f, 0.0f, near_ndc_z, probe) ||
        !(probe.z < -1e-5f)) {
        near_ndc_z = 0.0f;
        if (!view_point_at_ndc(0.0f, 0.0f, near_ndc_z, probe) ||
            !(probe.z < -1e-5f)) {
            return false;
        }
    }

    const float ndc_x[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
    const float ndc_y[4] = {-1.0f, -1.0f, 1.0f, 1.0f};
    for (int i = 0; i < 4; ++i) {
        glm::vec3 near_point;
        if (!view_point_at_ndc(ndc_x[i], ndc_y[i], near_ndc_z, near_point)) {
            return false;
        }
        const float depth = -near_point.z;
        if (!(depth > 1e-6f)) {
            return false;
        }
        const glm::vec3 ray = near_point / depth;  // view-space ray with z = -1
        const glm::vec3 near_view = ray * near_distance;
        const glm::vec3 far_view = ray * far_distance;
        const glm::vec4 near_world = inv_view * glm::vec4(near_view, 1.0f);
        const glm::vec4 far_world = inv_view * glm::vec4(far_view, 1.0f);
        out_corners[i] = glm::vec3(near_world);
        out_corners[i + 4] = glm::vec3(far_world);
        if (!is_finite_vec3(out_corners[i]) ||
            !is_finite_vec3(out_corners[i + 4])) {
            return false;
        }
    }
    return true;
}

DirectionalShadowFit compute_directional_shadow_fit(
        const glm::vec3& light_direction,
        const sg::BoundingBox& world_bounds,
        uint32_t map_size) {
    DirectionalShadowFit fit;
    if (!world_bounds.valid || map_size == 0) {
        return fit;
    }

    const glm::vec3 direction =
        safe_normalize(light_direction, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 center = world_bounds.center();
    const float radius = std::max(world_bounds.radius(), 1e-3f);
    const float padding = std::max(radius * 0.05f, 0.05f);
    const float half_extent = radius + padding;
    const float distance = half_extent * 2.0f;
    const float texel = (2.0f * half_extent) / static_cast<float>(map_size);

    const glm::vec3 up_reference =
        std::abs(direction.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f)
                                     : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 eye = center + direction * distance;
    glm::mat4 view = glm::lookAt(eye, center, up_reference);

    // Snap the light-space center to the shadow map texel grid.
    const glm::mat3 rotation(view);
    const glm::vec3 rotated_center = rotation * center;
    const float snapped_x = std::floor(rotated_center.x / texel) * texel;
    const float snapped_y = std::floor(rotated_center.y / texel) * texel;
    view[3][0] = -snapped_x;
    view[3][1] = -snapped_y;

    glm::mat4 projection = glm::orthoRH_ZO(
        -half_extent, half_extent, -half_extent, half_extent,
        0.01f, distance + half_extent);
    // Match the camera projection convention used by the main pass so culling
    // behaves consistently in Vulkan's y-down NDC space.
    projection[1][1] *= -1.0f;

    fit.valid = true;
    fit.light_view = view;
    fit.light_projection = projection;
    fit.light_view_proj = projection * view;
    fit.light_direction = direction;
    fit.center = center;
    fit.half_extent = half_extent;
    fit.world_texel_size = texel;
    fit.near_plane = 0.01f;
    fit.far_plane = distance + half_extent;
    return fit;
}

DirectionalShadowFit compute_directional_shadow_cascade_fit(
        const glm::vec3& light_direction,
        const std::array<glm::vec3, 8>& frustum_corners,
        const sg::BoundingBox& scene_bounds,
        uint32_t map_size) {
    DirectionalShadowFit fit;
    if (map_size == 0) {
        return fit;
    }
    for (const glm::vec3& corner : frustum_corners) {
        if (!is_finite_vec3(corner)) {
            return fit;
        }
    }

    const glm::vec3 direction =
        safe_normalize(light_direction, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::vec3 up_reference =
        std::abs(direction.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f)
                                     : glm::vec3(0.0f, 1.0f, 0.0f);

    glm::vec3 center(0.0f);
    for (const glm::vec3& corner : frustum_corners) {
        center += corner;
    }
    center /= static_cast<float>(frustum_corners.size());

    // Use the same lookAt basis as compute_directional_shadow_fit so the
    // y-flipped projection and sampling convention stay consistent.
    const glm::mat4 base_view =
        glm::lookAt(center + direction, center, up_reference);
    const glm::mat3 rotation(base_view);

    auto light_point = [&](const glm::vec3& p) {
        return rotation * p;
    };

    glm::vec3 first = light_point(frustum_corners[0]);
    float min_x = first.x, max_x = first.x;
    float min_y = first.y, max_y = first.y;
    float min_z = first.z, max_z = first.z;
    for (const glm::vec3& corner : frustum_corners) {
        const glm::vec3 lp = light_point(corner);
        min_x = std::min(min_x, lp.x);
        max_x = std::max(max_x, lp.x);
        min_y = std::min(min_y, lp.y);
        max_y = std::max(max_y, lp.y);
        min_z = std::min(min_z, lp.z);
        max_z = std::max(max_z, lp.z);
    }

    // Include scene bounds in the light-space depth range so casters that sit
    // outside the camera slice still contribute to this cascade.
    if (scene_bounds.valid) {
        for (int i = 0; i < 8; ++i) {
            const glm::vec3 corner(
                (i & 1) ? scene_bounds.max.x : scene_bounds.min.x,
                (i & 2) ? scene_bounds.max.y : scene_bounds.min.y,
                (i & 4) ? scene_bounds.max.z : scene_bounds.min.z);
            const glm::vec3 lp = light_point(corner);
            min_z = std::min(min_z, lp.z);
            max_z = std::max(max_z, lp.z);
        }
    }

    if (!std::isfinite(min_x) || !std::isfinite(max_x) ||
        !std::isfinite(min_y) || !std::isfinite(max_y) ||
        !std::isfinite(min_z) || !std::isfinite(max_z)) {
        return fit;
    }

    const float center_x = 0.5f * (min_x + max_x);
    const float center_y = 0.5f * (min_y + max_y);
    const float half_x = 0.5f * (max_x - min_x);
    const float half_y = 0.5f * (max_y - min_y);
    float half_extent = std::max(half_x, half_y);
    if (!std::isfinite(half_extent) || half_extent <= 1e-6f) {
        half_extent = 1e-2f;
    }
    const float padding = std::max(half_extent * 0.02f, 0.01f);
    half_extent += padding;
    const float texel = (2.0f * half_extent) / static_cast<float>(map_size);

    // Snap the light-space center to whole shadow map texels for stability.
    const float snapped_x = std::floor(center_x / texel) * texel;
    const float snapped_y = std::floor(center_y / texel) * texel;

    // Depth plane sits in front of the scene along the light direction.
    const float eye_plane = max_z + 1.0f;
    const float near_plane = std::max(0.01f, eye_plane - max_z);
    float far_plane = eye_plane - min_z;
    if (!(far_plane > near_plane + 1e-4f)) {
        far_plane = near_plane + 1e-3f;
    }

    glm::mat4 view = base_view;
    view[3][0] = -snapped_x;
    view[3][1] = -snapped_y;
    view[3][2] = -eye_plane;

    glm::mat4 projection = glm::orthoRH_ZO(
        -half_extent, half_extent, -half_extent, half_extent,
        near_plane, far_plane);
    projection[1][1] *= -1.0f;

    fit.valid = true;
    fit.light_view = view;
    fit.light_projection = projection;
    fit.light_view_proj = projection * view;
    fit.light_direction = direction;
    fit.center = center;
    fit.half_extent = half_extent;
    fit.world_texel_size = texel;
    fit.near_plane = near_plane;
    fit.far_plane = far_plane;
    return fit;
}

SpotShadowFit compute_spot_shadow_fit(const glm::vec3& light_position,
                                      const glm::vec3& light_direction,
                                      float outer_angle_cos,
                                      float inner_angle_cos,
                                      float range,
                                      uint32_t map_size) {
    SpotShadowFit fit;
    if (map_size == 0 || !is_finite_vec3(light_position) ||
        !is_finite_vec3(light_direction) || !std::isfinite(range) ||
        !(range > 0.0f)) {
        return fit;
    }
    const glm::vec3 direction =
        safe_normalize(light_direction, glm::vec3(0.0f, 0.0f, -1.0f));
    // The lighting shader attenuates outside outer_angle_cos; add a small
    // angular margin so the shadow map covers the full lit cone boundary.
    const float clamped_outer = std::clamp(outer_angle_cos, 0.0f, 0.9999f);
    float half_angle = std::acos(clamped_outer) + 0.02f;
    half_angle = std::clamp(half_angle, glm::radians(1.0f),
                            glm::radians(85.0f));

    float near_plane = std::clamp(range * 0.002f, 0.05f, 0.5f);
    if (!(near_plane < range * 0.5f)) {
        near_plane = std::max(range * 1e-3f, 1e-3f);
    }
    const float far_plane = range;

    const glm::vec3 up_reference =
        std::abs(direction.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f)
                                     : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::mat4 view = glm::lookAt(
        light_position, light_position + direction, up_reference);
    glm::mat4 projection = glm::perspectiveRH_ZO(
        2.0f * half_angle, 1.0f, near_plane, far_plane);
    // Match the main/directional shadow projection convention so culling and
    // sampling stay consistent.
    projection[1][1] *= -1.0f;

    fit.valid = true;
    fit.light_view = view;
    fit.light_projection = projection;
    fit.light_view_proj = projection * view;
    fit.light_position = light_position;
    fit.light_direction = direction;
    fit.outer_angle_cos = outer_angle_cos;
    fit.inner_angle_cos = inner_angle_cos;
    fit.range = range;
    fit.near_plane = near_plane;
    fit.far_plane = far_plane;
    return fit;
}

PointShadowFit compute_point_shadow_fit(const glm::vec3& light_position,
                                        float range,
                                        uint32_t face_size) {
    PointShadowFit fit;
    if (face_size == 0 || !is_finite_vec3(light_position) ||
        !std::isfinite(range) || !(range > 0.0f)) {
        return fit;
    }

    float near_plane = std::clamp(range * 0.002f, 0.05f, 0.5f);
    if (!(near_plane < range * 0.5f)) {
        near_plane = std::max(range * 1e-3f, 1e-3f);
    }
    const float far_plane = range;

    // Face order follows the cube map table: +X, -X, +Y, -Y, +Z, -Z. The up
    // vectors orient each face to match Vulkan/OpenGL cube map (s,t) lookup.
    static const glm::vec3 kFaceDirections[kPointShadowFaceCount] = {
        { 1.0f,  0.0f,  0.0f},
        {-1.0f,  0.0f,  0.0f},
        { 0.0f,  1.0f,  0.0f},
        { 0.0f, -1.0f,  0.0f},
        { 0.0f,  0.0f,  1.0f},
        { 0.0f,  0.0f, -1.0f},
    };
    static const glm::vec3 kFaceUps[kPointShadowFaceCount] = {
        { 0.0f, -1.0f,  0.0f},
        { 0.0f, -1.0f,  0.0f},
        { 0.0f,  0.0f,  1.0f},
        { 0.0f,  0.0f, -1.0f},
        { 0.0f, -1.0f,  0.0f},
        { 0.0f, -1.0f,  0.0f},
    };

    // No y-flip: the rasterized face orientation must match the cube sampler's
    // top-left (s,t) mapping. Point cube passes compensate winding with a
    // clockwise front face.
    const glm::mat4 projection =
        glm::perspectiveRH_ZO(glm::radians(90.0f), 1.0f, near_plane, far_plane);
    for (uint32_t face = 0; face < kPointShadowFaceCount; ++face) {
        const glm::vec3& face_dir = kFaceDirections[face];
        fit.face_directions[face] = face_dir;
        fit.face_light_view[face] =
            glm::lookAt(light_position, light_position + face_dir,
                        kFaceUps[face]);
        fit.face_light_projection[face] = projection;
        fit.face_light_view_proj[face] =
            projection * fit.face_light_view[face];
    }

    fit.valid = true;
    fit.light_position = light_position;
    fit.range = range;
    fit.near_plane = near_plane;
    fit.far_plane = far_plane;
    return fit;
}

bool point_cube_face_uv(const glm::vec3& direction, uint32_t& out_face,
                        glm::vec2& out_uv) {
    const float ax = std::abs(direction.x);
    const float ay = std::abs(direction.y);
    const float az = std::abs(direction.z);
    float ma = 0.0f;
    float sc = 0.0f;
    float tc = 0.0f;
    if (ax >= ay && ax >= az) {
        ma = ax;
        if (direction.x >= 0.0f) {
            out_face = 0;  // +X
            sc = -direction.z;
            tc = -direction.y;
        } else {
            out_face = 1;  // -X
            sc = direction.z;
            tc = -direction.y;
        }
    } else if (ay >= ax && ay >= az) {
        ma = ay;
        if (direction.y >= 0.0f) {
            out_face = 2;  // +Y
            sc = direction.x;
            tc = direction.z;
        } else {
            out_face = 3;  // -Y
            sc = direction.x;
            tc = -direction.z;
        }
    } else {
        ma = az;
        if (direction.z >= 0.0f) {
            out_face = 4;  // +Z
            sc = direction.x;
            tc = -direction.y;
        } else {
            out_face = 5;  // -Z
            sc = -direction.x;
            tc = -direction.y;
        }
    }
    if (!(ma > 1e-8f) || !std::isfinite(ma)) {
        return false;
    }
    out_uv = glm::vec2(
        std::clamp(0.5f * (sc / ma + 1.0f), 0.0f, 1.0f),
        std::clamp(0.5f * (tc / ma + 1.0f), 0.0f, 1.0f));
    return true;
}

float point_shadow_reference_depth(float distance, float near_plane,
                                   float far_plane) {
    if (!(far_plane > near_plane) || !(distance > near_plane) ||
        !std::isfinite(distance) || !std::isfinite(near_plane) ||
        !std::isfinite(far_plane)) {
        return distance <= near_plane ? 0.0f : 1.0f;
    }
    if (distance >= far_plane) {
        return 1.0f;
    }
    const float depth =
        far_plane * (distance - near_plane) /
        (distance * (far_plane - near_plane));
    return std::clamp(depth, 0.0f, 1.0f);
}

std::vector<uint32_t> assign_shadow_slots(const std::vector<bool>& enabled,
                                          uint32_t capacity) {
    std::vector<uint32_t> slots(enabled.size(), kInvalidShadowSlot);
    uint32_t next_slot = 0;
    for (size_t i = 0; i < enabled.size(); ++i) {
        if (!enabled[i] || next_slot >= capacity) {
            continue;
        }
        slots[i] = next_slot++;
    }
    return slots;
}

bool is_shadow_caster(const MaterialSnapshot& material, bool transparent) {
    if (!material.cast_shadow) {
        return false;
    }
    if (transparent && !material.alpha_mask) {
        return false;
    }
    return true;
}

ShadowGlobalsData make_shadow_globals(const DirectionalShadowSnapshot& shadow,
                                      ShadowDebugMode debug_mode) {
    return make_shadow_globals(
        shadow,
        std::array<SpotShadowSnapshot, kMaxShadowedSpotLights>{},
        std::array<PointShadowSnapshot, kMaxShadowedPointLights>{},
        debug_mode);
}

ShadowGlobalsData make_shadow_globals(
        const DirectionalShadowSnapshot& shadow,
        const std::array<SpotShadowSnapshot, kMaxShadowedSpotLights>& spots,
        const std::array<PointShadowSnapshot, kMaxShadowedPointLights>& points,
        ShadowDebugMode debug_mode) {
    ShadowGlobalsData globals{};
    for (uint32_t i = 0; i < kMaxShadowCascades; ++i) {
        globals.light_view_proj[i] = shadow.cascade_light_view_proj[i];
    }
    globals.camera_view = shadow.camera_view;

    auto sanitize_light_size = [](float value) {
        return (std::isfinite(value) && value >= 0.0f) ? value : 0.0f;
    };

    const uint32_t cascade_count = shadow.enabled
        ? std::min(shadow.cascade_count, kMaxShadowCascades)
        : 0;
    if (shadow.enabled) {
        globals.pcss_params[kShadowPcssDirectionalIndex] = glm::vec4(
            static_cast<float>(shadow_quality_to_uint(
                normalize_shadow_quality(shadow.quality))),
            sanitize_light_size(shadow.light_size),
            shadow.near_plane,
            shadow.far_plane);
        globals.params = glm::vec4(
            1.0f,
            shadow.depth_bias,
            shadow.normal_bias,
            shadow.softness);
        globals.params2 = glm::vec4(
            static_cast<float>(shadow.map_size),
            shadow.max_distance,
            static_cast<float>(shadow.light_index),
            static_cast<float>(shadow.caster_count));
        globals.split_depths = glm::vec4(
            shadow.split_depths[0],
            shadow.split_depths[1],
            shadow.split_depths[2],
            shadow.split_depths[3]);
        globals.cascade_info = glm::vec4(
            static_cast<float>(cascade_count),
            shadow.blend_fraction,
            static_cast<float>(shadow_debug_mode_to_uint(debug_mode)),
            0.0f);
    } else {
        globals.params = glm::vec4(0.0f);
        globals.params2 = glm::vec4(
            static_cast<float>(shadow.map_size), 0.0f, -1.0f, 0.0f);
        globals.split_depths = glm::vec4(0.0f);
        globals.cascade_info = glm::vec4(
            0.0f,
            shadow.blend_fraction,
            static_cast<float>(shadow_debug_mode_to_uint(debug_mode)),
            0.0f);
    }

    for (const auto& spot : spots) {
        if (!spot.enabled || spot.light_index >= kMaxShadowedSpotLights) {
            continue;
        }
        const uint32_t index = spot.light_index;
        globals.spot_light_view_proj[index] = spot.light_view_proj;
        globals.spot_shadow_params[index] = glm::vec4(
            1.0f,
            static_cast<float>(spot.slot_index),
            spot.depth_bias,
            spot.normal_bias);
        globals.spot_shadow_params2[index] = glm::vec4(
            spot.softness,
            static_cast<float>(spot.map_size),
            0.0f,
            0.0f);
        globals.pcss_params[kShadowPcssSpotIndexBase + index] = glm::vec4(
            static_cast<float>(shadow_quality_to_uint(
                normalize_shadow_quality(spot.quality))),
            sanitize_light_size(spot.light_size),
            spot.near_plane,
            spot.far_plane);
    }

    for (const auto& point : points) {
        if (!point.enabled || point.light_index >= kMaxShadowedPointLights) {
            continue;
        }
        const uint32_t index = point.light_index;
        globals.point_shadow_params[index] = glm::vec4(
            1.0f,
            static_cast<float>(point.cube_layer),
            point.near_plane,
            point.far_plane);
        globals.point_shadow_params2[index] = glm::vec4(
            point.depth_bias,
            point.normal_bias,
            point.softness,
            static_cast<float>(point.map_size));
        globals.pcss_params[kShadowPcssPointIndexBase + index] = glm::vec4(
            static_cast<float>(shadow_quality_to_uint(
                normalize_shadow_quality(point.quality))),
            sanitize_light_size(point.light_size),
            point.near_plane,
            point.far_plane);
    }
    return globals;
}

ShadowGlobalsData make_shadow_globals(const RenderWorld& world) {
    return make_shadow_globals(
        world.shadow, world.spot_shadows, world.point_shadows,
        world.shadow.debug_mode);
}

}  // namespace core
}  // namespace zr
