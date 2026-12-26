#version 450

layout(binding = 0) uniform sampler2DArray shadow_atlas;

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 out_color;

void main() {
    // 2x2 grid of cascade layers (layer = column + row * 2).
    int column = uv.x < 0.5 ? 0 : 1;
    int row = uv.y < 0.5 ? 0 : 1;
    int layer = clamp(column + row * 2, 0, 3);
    vec2 cell_uv = fract(uv * 2.0);

    float depth = texture(shadow_atlas, vec3(cell_uv, float(layer))).r;
    // Clear depth is 1.0 (black); occluders appear brighter.
    float value = clamp(1.0 - depth, 0.0, 1.0);
    out_color = vec4(vec3(value), 1.0);
}
