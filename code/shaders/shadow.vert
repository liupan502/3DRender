#version 450
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec2 a_tex_coord;
#ifdef SKINNING
layout(location = 3) in vec4 a_blend_weight;
layout(location = 4) in uvec4 a_blend_indices;
#endif
#ifdef VERTEX_COLOR
layout(location = 5) in vec4 a_color;
#endif

layout(binding = 0) uniform ShadowUBO {
    mat4 light_view_proj;
    vec4 params;
} shadow_ubo;

#ifdef SKINNING
// Must match material.vert / skinning.vert so the joint palette buffer layout
// is identical between the main pass and the shadow pass.
#define MAX_JOINT_NUM 100
layout(binding = 2) uniform UniformMatrixPalettes {
    mat4 joint_matrices[MAX_JOINT_NUM];
    mat4 pre_joint_matrices[MAX_JOINT_NUM];
} u_matrix_palettes;
#endif

layout(location = 0) out vec2 v_uv;
layout(location = 1) out float v_color_alpha;

vec4 shadow_local_position() {
#ifdef SKINNING
    vec4 skinned = vec4(0.0, 0.0, 0.0, 1.0);
    vec4 local_position = vec4(a_position, 1.0);
    skinned.xyz += (a_blend_weight.x *
        u_matrix_palettes.joint_matrices[a_blend_indices.x] *
        local_position).xyz;
    skinned.xyz += (a_blend_weight.y *
        u_matrix_palettes.joint_matrices[a_blend_indices.y] *
        local_position).xyz;
    skinned.xyz += (a_blend_weight.z *
        u_matrix_palettes.joint_matrices[a_blend_indices.z] *
        local_position).xyz;
    skinned.xyz += (a_blend_weight.w *
        u_matrix_palettes.joint_matrices[a_blend_indices.w] *
        local_position).xyz;
    return skinned;
#else
    return vec4(a_position, 1.0);
#endif
}

void main() {
    gl_Position = shadow_ubo.light_view_proj * shadow_local_position();
    v_uv = a_tex_coord;
#ifdef VERTEX_COLOR
    v_color_alpha = a_color.a;
#else
    v_color_alpha = 1.0;
#endif
}