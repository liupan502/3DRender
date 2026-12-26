//
// Created by zhida.ji1 on 2022/8/8.
//

#pragma once
#include <memory>
#include <unordered_map>
#include <scenegraph/node.h>
#include <scenegraph/component.h>

#include <rhi/rhi_resource.h>
#include <scenegraph/bounding_box.h>
#include <glm/glm.hpp>
#include <cstring>

namespace zr {

    namespace sg {

        class VertexAttribute {
        public:
            VertexAttribute(uint32_t stride = 0, uint32_t offset = 0,
                            rhi::VertexAttribute type = rhi::VertexAttribute::Position,
                            uint32_t buf_idx = 0);
            uint32_t stride = 0;
            uint32_t offset = 0;
            uint32_t location = 0;
            uint32_t buf_idx = 0;
            rhi::VertexAttribute type;

            bool operator < (const VertexAttribute& other) const;
        };

        class Mesh : public Component{
        public:
            virtual std::type_index get_type() const override;
            virtual ~Mesh() = default;

            inline uint32_t get_indice_count() const { return _indice_count; }
            inline void set_indice_count(uint32_t indice_count) { _indice_count = indice_count; bump_version(); }
            inline rhi::IndexFormat get_index_format() const { return _index_format; }
            inline void set_index_format(rhi::IndexFormat format) { _index_format = format; bump_version(); }

            Mesh(Node* node) : Component(node) {}
            inline void set_vtx_attrs(const std::vector<std::vector<VertexAttribute>>& vtx_attrs) { _vtx_attrs = vtx_attrs; bump_version(); }
            inline const std::vector<std::vector<VertexAttribute>>& get_vtx_attrs() const { return _vtx_attrs; }

            virtual bool compute_local_bounds() { return false; }
            inline bool has_local_bounds() const { return _local_bounds.valid; }
            inline const BoundingBox& get_local_bounds() const { return _local_bounds; }
            inline void set_local_bounds(const BoundingBox& bounds) {
                _local_bounds = bounds;
                bump_version();
            }

        protected:
            uint32_t _indice_count{0};
            rhi::IndexFormat _index_format{rhi::IndexFormat::UINT16};
            std::vector<std::vector<VertexAttribute>> _vtx_attrs;
            BoundingBox _local_bounds;
        };

        class StaticMesh : public Mesh {
        public:
            struct MeshBuffer{
                const char* ptr{nullptr};
                uint32_t len{0};
            };

        public:
            StaticMesh(Node* node) : Mesh(node) {}
            inline void add_vtx_mesh_buffer(MeshBuffer vtx_mesh_buffer) { _vtx_mesh_buffers.emplace_back(vtx_mesh_buffer); bump_version(); }
            inline void set_indice_mesh_buffer(MeshBuffer indice_mesh_buffer) { _indice_mesh_buffer = indice_mesh_buffer; bump_version(); }
            inline const std::vector<MeshBuffer>& get_vtx_mesh_buffers() const { return _vtx_mesh_buffers; }
            inline const MeshBuffer& get_indice_mesh_buffer() const { return _indice_mesh_buffer; }
            bool compute_local_bounds() override;

        private:
            std::vector<MeshBuffer> _vtx_mesh_buffers;
            MeshBuffer _indice_mesh_buffer;
        };

        class DynamicMesh : public Mesh{
        public:
            class Vertex{
            public:
                Vertex() = default;
                Vertex(const float* data, uint32_t data_len);
                Vertex(Vertex&& vtx);
                void set_data(const float* data, uint32_t vertex_attrs);
                int get_size() const { return _size; }
                const char* get_data() const { return reinterpret_cast<const char*>(buf); }
                ~Vertex() {
                    if (buf) {
                        delete [] buf;
                        buf = nullptr;
                    }
                }
            private:
                float* buf{nullptr};
                uint32_t _size{0};
            };
            struct Triangle{
                uint16_t indices[3];
            };

        public:
            DynamicMesh(Node* node) : Mesh(node), _tri_size(2),
                    _is_dirty(true) {}
            inline const std::vector<Vertex>& get_vertices() const { return _vertices; }
            inline const std::vector<Triangle>& get_triangles() const { return _triangles; }
            inline std::vector<Vertex>& get_vertices() { bump_version(); return _vertices; }
            inline std::vector<Triangle>& get_triangles() { bump_version(); return _triangles; }
            void reset();
            void set_tri_size(uint16_t tri_size);
            inline uint32_t get_tri_size() const { return _tri_size; }
            inline bool is_dirty() const { return _is_dirty; }
            inline void mark_uploaded() { _is_dirty = false; _has_uploaded = true; bump_version(); }
            bool compute_local_bounds() override;

        protected:
            uint16_t _tri_size;
            bool _is_dirty;
        private:
            std::vector<Vertex> _vertices;
            std::vector<Triangle> _triangles;
        };
    }
}
