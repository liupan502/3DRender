//
// Created by zhida.ji1 on 2022/9/2.
//
#include <scenegraph/geometry/rect_node.h>
#include <scenegraph/components/mesh.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/texture.h>
#include <memory>
#include <string.h>

using namespace zr::sg;

RectNode::RectNode(const std::string& name, float width, float height, std::shared_ptr<Texture> tex) :
    Node(name){
    std::shared_ptr<DynamicMesh> mesh = this->add_component<DynamicMesh>();

    constexpr uint32_t vertex_stride = 8 * sizeof(float);
    std::vector<std::vector<VertexAttribute>> vtx_attrs(1, std::vector<VertexAttribute>());
    vtx_attrs[0].emplace_back(VertexAttribute(vertex_stride, 0, rhi::VertexAttribute::Position));
    vtx_attrs[0].emplace_back(VertexAttribute{vertex_stride, sizeof(float) * 3, rhi::VertexAttribute::UV});
    vtx_attrs[0].emplace_back(VertexAttribute{vertex_stride, sizeof(float) * 5, rhi::VertexAttribute::Normal});
    mesh->set_vtx_attrs(vtx_attrs);

    float uv_margin = 0.0f;

    std::vector<DynamicMesh::Vertex>& vertices = mesh->get_vertices();
    float half_width = width * 0.5f;
    float half_height = height * 0.5f;
    float data_buf[8] = {0.0f};
    auto push_vertex = [&](float x, float y, float u, float v) {
        memset(data_buf, 0, sizeof(data_buf));
        data_buf[0] = x;
        data_buf[1] = y;
        data_buf[3] = u;
        data_buf[4] = v;
        data_buf[7] = 1.0f;
        vertices.emplace_back(DynamicMesh::Vertex(data_buf, vertex_stride));
    };
    push_vertex(-half_width, -half_height, uv_margin, uv_margin);
    push_vertex(half_width, -half_height, 1.0f - uv_margin, uv_margin);
    push_vertex(half_width, half_height, 1.0f - uv_margin, 1.0f - uv_margin);
    push_vertex(-half_width, half_height, uv_margin, 1.0f - uv_margin);

    std::vector<DynamicMesh::Triangle>& triangles = mesh->get_triangles();
    triangles.emplace_back(DynamicMesh::Triangle{0, 1, 2});
    triangles.emplace_back(DynamicMesh::Triangle{0, 2, 3});
    // triangles.emplace_back(DynamicMesh::Triangle{0, 3, 2});
    mesh->compute_local_bounds();

    std::shared_ptr<Material> mat = this->add_component<Material>();
    mat->set_light_enabled(false);
    mat->update_texture(TEXTURE_TYPE_DIFFUSE, tex);
}
