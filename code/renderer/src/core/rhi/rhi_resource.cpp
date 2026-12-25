#include <rhi/rhi_resource.h>

namespace rhi {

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
        case VertexAttribute::None:
        default:                        return ColorFormat::R32G32B32_SFLOAT;
    }
}

}
