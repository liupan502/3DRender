//
// Created by zhida.ji1 on 2022/10/9.
//

#pragma once
#include "scenegraph/node.h"
#include "scenegraph/components/mesh.h"
#include <string>
#include <map>
#include <memory>
#include <json/json.h>
#include "cgltf/cgltf.h"

namespace zr {
    namespace core {
        class MaterialPackage;
    }
}

namespace zr{
    namespace sg{

        class AnimationChannel;
        class Skin;
        class Texture;

        class GltfNode : public Node{
        public:
            GltfNode(const std::string& path, const std::string& material_file_path = "",const std::string& name = "");
            virtual ~GltfNode();
            inline bool is_valid() const { return _is_valid; };
            inline const std::string& get_error() const { return _error; };
            // virtual
            bool save_external_material();

            inline std::string get_gltf_path() const { return _gltf_path; };

            inline std::string get_material_path() const { return _material_path; };
        protected:
            bool parse_gltf(const std::string& path);
        private:
            bool parse_scene(const cgltf_scene* scene);
            bool parse_node(const cgltf_node* gltf_node, std::shared_ptr<Node> sg_node);
            bool try_parse_mesh(const cgltf_node *gltf_node, std::shared_ptr<Node> sg_node);

            bool try_parse_transform(const cgltf_node* gltf_node, std::shared_ptr<Node> sg_node);
            bool try_parse_weight(const cgltf_node* gltf_node, std::shared_ptr<Node> sg_node);
            bool try_parse_skins();
            void parse_skin(const cgltf_skin& skin, std::shared_ptr<sg::Skin> sg_skin);
            bool try_parse_material(const cgltf_material *gltf_material, std::shared_ptr<Node> sg_node);
            bool parse_attribute(const cgltf_attribute& attribute, std::shared_ptr<Mesh> sg_mesh);
            StaticMesh::MeshBuffer get_mesh_buffer(const cgltf_buffer_view* buf_view);
            void add_vtx_bufs(std::shared_ptr<StaticMesh> sg_mesh);


            void try_parse_animations(const cgltf_node* node, std::shared_ptr<sg::Node> sg_node);
            void parse_animation_channel(const cgltf_animation_channel& channel,
                                         std::shared_ptr<AnimationChannel> sg_channel);
            const uint8_t* buffer_data(const cgltf_buffer* buffer) const;
            std::string create_sub_node_name(uint32_t idx);
            uint32_t get_node_idx(const cgltf_node* node);
            std::shared_ptr<Texture> get_texture(cgltf_texture* gltf_tex);
            std::shared_ptr<Texture> get_fallback_texture();
            void register_skin_node(const cgltf_node* gltf_node,
                                    const std::shared_ptr<sg::Node>& renderable_node);
            bool append_synthetic_attribute(std::shared_ptr<StaticMesh> sg_mesh,
                                            VertexAttribute attribute,
                                            uint32_t vertex_count,
                                            const float* values,
                                            uint32_t value_count);

            bool apply_material_package(const std::string& package_path);
            bool apply_material_entry(
                Json::Value& json_mat,
                const std::string& source,
                const std::shared_ptr<const zr::core::MaterialPackage>& package);




        private:
            bool _is_valid{false};
            cgltf_data* _gltf_data{nullptr};
            std::map<cgltf_buffer_view*, uint32_t> _buf_view_idx_map;
            std::vector<std::vector<VertexAttribute>> _vertex_attrs;
            std::vector<cgltf_accessor*> _cgltf_indice;
            std::string _base_dir;
            std::string _material_path;
            std::string _gltf_path;
            std::string _gltf_file_data;
            std::string _error;
            std::vector<std::shared_ptr<std::vector<uint8_t>>> _owned_buffers;
            std::shared_ptr<sg::Texture> _fallback_texture;
            std::vector<std::vector<std::shared_ptr<sg::Node>>> _skin_nodes_arr;
            std::map<std::string, std::shared_ptr<sg::Texture>> _tex_map;
        };
    }
}

