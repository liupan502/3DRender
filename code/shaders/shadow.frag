#version 450
layout(binding = 0) uniform ShadowUBO {
    mat4 light_view_proj;
    vec4 params;
} shadow_ubo;
layout(binding = 1) uniform sampler2D tex_sampler;

layout(location = 0) in vec2 v_uv;
layout(location = 1) in float v_color_alpha;

void main() {
    if (shadow_ubo.params.w > 0.5) {
        float alpha = shadow_ubo.params.y;
        if (shadow_ubo.params.z > 0.5) {
            alpha *= texture(tex_sampler, v_uv).a;
        }
        alpha *= v_color_alpha;
        if (alpha < shadow_ubo.params.x) {
            discard;
        }
    }
}
