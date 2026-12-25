//
// Created by zhida.ji1 on 2022/8/8.
//
#include <string.h>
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
        default:
            this->location = 0;
    }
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
