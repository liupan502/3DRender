void material_surface(in MaterialVarying v, inout MaterialSurface s) {
    s.base_color.rgb *= vec3(1.0, 0.8, 0.2);
    s.emissive = s.base_color.rgb * 0.15;
}
