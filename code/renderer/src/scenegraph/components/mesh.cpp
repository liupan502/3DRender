//
// Created by zhida.ji1 on 2022/8/8.
//
#include <string.h>
#include <cstring>
#include <scenegraph/components/mesh.h>

using namespace zr::sg;

std::type_index Mesh::get_type() const {
    return std::type_index(typeid(Mesh));
}

void DynamicMesh::set_tri_size(uint16_t tri_size) {
    _tri_size = tri_size;
    bump_version();
}

void DynamicMesh::reset() {
    _vertices.clear();
    _triangles.clear();
    _indice_count = 0;
    _is_dirty = true;
    bump_version();
}

void DynamicMesh::Vertex::set_data(const float *data, uint32_t data_len) {
    if (buf) {
        delete [] buf;
    }

    _size = data_len;
    buf = new float[data_len];
    memcpy(buf, data, _size);
}

DynamicMesh::Vertex::Vertex(const float *data, uint32_t data_len) {
    set_data(data, data_len);
}

DynamicMesh::Vertex::Vertex(Vertex &&vtx) {
    buf = vtx.buf;
    vtx.buf = nullptr;
    _size = vtx.get_size();
    vtx._size = 0;
}

VertexAttribute::VertexAttribute(uint32_t stride, uint32_t offset, rhi::VertexAttribute type, uint32_t buf_idx) {
    this->stride = stride;
    this->offset = offset;
    this->type = type;
    this->buf_idx = buf_idx;
    switch(type) {
        case rhi::VertexAttribute::Position:
            this->location = 0;
            break;
        case rhi::VertexAttribute::UV:
            this->location = 1;
            break;
        case rhi::VertexAttribute::Normal:
            this->location = 2;
            break;
        case rhi::VertexAttribute::Weight:
            this->location = 3;
            break;
        case rhi::VertexAttribute::Joint8:
        case rhi::VertexAttribute::Joint16:
            this->location = 4;
            break;
        case rhi::VertexAttribute::Color:
            this->location = 5;
            break;
        case rhi::VertexAttribute::UV2:
            this->location = 6;
            break;
        default:
            this->location = 0;
    }
}

namespace {

const VertexAttribute* find_position_attribute(
        const std::vector<std::vector<VertexAttribute>>& attrs,
        size_t buffer_index) {
    if (buffer_index >= attrs.size()) {
        return nullptr;
    }
    for (const auto& attr : attrs[buffer_index]) {
        if (attr.type == rhi::VertexAttribute::Position) {
            return &attr;
        }
    }
    return nullptr;
}

bool compute_static_mesh_bounds(const StaticMesh& mesh, BoundingBox& out) {
    out = BoundingBox{};
    const auto attrs = mesh.get_vtx_attrs();
    const auto& buffers = mesh.get_vtx_mesh_buffers();
    for (size_t i = 0; i < buffers.size() && i < attrs.size(); ++i) {
        const auto& buffer = buffers[i];
        if (!buffer.ptr || buffer.len == 0) {
            continue;
        }
        const VertexAttribute* position = find_position_attribute(attrs, i);
        if (!position || position->stride == 0 ||
            position->offset + sizeof(float) * 3 > buffer.len) {
            continue;
        }
        const uint32_t stride = position->stride;
        for (uint32_t offset = position->offset;
             offset + static_cast<uint32_t>(sizeof(float) * 3) <= buffer.len;
             offset += stride) {
            float values[3] = {0.0f, 0.0f, 0.0f};
            std::memcpy(values, buffer.ptr + offset, sizeof(values));
            out.include(glm::vec3(values[0], values[1], values[2]));
        }
    }
    return out.valid;
}

}  // namespace

bool StaticMesh::compute_local_bounds() {
    BoundingBox bounds;
    const bool valid = compute_static_mesh_bounds(*this, bounds);
    set_local_bounds(bounds);
    return valid;
}

bool DynamicMesh::compute_local_bounds() {
    BoundingBox bounds;
    const auto attrs = get_vtx_attrs();
    const VertexAttribute* position = find_position_attribute(attrs, 0);
    if (position && !_vertices.empty()) {
        for (const auto& vertex : _vertices) {
            if (vertex.get_size() <
                position->offset + static_cast<uint32_t>(sizeof(float) * 3)) {
                continue;
            }
            float values[3] = {0.0f, 0.0f, 0.0f};
            std::memcpy(values, vertex.get_data() + position->offset, sizeof(values));
            bounds.include(glm::vec3(values[0], values[1], values[2]));
        }
    }
    set_local_bounds(bounds);
    return bounds.valid;
}

bool VertexAttribute::operator<(const VertexAttribute &other) const {
    if (this->location < other.location) {
        return true;
    }
    else if (this->location > other.location) {
        return false;
    }

    if (this->type < other.type) {
        return true;
    }
    else if (this->type > other.type) {
        return false;
    }

    if (this->offset < other.offset) {
        return true;
    }
    else if (this->offset > other.offset) {
        return false;
    }

    if (this->stride < other.stride) {
        return true;
    }
    else if (this->stride > other.stride) {
        return false;
    }

    return false;
}
