#include <rhi/rhi_resource.h>

#include <algorithm>

namespace rhi {

TextureResolution resolve_texture_resolution(const TextureCreateInfo& info) {
    TextureResolution resolved;
    resolved.width = std::max<uint32_t>(1, info.width);
    resolved.height = std::max<uint32_t>(1, info.height);
    resolved.depth = std::max<uint32_t>(1, info.depth);
    resolved.mip_levels = std::max<uint32_t>(1, info.mip_num);
    resolved.array_layers = std::max<uint32_t>(1, info.layer_num);
    resolved.cube = info.type == TextureType::TextureCube ||
                    info.type == TextureType::TextureCubeArray;
    resolved.face_dimensions =
        (info.flags & static_cast<TextureCreateFlags>(
             TextureCreateFlagBit::CubeFaceDimensions)) != 0;

    if (resolved.cube) {
        if (!resolved.face_dimensions) {
            // Legacy cross-image layout: width/height describe the 4x3
            // cross, so the actual face extents are one quarter/third.
            resolved.width = std::max<uint32_t>(1, info.width / 4);
            resolved.height = std::max<uint32_t>(1, info.height / 3);
        }
        if (info.type == TextureType::TextureCube) {
            resolved.array_layers = 6;
        } else {
            // CubeArray layer counts must be a multiple of 6. Callers that
            // pass a small value (1..5) are treated as a cube count; larger
            // values are treated as a total layer count rounded up.
            uint32_t requested = std::max<uint32_t>(1, info.layer_num);
            if (requested < 6) {
                requested *= 6;
            }
            resolved.array_layers = ((requested + 5) / 6) * 6;
        }
    }
    return resolved;
}

ColorFormat get_vertex_attribute_format(VertexAttribute attribute) {
    switch (attribute) {
        case VertexAttribute::Position: return ColorFormat::R32G32B32_SFLOAT;
        case VertexAttribute::UV:       return ColorFormat::R32G32_SFLOAT;
        case VertexAttribute::Normal:   return ColorFormat::R32G32B32_SFLOAT;
        case VertexAttribute::Tangent:  return ColorFormat::R32G32B32_SFLOAT;
        case VertexAttribute::Bitangent:return ColorFormat::R32G32B32_SFLOAT;
        case VertexAttribute::Color:    return ColorFormat::R32G32B32A32_SFLOAT;
        case VertexAttribute::Joint8:   return ColorFormat::R8G8B8A8_UINT;
        case VertexAttribute::Joint16:  return ColorFormat::R16G16B16A16_UINT;
        case VertexAttribute::Weight:   return ColorFormat::R32G32B32A32_SFLOAT;
        case VertexAttribute::UV2:      return ColorFormat::R32G32_SFLOAT;
        case VertexAttribute::None:
        default:                        return ColorFormat::R32G32B32_SFLOAT;
    }
}

}
