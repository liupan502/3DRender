#version 450
#extension GL_ARB_separate_shader_objects : enable
#extension GL_ARB_shading_language_420pack : enable

#define MAX_DIRECTIONAL_LIGHT_COUNT 5
#define MAX_SPOT_LIGHT_COUNT 3
#define MAX_POINT_LIGHT_COUNT 3

#ifndef DIRECTIONAL_LIGHT_COUNT
#define DIRECTIONAL_LIGHT_COUNT 0
#endif

#ifndef SPOT_LIGHT_COUNT
#define SPOT_LIGHT_COUNT 0
#endif

#ifndef POINT_LIGHT_COUNT
#define POINT_LIGHT_COUNT 0
#endif

struct MaterialVarying {
    vec3 world_position;
    vec3 normal;
    vec2 uv;
    vec2 uv1;
    vec4 color;
};

layout(location = 0) in vec3 v_world_position;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec2 v_uv;
layout(location = 3) in vec4 v_color;
#ifdef MATERIAL_UV1
layout(location = 4) in vec2 v_uv1;
#endif

layout(location = 6) in float obj_visibility;
layout(location = 7) in vec3 current_pdc_pos;
layout(location = 8) in vec3 pre_pdc_pos;

layout(location = 0) out vec4 uFragColor;
layout(location = 1) out vec4 velocity_color;

layout(binding = 10) uniform sampler2D tex_sampler;
layout(binding = 39) uniform sampler2D emissive_tex_sampler;
layout(binding = 40) uniform sampler2D occlusion_tex_sampler;
layout(binding = 18) uniform FragmentUniformBuffer {
    vec4 emissive_color;
    vec4 jitter_info;
    vec4 base_color_factor;
    vec4 shadow_params;
    vec4 texture_params;
} frag_uni_buf;

struct MaterialSurface {
    vec4 base_color;
    vec3 emissive;
    float metallic;
    float roughness;
    float ior;
    float clear_coat;
    float clear_coat_roughness;
    float occlusion;
    float alpha;
};

#ifdef LIGHTING
struct PointLightInfo {
    vec4 color;
    float range_inverse;
};

struct SpotLightInfo {
    vec4 color;
    vec3 direction;
    float range_inverse;
    float inner_angle_cos;
    float outer_angle_cos;
};

layout(binding = 11) uniform PointLightBlock {
    PointLightInfo infos[MAX_POINT_LIGHT_COUNT];
} point_lights;

layout(binding = 12) uniform SpotLightBlock {
    SpotLightInfo infos[MAX_SPOT_LIGHT_COUNT];
} spot_lights;

layout(binding = 13) uniform DirectionalLightBlock {
    vec4 color_intensity;
    vec3 direction;
} directional_light_infos[MAX_DIRECTIONAL_LIGHT_COUNT];

layout(binding = 14) uniform PbrPixelParams {
    float roughness;
    float ior;
    float metallic;
    float clear_coat;
    float clear_coat_roughness;
} pbr_pixel_params;

layout(binding = 19) uniform LightGlobals {
    ivec4 counts;
    vec4 point_positions[MAX_POINT_LIGHT_COUNT];
    vec4 spot_positions[MAX_SPOT_LIGHT_COUNT];
    vec4 camera_position;
} light_globals;

#include "shadow.frag"
#include "brdf.frag"

vec4 base_color;

#ifdef ENVIRONMENT_LIGHT
#include "light_indirect.frag"
#endif

float ior_to_reflectence(float transmitted_ior, float incident_ior) {
    float val = (transmitted_ior - incident_ior) / (transmitted_ior + incident_ior);
    return val * val;
}

vec3 compute_f0(float metallic_value, vec3 albedo, float reflectance) {
    return albedo * metallic_value + (reflectance * (1.0 - metallic_value));
}

vec3 compute_light_color(const MaterialVarying v, const MaterialSurface surface,
                         vec3 light_direction, vec4 light_color_intensity,
                         float attenuation, vec3 f0, vec3 view_dir, float NoV) {
    vec3 normal_vec = normalize(v.normal);
    float NoL = dot(normal_vec, light_direction);
    if (NoL <= 0.0001) {
        return vec3(0.0);
    }

    vec3 h = normalize(light_direction + view_dir);
    float NoH = dot(normal_vec, h);
    float LoH = dot(light_direction, h);
    if (LoH <= 0.0001) {
        return vec3(0.0);
    }

    vec3 specular = distribution(surface.roughness, NoH, h)
                  * visibility(surface.roughness, NoV, NoL)
                  * fresnel(f0, LoH);
    vec3 diffuse = surface.base_color.rgb * (1.0 - surface.metallic) * fd_lambert();

    vec3 color = specular + diffuse;
    if (surface.clear_coat > 0.01) {
        float fcc = 0.0;
        float clear_coat = distribution(surface.clear_coat_roughness, NoH, h)
                         * visibility_clear_coat(LoH)
                         * fresnel(0.04, 1.0, LoH) * surface.clear_coat;
        float scale = 1.0 - fcc;
        color = color * scale + clear_coat;
    }

    return color * light_color_intensity.rgb
         * (light_color_intensity.w * attenuation * NoL);
}

vec3 evaluate_custom_lighting(const MaterialVarying v, const MaterialSurface surface) {
    vec3 normal_vec = normalize(v.normal);
    vec3 view_dir = normalize(light_globals.camera_position.xyz - v.world_position);
    float NoV = max(dot(normal_vec, view_dir), 0.0001);

    float reflectance = ior_to_reflectence(max(1.0, surface.ior), 1.0);
    vec3 f0 = compute_f0(surface.metallic, surface.base_color.rgb, reflectance);
    vec3 combined_color = vec3(0.0);

#ifdef ENVIRONMENT_LIGHT
    base_color = surface.base_color;
    vec3 indirect_color = vec3(0.0);
    evaluate_ibl(normal_vec, view_dir, f0, NoV, surface.roughness, indirect_color);
    combined_color += indirect_color * surface.occlusion;
#endif

    for (int i = 0; i < light_globals.counts.x; ++i) {
        vec3 light_direction = normalize(directional_light_infos[i].direction);
        vec3 directional_color = compute_light_color(v, surface, light_direction,
            directional_light_infos[i].color_intensity, 1.0, f0, view_dir, NoV);
        if (shadow_globals.params.x > 0.5 &&
            frag_uni_buf.shadow_params.x > 0.5 &&
            i == int(shadow_globals.params2.z + 0.5)) {
            directional_color *= evaluate_shadow(v_world_position, normal_vec,
                light_direction);
        }
        combined_color += directional_color;
    }

    for (int i = 0; i < light_globals.counts.y; ++i) {
        vec3 to_light = light_globals.point_positions[i].xyz - v.world_position;
        vec3 ldir = to_light * point_lights.infos[i].range_inverse;
        float attenuation = clamp(1.0 - dot(ldir, ldir), 0.0, 1.0);
        vec3 point_color = compute_light_color(v, surface, normalize(to_light),
            point_lights.infos[i].color, attenuation, f0, view_dir, NoV);
        if (frag_uni_buf.shadow_params.x > 0.5 &&
            shadow_globals.point_shadow_params[i].x > 0.5) {
            point_color *= evaluate_point_shadow(
                i, v_world_position, normal_vec,
                light_globals.point_positions[i].xyz);
        }
        combined_color += point_color;
    }

    for (int i = 0; i < light_globals.counts.z; ++i) {
        vec3 to_light = light_globals.spot_positions[i].xyz - v.world_position;
        vec3 ldir = to_light * spot_lights.infos[i].range_inverse;
        float attenuation = clamp(1.0 - dot(ldir, ldir), 0.0, 1.0);
        vec3 spot_direction = normalize(spot_lights.infos[i].direction);
        float current_angle_cos = dot(spot_direction, -normalize(to_light));
        attenuation *= smoothstep(spot_lights.infos[i].outer_angle_cos,
                                  spot_lights.infos[i].inner_angle_cos,
                                  current_angle_cos);
        vec3 spot_color = compute_light_color(v, surface, normalize(to_light),
            spot_lights.infos[i].color, attenuation, f0, view_dir, NoV);
        if (frag_uni_buf.shadow_params.x > 0.5 &&
            shadow_globals.spot_shadow_params[i].x > 0.5) {
            spot_color *= evaluate_spot_shadow(
                i, v_world_position, normal_vec, normalize(to_light));
        }
        combined_color += spot_color;
    }

    vec3 lit_color = combined_color;
    vec3 debug_tint = shadow_debug_tint(v.world_position);
    if (debug_tint.r >= 0.0) {
        float luma = max(max(lit_color.r, lit_color.g), lit_color.b);
        lit_color = debug_tint * (0.25 + 0.75 * luma);
    }
    return lit_color;
}
#endif

//__MATERIAL_USER_SOURCE__

void main() {
    MaterialVarying material_varying;
    material_varying.world_position = v_world_position;
    material_varying.normal = v_normal;
    if (frag_uni_buf.texture_params.w > 0.5 && !gl_FrontFacing) {
        material_varying.normal = -material_varying.normal;
    }
    material_varying.uv = v_uv;
#ifdef MATERIAL_UV1
    material_varying.uv1 = v_uv1;
#else
    material_varying.uv1 = material_varying.uv;
#endif
    material_varying.color = v_color;

    MaterialSurface surface;
    surface.base_color = texture(tex_sampler, material_varying.uv);
#ifdef VERTEX_COLOR
    surface.base_color *= material_varying.color;
#endif
    surface.base_color *= frag_uni_buf.base_color_factor;
    surface.emissive = vec3(0.0);
    surface.occlusion = 1.0;

#ifdef LIGHTING
    surface.metallic = pbr_pixel_params.metallic;
    surface.roughness = pbr_pixel_params.roughness;
    surface.ior = pbr_pixel_params.ior;
    surface.clear_coat = pbr_pixel_params.clear_coat;
    surface.clear_coat_roughness = pbr_pixel_params.clear_coat_roughness;
#else
    surface.metallic = 0.0;
    surface.roughness = 0.5;
    surface.ior = 1.5;
    surface.clear_coat = 0.0;
    surface.clear_coat_roughness = 0.0;
#endif

    surface.alpha = surface.base_color.a;
    material_surface(material_varying, surface);
    if (frag_uni_buf.shadow_params.z > 0.5 &&
        surface.alpha < frag_uni_buf.shadow_params.y) {
        discard;
    }
    surface.emissive += texture(emissive_tex_sampler, material_varying.uv).rgb
                      * frag_uni_buf.emissive_color.rgb;

    vec2 occlusion_uv = material_varying.uv;
#ifdef MATERIAL_UV1
    if (frag_uni_buf.texture_params.y > 0.5) {
        occlusion_uv = material_varying.uv1;
    }
#endif
    float occlusion_sample = texture(occlusion_tex_sampler, occlusion_uv).r;
    surface.occlusion = mix(1.0, occlusion_sample, frag_uni_buf.texture_params.x);

    vec4 color = surface.base_color;
    color.a = surface.alpha;
#ifdef LIGHTING
    color.rgb = evaluate_custom_lighting(material_varying, surface);
#endif
    color.rgb += surface.emissive;
    color.a *= obj_visibility;
    uFragColor = color;

    velocity_color = vec4(0.0, 0.0, 0.0, 1.0);
    velocity_color.xy = (pre_pdc_pos - current_pdc_pos).xy;
    if (frag_uni_buf.jitter_info.x < 0.0001) {
        velocity_color.xy = vec2(1000.0, 1000.0);
    }
}
