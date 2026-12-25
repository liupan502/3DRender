//
// Created by zhida.ji1 on 2022/8/8.
//
#include <string.h>
#include <scenegraph/components/mesh.h>
#include <core/core.h>
#include <utils/log.h>

#include <rhi/rhi.h>
#include <rhi/rhi_resource.h>
using namespace zr::sg;

std::type_index Mesh::get_type() const {
    return std::type_index(typeid(Mesh));
}

rhi::RenderPrimitive Mesh::render_primitive() const {
    rhi::RenderPrimitive primitive;
    if (_vtx_buffers.empty() || !_index_buffer) {
        return primitive;
    }

    for (uint32_t i = 0; i < _vtx_buffers.size(); i++) {
        if (!_vtx_buffers[i]) {
            continue;
        }

        if (i < _vtx_attrs.size() && !_vtx_attrs[i].empty()) {
            for (const auto& attr : _vtx_attrs[i]) {
                rhi::VertexBuffer vtx_buf;
                vtx_buf.buffer = _vtx_buffers[i];
                vtx_buf.attribute = attr.type;
                vtx_buf.binding = i;
                vtx_buf.location = attr.location;
                vtx_buf.offset = attr.offset;
                vtx_buf.stride = attr.stride;
                vtx_buf.format = rhi::get_vertex_attribute_format(attr.type);
                primitive.vtx_bufs.emplace_back(vtx_buf);
            }
        }
        else {
            rhi::VertexBuffer vtx_buf;
            vtx_buf.buffer = _vtx_buffers[i];
            vtx_buf.binding = i;
            primitive.vtx_bufs.emplace_back(vtx_buf);
        }
    }

    primitive.idx_buf = _index_buffer;
    primitive.index_format = _index_format;
    return primitive;
}

DynamicMesh::~DynamicMesh() {
    if (_buf) {
        delete [] _buf;
        _buf = nullptr;
    }
}

void DynamicMesh::set_tri_size(uint16_t tri_size) {
    if (_has_uploaded) {
        return;
    }
    _tri_size = tri_size;
}

void DynamicMesh::reset() {
    _vertices.clear();
    _triangles.clear();
    _is_dirty = true;
}

bool DynamicMesh::need_upload() {
    if (_triangles.size() == 0) {
        return false;
    }

    if (_triangles.size() >= _tri_size) {
        _tri_size = _triangles.size() * 2;
        _has_uploaded = false;
        return true;
    }

    if (!_has_uploaded) {
        return true;
    }

    return false;
}

void DynamicMesh::recreate_bufs() {
    {
        rhi::BufferCreateInfo ci;
        ci.size = sizeof(Triangle) * _tri_size;
        ci.stride = 0;
        ci.usage = static_cast<uint32_t>(rhi::BufferUsageFlagBit::IndexBuffer);
        _index_buffer = rhi::rhi_instance->create_buffer(ci);
    }

    {
        rhi::BufferCreateInfo ci;
        ci.size = _vertices[0].get_size() * _tri_size * 3;
        ci.stride = 0;
        ci.usage = static_cast<uint32_t>(rhi::BufferUsageFlagBit::VertexBuffer);
        auto vtx_buf = rhi::rhi_instance->create_buffer(ci);
        _vtx_buffers.clear();
        _vtx_buffers.emplace_back(vtx_buf);
    }
    
    if (_buf) {
        delete [] _buf;
    }
    _buf = new uint8_t [_vertices[0].get_size() * _tri_size * 3];
}

void DynamicMesh::update_data() {

    {
        if(!_index_buffer) {
        LOGD("_index_buffer NULL");
        }
        uint32_t idx_device_size = sizeof(Triangle) * _triangles.size();
        rhi::rhi_instance->update_buffer(_index_buffer, 
            (uint8_t*)(_triangles.data()), idx_device_size, 0);
    }

    {
        uint32_t vertex_size = _vertices[0].get_size();
        uint32_t vtx_device_size = vertex_size * _vertices.size();
        for (int i = 0; i < _vertices.size(); i++) {
            memcpy(_buf + i * vertex_size, _vertices[i].get_data(), vertex_size);
        }
        rhi::rhi_instance->update_buffer(_vtx_buffers[0], 
            (uint8_t*)(_buf), vtx_device_size, 0);    
    }
    
}

void DynamicMesh::upload_data() {
    if (!_is_dirty) {
        return;
    }

    if (need_upload()) {
        recreate_bufs();
    }
    
    update_data();
    _indice_count = _triangles.size() * 3;
    _is_dirty = false;
    _has_uploaded = true;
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

void StaticMesh::upload_data() {
    if (_has_uploaded) {
        return;
    }
    _vtx_buffers.clear();


    uint16_t * idx_ptr = (uint16_t*) (_indice_mesh_buffer.ptr);

    // upload indices data
    {
        rhi::BufferCreateInfo ci;
        ci.size = _indice_mesh_buffer.len;
        ci.stride = 0;
        ci.usage = static_cast<uint32_t>(rhi::BufferUsageFlagBit::IndexBuffer);

        _index_buffer = rhi::rhi_instance->create_buffer(ci);
        rhi::rhi_instance->update_buffer(_index_buffer, 
            (uint8_t *) (_indice_mesh_buffer.ptr), _indice_mesh_buffer.len, 0);
    }

    for (uint32_t i = 0; i < _vtx_mesh_buffers.size(); i++) {

        rhi::BufferCreateInfo ci;
        ci.size = _vtx_mesh_buffers[i].len;
        ci.stride = 0;
        ci.usage = static_cast<uint32_t>(rhi::BufferUsageFlagBit::VertexBuffer);

        auto vtx_buf = rhi::rhi_instance->create_buffer(ci);
        rhi::rhi_instance->update_buffer(vtx_buf, (uint8_t *) (_vtx_mesh_buffers[i].ptr), 
            _vtx_mesh_buffers[i].len, 0);

        _vtx_buffers.emplace_back(vtx_buf);
    }
    _has_uploaded = true;
}
