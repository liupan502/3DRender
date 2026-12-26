#version 450
#extension GL_ARB_separate_shader_objects : enable
#extension GL_ARB_shading_language_420pack : enable

#define MAX_DIRECTIONAL_LIGHT_COUNT 5
#define MAX_SPOT_LIGHT_COUNT 3
#define MAX_POINT_LIGHT_COUNT 3
#define MAX_UNIFORM_BUFFER_OBJECT_COUNT 1

#ifndef DIRECTIONAL_LIGHT_COUNT
#define DIRECTIONAL_LIGHT_COUNT 0
#endif

#ifndef SPOT_LIGHT_COUNT
#define SPOT_LIGHT_COUNT 0
#endif

#ifndef POINT_LIGHT_COUNT
#define POINT_LIGHT_COUNT 0
#endif

layout(location = 0) in vec4 a_position;
layout(location = 1) in vec2 a_tex_coord;
layout(location = 2) in vec3 a_normal;

#ifdef SKINNING
layout(location = 3) in vec4 a_blend_weight;
layout(location = 4) in uvec4 a_blend_indices;
#endif

#ifdef VERTEX_COLOR
layout(location = 5) in vec4 a_color;
#endif

#ifdef MATERIAL_UV1
layout(location = 6) in vec2 a_tex_coord_1;
#endif

layout(binding = 0) uniform UniformBufferObject {
    mat4 world_view_projection_mat;
    mat4 inverse_transpose_world_view_mat;
    mat4 world_view_mat;
    mat4 inverse_transpose_world_mat;
    mat4 world_mat;
    vec4 params;
} ubo_arr[MAX_UNIFORM_BUFFER_OBJECT_COUNT];

#ifdef SKINNING
#define MAX_JOINT_NUM 100
layout(binding = 2) uniform UniformMatrixPalettes {
    mat4 joint_matrices[MAX_JOINT_NUM];
    mat4 pre_joint_matrices[MAX_JOINT_NUM];
} u_matrix_palettes;
#endif

layout(binding = 25) uniform VelocityBufferObject {
    mat4 world_view_projection_mat;
    mat4 pre_world_view_projection_mat;
} velocity_ubo_arr[MAX_UNIFORM_BUFFER_OBJECT_COUNT];

struct MaterialVertex {
    vec3 position;
    vec3 normal;
    vec2 uv;
    vec2 uv1;
    vec4 color;
};

struct MaterialVarying {
    vec3 world_position;
    vec3 normal;
    vec2 uv;
    vec2 uv1;
    vec4 color;
};

layout(location = 0) out vec3 v_world_position;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec2 v_uv;
layout(location = 3) out vec4 v_color;
#ifdef MATERIAL_UV1
layout(location = 4) out vec2 v_uv1;
#endif
layout(location = 6) out float visibility;
layout(location = 7) out vec3 current_pdc_pos;
layout(location = 8) out vec3 pre_pdc_pos;

#ifndef SKINNING
#include "skinning_none.vert"
#else
#include "skinning.vert"
#endif

void compute_velocity(vec4 pos, vec4 pre_pos) {
    mat4 pre_mat = velocity_ubo_arr[gl_InstanceIndex].pre_world_view_projection_mat;
    mat4 cur_mat = velocity_ubo_arr[gl_InstanceIndex].world_view_projection_mat;
    vec4 current_proj_pos = cur_mat * pos;
    vec4 pre_proj_pos = pre_mat * pre_pos;
    pre_pdc_pos = pre_proj_pos.xyz * (1.0 / pre_proj_pos.w);
    current_pdc_pos = current_proj_pos.xyz * (1.0 / current_proj_pos.w);
}

//__MATERIAL_USER_SOURCE__

void main() {
    vec4 pos = get_pos();
    vec4 pre_pos = get_pre_pos();
    compute_velocity(pos, pre_pos);
    gl_Position = ubo_arr[gl_InstanceIndex].world_view_projection_mat * pos;

    MaterialVertex v;
    v.position = pos.xyz;
#ifdef LIGHTING
    v.normal = get_normal();
#else
    v.normal = a_normal;
#endif
    v.uv = a_tex_coord;
#ifdef MATERIAL_UV1
    v.uv1 = a_tex_coord_1;
#else
    v.uv1 = vec2(0.0);
#endif
#ifdef VERTEX_COLOR
    v.color = a_color;
#else
    v.color = vec4(1.0);
#endif

    material_vertex(v);

    v_world_position =
        (ubo_arr[gl_InstanceIndex].world_mat * vec4(v.position, 1.0)).xyz;
    v_normal = normalize(
        mat3(ubo_arr[gl_InstanceIndex].inverse_transpose_world_mat) * v.normal);
    v_uv = v.uv;
#ifdef MATERIAL_UV1
    v_uv1 = v.uv1;
#endif
    v_color = v.color;
    visibility = ubo_arr[gl_InstanceIndex].params.x;
}
