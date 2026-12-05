layout(binding = 20, std140) uniform MaterialParams {
    vec3 tint;
    float metallic_scale;
    float roughness_scale;
} material_params;

void material_surface(in MaterialVarying v, inout MaterialSurface s) {
    s.base_color.rgb *= material_params.tint;
    s.metallic = clamp(s.metallic * material_params.metallic_scale, 0.0, 1.0);
    s.roughness = clamp(s.roughness * material_params.roughness_scale, 0.04, 1.0);
}
