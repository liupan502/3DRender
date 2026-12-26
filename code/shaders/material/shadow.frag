// Shadow sampler bindings live in the engine-reserved high range [32, 38] so
// they never overlap the legacy custom-material texture range [21, 31].
layout(binding = 8) uniform sampler2DArrayShadow shadow_map;
layout(binding = 32) uniform sampler2DArrayShadow spot_shadow_map;
layout(binding = 33) uniform samplerCubeArrayShadow point_shadow_map;
layout(binding = 34) uniform sampler2DArray shadow_map_raw;
layout(binding = 35) uniform sampler2DArray spot_shadow_map_raw;
layout(binding = 36) uniform samplerCubeArray point_shadow_map_raw;
layout(binding = 9) uniform ShadowGlobals {
    mat4 light_view_proj[4];
    mat4 camera_view;
    vec4 params;
    vec4 params2;
    vec4 split_depths;
    vec4 cascade_info;
    mat4 spot_light_view_proj[3];
    vec4 spot_shadow_params[3];
    vec4 spot_shadow_params2[3];
    vec4 point_shadow_params[3];
    vec4 point_shadow_params2[3];
    vec4 pcss_params[7];
} shadow_globals;

const int SHADOW_MAX_CASCADES = 4;
const int SHADOW_MAX_SPOT_LIGHTS = 3;
const int SHADOW_MAX_POINT_LIGHTS = 3;
const int SHADOW_PCSS_DIRECTIONAL_SLOT = 0;
const int SHADOW_PCSS_SPOT_SLOT_BASE = 1;
const int SHADOW_PCSS_POINT_SLOT_BASE = 1 + SHADOW_MAX_SPOT_LIGHTS;
const int SHADOW_PCSS_BLOCKER_SAMPLES = 12;
const int SHADOW_PCSS_FILTER_SAMPLES = 12;
const float SHADOW_PCSS_MAX_SEARCH_TEXELS = 12.0;
const float SHADOW_PCSS_MAX_PENUMBRA_TEXELS = 16.0;
const float SHADOW_PCSS_GOLDEN_ANGLE = 2.399963229728653;

int shadow_cascade_count() {
    return clamp(int(shadow_globals.cascade_info.x + 0.5), 0, SHADOW_MAX_CASCADES);
}

float shadow_split_depth(int index) {
    if (index <= 0) {
        return shadow_globals.split_depths.x;
    }
    if (index == 1) {
        return shadow_globals.split_depths.y;
    }
    if (index == 2) {
        return shadow_globals.split_depths.z;
    }
    return shadow_globals.split_depths.w;
}

float shadow_view_depth(vec3 world_position) {
    return -(shadow_globals.camera_view * vec4(world_position, 1.0)).z;
}

bool shadow_select_cascade(float view_depth, int count,
                           out int primary, out int secondary, out float blend) {
    primary = 0;
    secondary = 0;
    blend = 0.0;
    if (count <= 0) {
        return false;
    }
    if (view_depth > shadow_split_depth(count - 1)) {
        return false;
    }
    primary = count - 1;
    for (int i = 0; i < SHADOW_MAX_CASCADES; ++i) {
        if (i >= count) {
            break;
        }
        if (view_depth <= shadow_split_depth(i)) {
            primary = i;
            break;
        }
    }
    float far_split = shadow_split_depth(primary);
    float near_split = primary == 0 ? 0.0 : shadow_split_depth(primary - 1);
    float range = max(far_split - near_split, 1e-6);
    float band = range * clamp(shadow_globals.cascade_info.y, 0.0, 0.5);
    secondary = primary;
    if (band > 1e-6 && view_depth > far_split - band) {
        blend = clamp((view_depth - (far_split - band)) / band, 0.0, 1.0);
        // secondary == count is the unshadowed sentinel used to fade out the
        // last cascade near max_distance.
        secondary = primary + 1;
    }
    return true;
}

float shadow_sample_cascade(int cascade, vec3 world_position, vec3 normal,
                            vec3 light_direction) {
    int count = shadow_cascade_count();
    if (cascade < 0 || cascade >= count) {
        return 1.0;
    }
    vec3 offset_position = world_position + normal * shadow_globals.params.z;
    vec4 clip_position =
        shadow_globals.light_view_proj[cascade] * vec4(offset_position, 1.0);
    vec3 ndc = clip_position.xyz / clip_position.w;
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (ndc.z <= 0.0 || ndc.z >= 1.0 ||
        uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        return 1.0;
    }

    float NoL = clamp(dot(normalize(normal), normalize(light_direction)), 0.0, 1.0);
    float bias = shadow_globals.params.y * (1.25 - 0.75 * NoL);
    float reference_depth = ndc.z - bias;
    float texel = 1.0 / max(shadow_globals.params2.x, 1.0);
    float radius = max(shadow_globals.params.w, 0.5);
    float layer = float(cascade);

    float sum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 offset = vec2(float(x), float(y)) * texel * radius;
            sum += texture(shadow_map, vec4(uv + offset, layer, reference_depth));
        }
    }
    return sum / 9.0;
}

// Deterministic Vogel-disk sample rotated per pixel to avoid structured
// banding without introducing temporal noise.
vec2 shadow_pcss_disk_sample(int index, int count, float rotation) {
    float fi = float(index);
    float radius = sqrt((fi + 0.5) / float(count));
    float angle = fi * SHADOW_PCSS_GOLDEN_ANGLE + rotation;
    return vec2(cos(angle), sin(angle)) * radius;
}

float shadow_pcss_rotation() {
    return fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) *
                 43758.5453) * 6.2831853;
}

bool shadow_uv_in_bounds(vec2 uv) {
    return uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0;
}

float shadow_projection_x_scale(mat4 light_matrix) {
    vec3 row0_xyz =
        vec3(light_matrix[0][0], light_matrix[1][0], light_matrix[2][0]);
    return max(length(row0_xyz), 1e-6);
}

// Orthographic RH_ZO light matrix maps distance d from the light eye plane
// to NDC z = (d - near) / (far - near). The projection scale row gives
// (far - near) = -1 / A where A = -length(row2.xyz).
float shadow_ortho_depth_span(mat4 light_matrix) {
    vec3 row2_xyz =
        vec3(light_matrix[0][2], light_matrix[1][2], light_matrix[2][2]);
    float a = -max(length(row2_xyz), 1e-8);
    return -1.0 / a;
}

// Inverse of the cube/spot RH_ZO perspective depth mapping.
float shadow_perspective_linear_depth(float ndc_z, float near_plane,
                                      float far_plane) {
    float denom = far_plane - ndc_z * (far_plane - near_plane);
    if (denom <= 1e-6) {
        return far_plane;
    }
    return (near_plane * far_plane) / denom;
}

float shadow_sample_cascade_pcss(int cascade, vec3 world_position, vec3 normal,
                                 vec3 light_direction) {
    int count = shadow_cascade_count();
    if (cascade < 0 || cascade >= count) {
        return 1.0;
    }
    vec3 offset_position = world_position + normal * shadow_globals.params.z;
    mat4 light_matrix = shadow_globals.light_view_proj[cascade];
    vec4 clip_position = light_matrix * vec4(offset_position, 1.0);
    if (abs(clip_position.w) <= 1e-6) {
        return 1.0;
    }
    vec3 ndc = clip_position.xyz / clip_position.w;
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (ndc.z <= 0.0 || ndc.z >= 1.0 || !shadow_uv_in_bounds(uv)) {
        return 1.0;
    }

    float map_size = max(shadow_globals.params2.x, 1.0);
    float texel = 1.0 / map_size;
    float NoL = clamp(dot(normalize(normal), normalize(light_direction)), 0.0, 1.0);
    float bias = shadow_globals.params.y * (1.25 - 0.75 * NoL);
    float reference_depth = ndc.z - bias;
    float layer = float(cascade);
    float softness = max(shadow_globals.params.w, 0.5);
    vec4 pcss = shadow_globals.pcss_params[SHADOW_PCSS_DIRECTIONAL_SLOT];
    float light_size = max(pcss.y, 0.0);

    float depth_span = shadow_ortho_depth_span(light_matrix);
    float near_plane = max(pcss.z, 1e-4);
    float receiver_depth = near_plane + ndc.z * depth_span;
    receiver_depth = max(receiver_depth, near_plane);
    float texels_per_world = map_size * shadow_projection_x_scale(light_matrix) * 0.5;
    float relative_depth = clamp(
        (receiver_depth - near_plane) / max(receiver_depth, 1e-4), 0.0, 1.0);
    float search_texels = clamp(
        light_size * relative_depth * texels_per_world,
        1.0, SHADOW_PCSS_MAX_SEARCH_TEXELS);

    float rotation = shadow_pcss_rotation();
    float blocker_distance_sum = 0.0;
    int blocker_count = 0;
    for (int i = 0; i < SHADOW_PCSS_BLOCKER_SAMPLES; ++i) {
        vec2 sample_uv = uv +
            shadow_pcss_disk_sample(i, SHADOW_PCSS_BLOCKER_SAMPLES, rotation) *
            (search_texels * texel);
        if (!shadow_uv_in_bounds(sample_uv)) {
            continue;
        }
        float stored_depth =
            texture(shadow_map_raw, vec3(sample_uv, layer)).r;
        if (stored_depth < reference_depth) {
            float blocker_depth = near_plane + stored_depth * depth_span;
            blocker_distance_sum += max(blocker_depth, near_plane);
            ++blocker_count;
        }
    }
    if (blocker_count == 0) {
        return 1.0;
    }
    float average_blocker = blocker_distance_sum / float(blocker_count);
    float penumbra_world = light_size *
        max(receiver_depth - average_blocker, 0.0) /
        max(average_blocker, 1e-4);
    float penumbra_texels = clamp(
        penumbra_world * softness * texels_per_world,
        1.0, SHADOW_PCSS_MAX_PENUMBRA_TEXELS);

    float rotation2 = rotation + 1.5707963;
    float sum = 0.0;
    for (int i = 0; i < SHADOW_PCSS_FILTER_SAMPLES; ++i) {
        vec2 sample_uv = uv +
            shadow_pcss_disk_sample(i, SHADOW_PCSS_FILTER_SAMPLES, rotation2) *
            (penumbra_texels * texel);
        sum += texture(shadow_map, vec4(sample_uv, layer, reference_depth));
    }
    return sum / float(SHADOW_PCSS_FILTER_SAMPLES);
}

float evaluate_shadow(vec3 world_position, vec3 normal, vec3 light_direction) {
    if (shadow_globals.params.x < 0.5) {
        return 1.0;
    }
    int count = shadow_cascade_count();
    if (count <= 0) {
        return 1.0;
    }
    float view_depth = shadow_view_depth(world_position);
    if (view_depth > shadow_globals.params2.y) {
        return 1.0;
    }
    int primary;
    int secondary;
    float blend;
    if (!shadow_select_cascade(view_depth, count, primary, secondary, blend)) {
        return 1.0;
    }
    bool use_pcss =
        shadow_globals.pcss_params[SHADOW_PCSS_DIRECTIONAL_SLOT].x > 0.5;
    float shadow_primary = use_pcss
        ? shadow_sample_cascade_pcss(primary, world_position, normal,
                                     light_direction)
        : shadow_sample_cascade(primary, world_position, normal,
                                light_direction);
    if (blend <= 0.0) {
        return shadow_primary;
    }
    float shadow_secondary = 1.0;
    if (secondary < count) {
        shadow_secondary = use_pcss
            ? shadow_sample_cascade_pcss(secondary, world_position, normal,
                                         light_direction)
            : shadow_sample_cascade(secondary, world_position, normal,
                                    light_direction);
    }
    return mix(shadow_primary, shadow_secondary, blend);
}

float evaluate_spot_shadow(int light_index, vec3 world_position, vec3 normal,
                           vec3 light_direction) {
    if (light_index < 0 || light_index >= SHADOW_MAX_SPOT_LIGHTS) {
        return 1.0;
    }
    vec4 shadow_params = shadow_globals.spot_shadow_params[light_index];
    if (shadow_params.x < 0.5) {
        return 1.0;
    }
    vec4 shadow_params2 = shadow_globals.spot_shadow_params2[light_index];
    vec3 offset_position = world_position + normal * shadow_params.w;
    vec4 clip_position =
        shadow_globals.spot_light_view_proj[light_index] *
        vec4(offset_position, 1.0);
    if (clip_position.w <= 1e-5) {
        return 1.0;
    }
    vec3 ndc = clip_position.xyz / clip_position.w;
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (ndc.z <= 0.0 || ndc.z >= 1.0 ||
        uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        return 1.0;
    }

    float NoL = clamp(dot(normalize(normal), normalize(light_direction)), 0.0, 1.0);
    float bias = shadow_params.z * (1.25 - 0.75 * NoL);
    float reference_depth = ndc.z - bias;
    float texel = 1.0 / max(shadow_params2.y, 1.0);
    float layer = shadow_params.y;

    if (shadow_globals.pcss_params[SHADOW_PCSS_SPOT_SLOT_BASE + light_index].x >
        0.5) {
        mat4 light_matrix = shadow_globals.spot_light_view_proj[light_index];
        vec4 pcss =
            shadow_globals.pcss_params[SHADOW_PCSS_SPOT_SLOT_BASE + light_index];
        float light_size = max(pcss.y, 0.0);
        float near_plane = max(pcss.z, 1e-4);
        float far_plane = max(pcss.w, near_plane + 1e-4);
        float softness = max(shadow_params2.x, 0.5);
        float map_size = max(shadow_params2.y, 1.0);
        float p00 = shadow_projection_x_scale(light_matrix);
        float receiver_depth = max(clip_position.w, near_plane);
        float search_texels = clamp(
            light_size * p00 * map_size / (2.0 * receiver_depth),
            1.0, SHADOW_PCSS_MAX_SEARCH_TEXELS);

        float rotation = shadow_pcss_rotation();
        float blocker_distance_sum = 0.0;
        int blocker_count = 0;
        for (int i = 0; i < SHADOW_PCSS_BLOCKER_SAMPLES; ++i) {
            vec2 sample_uv = uv +
                shadow_pcss_disk_sample(i, SHADOW_PCSS_BLOCKER_SAMPLES, rotation) *
                (search_texels * texel);
            if (!shadow_uv_in_bounds(sample_uv)) {
                continue;
            }
            float stored_depth =
                texture(spot_shadow_map_raw, vec3(sample_uv, layer)).r;
            if (stored_depth < reference_depth) {
                blocker_distance_sum += shadow_perspective_linear_depth(
                    stored_depth, near_plane, far_plane);
                ++blocker_count;
            }
        }
        if (blocker_count == 0) {
            return 1.0;
        }
        float average_blocker = blocker_distance_sum / float(blocker_count);
        float penumbra_texels = clamp(
            light_size * max(receiver_depth - average_blocker, 0.0) * p00 *
                map_size * softness /
                (2.0 * max(receiver_depth * average_blocker, 1e-4)),
            1.0, SHADOW_PCSS_MAX_PENUMBRA_TEXELS);

        float rotation2 = rotation + 1.5707963;
        float sum = 0.0;
        for (int i = 0; i < SHADOW_PCSS_FILTER_SAMPLES; ++i) {
            vec2 sample_uv = uv +
                shadow_pcss_disk_sample(i, SHADOW_PCSS_FILTER_SAMPLES, rotation2) *
                (penumbra_texels * texel);
            sum += texture(spot_shadow_map,
                           vec4(sample_uv, layer, reference_depth));
        }
        return sum / float(SHADOW_PCSS_FILTER_SAMPLES);
    }

    float radius = max(shadow_params2.x, 0.5);
    float sum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 offset = vec2(float(x), float(y)) * texel * radius;
            sum += texture(spot_shadow_map,
                           vec4(uv + offset, layer, reference_depth));
        }
    }
    return sum / 9.0;
}

float evaluate_point_shadow(int light_index, vec3 world_position, vec3 normal,
                            vec3 light_position) {
    if (light_index < 0 || light_index >= SHADOW_MAX_POINT_LIGHTS) {
        return 1.0;
    }
    vec4 shadow_params = shadow_globals.point_shadow_params[light_index];
    if (shadow_params.x < 0.5) {
        return 1.0;
    }
    vec4 shadow_params2 = shadow_globals.point_shadow_params2[light_index];
    vec3 offset_position = world_position + normal * shadow_params2.y;
    vec3 to_fragment = offset_position - light_position;
    float euclidean_distance = length(to_fragment);
    if (euclidean_distance <= 1e-6) {
        return 1.0;
    }
    // Cube face projections are 90-degree perspectives looking along the
    // selected major axis, so the stored depth is driven by the component
    // along that axis (max |component|), not the Euclidean ray distance.
    float axis_distance = max(abs(to_fragment.x),
                              max(abs(to_fragment.y), abs(to_fragment.z)));
    float near_plane = shadow_params.z;
    float far_plane = shadow_params.w;
    if (axis_distance <= near_plane || axis_distance >= far_plane ||
        far_plane <= near_plane) {
        return 1.0;
    }
    vec3 direction = to_fragment / euclidean_distance;
    // Match the nonlinear RH_ZO depth stored by the 90-degree cube face
    // perspective projection.
    float reference_depth = far_plane * (axis_distance - near_plane) /
        (axis_distance * (far_plane - near_plane));
    float NoL = clamp(dot(normalize(normal), normalize(-direction)), 0.0, 1.0);
    float bias = shadow_params2.x * (1.25 - 0.75 * NoL);
    reference_depth = clamp(reference_depth - bias, 0.0, 1.0);
    float layer = shadow_params.y;
    float texel = 1.0 / max(shadow_params2.w, 1.0);

    vec3 up_axis = abs(direction.y) < 0.99
        ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up_axis, direction));
    vec3 bitangent = cross(direction, tangent);

    if (shadow_globals.pcss_params[SHADOW_PCSS_POINT_SLOT_BASE + light_index].x >
        0.5) {
        vec4 pcss =
            shadow_globals.pcss_params[SHADOW_PCSS_POINT_SLOT_BASE + light_index];
        float light_size = max(pcss.y, 0.0);
        float softness = max(shadow_params2.z, 0.5);
        float map_size = max(shadow_params2.w, 1.0);
        float search_texels = clamp(
            light_size * map_size * 0.5 /
                max(axis_distance * 0.5, near_plane),
            1.0, SHADOW_PCSS_MAX_SEARCH_TEXELS);
        float search_angle = 2.0 * texel * search_texels;

        float rotation = shadow_pcss_rotation();
        float blocker_distance_sum = 0.0;
        int blocker_count = 0;
        for (int i = 0; i < SHADOW_PCSS_BLOCKER_SAMPLES; ++i) {
            vec2 disk =
                shadow_pcss_disk_sample(i, SHADOW_PCSS_BLOCKER_SAMPLES, rotation);
            vec3 sample_dir = normalize(direction +
                tangent * (disk.x * search_angle) +
                bitangent * (disk.y * search_angle));
            float stored_depth =
                texture(point_shadow_map_raw, vec4(sample_dir, layer)).r;
            if (stored_depth < reference_depth) {
                blocker_distance_sum += shadow_perspective_linear_depth(
                    stored_depth, near_plane, far_plane);
                ++blocker_count;
            }
        }
        if (blocker_count == 0) {
            return 1.0;
        }
        float average_blocker = blocker_distance_sum / float(blocker_count);
        float penumbra_angle = light_size *
            max(axis_distance - average_blocker, 0.0) /
            max(average_blocker * axis_distance, 1e-4);
        float penumbra_texels = clamp(
            penumbra_angle * map_size * 0.5 * softness,
            1.0, SHADOW_PCSS_MAX_PENUMBRA_TEXELS);
        float pcf_angle = 2.0 * texel * penumbra_texels;

        float rotation2 = rotation + 1.5707963;
        float sum = 0.0;
        for (int i = 0; i < SHADOW_PCSS_FILTER_SAMPLES; ++i) {
            vec2 disk =
                shadow_pcss_disk_sample(i, SHADOW_PCSS_FILTER_SAMPLES, rotation2);
            vec3 sample_dir = normalize(direction +
                tangent * (disk.x * pcf_angle) +
                bitangent * (disk.y * pcf_angle));
            sum += texture(point_shadow_map,
                           vec4(sample_dir, layer), reference_depth);
        }
        return sum / float(SHADOW_PCSS_FILTER_SAMPLES);
    }

    float radius = max(shadow_params2.z, 0.5);
    float angular_texel = 2.0 * texel * radius;

    float sum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec3 sample_dir = normalize(direction +
                tangent * (float(x) * angular_texel) +
                bitangent * (float(y) * angular_texel));
            sum += texture(point_shadow_map,
                           vec4(sample_dir, layer), reference_depth);
        }
    }
    return sum / 9.0;
}

vec3 shadow_cascade_tint(int cascade) {
    if (cascade == 0) {
        return vec3(1.0, 0.15, 0.15);
    }
    if (cascade == 1) {
        return vec3(0.15, 1.0, 0.15);
    }
    if (cascade == 2) {
        return vec3(0.15, 0.35, 1.0);
    }
    if (cascade == 3) {
        return vec3(1.0, 0.9, 0.15);
    }
    return vec3(0.5);
}

// Returns a debug tint when ShadowDebugMode::CascadeTint is active, or a
// negative sentinel otherwise. The tint visibly encodes the selected cascade.
vec3 shadow_debug_tint(vec3 world_position) {
    if (shadow_globals.params.x < 0.5 ||
        int(shadow_globals.cascade_info.z + 0.5) != 1) {
        return vec3(-1.0);
    }
    int count = shadow_cascade_count();
    if (count <= 0) {
        return vec3(-1.0);
    }
    float view_depth = shadow_view_depth(world_position);
    if (view_depth > shadow_globals.params2.y) {
        return vec3(0.5);
    }
    int primary;
    int secondary;
    float blend;
    if (!shadow_select_cascade(view_depth, count, primary, secondary, blend)) {
        return vec3(0.5);
    }
    return shadow_cascade_tint(primary);
}