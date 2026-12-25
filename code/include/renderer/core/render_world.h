#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#define GLM_FORCE_RADIANS
#include <glm/glm.hpp>

#include <rhi/rhi.h>
#include <core/pipeline.h>
#include <scenegraph/components/light.h>
#include <scenegraph/components/skin.h>
#include <scenegraph/components/camera.h>

namespace zr {
    namespace sg {
        class Scene;
        class Node;
        class Texture;
    }

    namespace core {

        /// Snapshot of the selected camera for a view.
        struct CameraSnapshot {
            uint64_t camera_id{0};
            glm::mat4 view_mat{1.0f};
            glm::mat4 proj_mat{1.0f};
            glm::vec3 position{0.0f};
            bool valid{false};
        };

        struct TextureSnapshot {
            uint64_t id{0};
            uint64_t asset_id{0};
            uint32_t content_version{0};
            uint32_t active_idx{0};
            std::shared_ptr<sg::Texture> texture;
        };

        struct MaterialTextureSnapshot {
            uint32_t binding{0};
            TextureSnapshot texture;
        };

        struct MaterialSnapshot {
            uint64_t id{0};
            uint32_t version{0};
            std::shared_ptr<sg::Material> material;
            sg::Material::MaterialAbility ability{};
            sg::MaterialShaderDesc shader_desc{};
            sg::Material::PbrParams pbr_params{};
            sg::Material::FragmentUniformBufferObject fragment_data{};
            std::vector<uint8_t> custom_param_data;
            bool has_custom_buffer{false};
            TextureSnapshot diffuse_texture;
            std::vector<MaterialTextureSnapshot> custom_textures;
        };

        struct MeshSnapshot {
            uint64_t id{0};
            uint32_t version{0};
            std::shared_ptr<sg::Mesh> mesh;
            bool is_dynamic{false};
        };

        struct SkinSnapshot {
            uint64_t id{0};
            uint32_t version{0};
            std::shared_ptr<sg::Skin> skin;
            std::vector<glm::mat4> palette;
            uint32_t joint_count{0};
        };

        struct DirectionalLightSnapshot {
            sg::DirectionalLight::DirectionalLightInfo info{};
        };

        struct PointLightSnapshot {
            sg::PointLight::PointLightInfo info{};
            glm::vec4 world_position{0.0f, 0.0f, 0.0f, 1.0f};
        };

        struct SpotLightSnapshot {
            sg::SpotLight::SpotLightInfo info{};
            glm::vec4 world_position{0.0f, 0.0f, 0.0f, 1.0f};
        };

        struct EnvironmentLightSnapshot {
            std::shared_ptr<sg::Texture> dfg_texture;
            std::shared_ptr<sg::Texture> prefiltered_texture;
            std::vector<glm::vec4> sh_params;
            uint64_t dfg_texture_id{0};
            uint64_t prefiltered_texture_id{0};
            bool valid{false};
        };

        struct LightSnapshot {
            LightInfo info{};
            std::vector<DirectionalLightSnapshot> directional;
            std::vector<PointLightSnapshot> point;
            std::vector<SpotLightSnapshot> spot;
            EnvironmentLightSnapshot environment;
        };

        /// Read-only per-view draw item. Resources are referenced by stable ids
        /// instead of raw scene pointers.
        struct DrawItem {
            uint64_t node_id{0};
            uint64_t mesh_id{0};
            uint64_t material_id{0};
            uint64_t skin_id{0};
            uint64_t diffuse_texture_id{0};

            uint32_t node_version{0};
            uint32_t mesh_version{0};
            uint32_t material_version{0};
            uint32_t skin_version{0};
            uint32_t diffuse_texture_version{0};
            uint32_t transform_version{0};
            uint64_t version{0};

            glm::mat4 world_mat{1.0f};
            glm::mat4 pre_world_mat{1.0f};
            float visibility{1.0f};
            sg::RenderingSide rendering_side{sg::RENDERING_FRONT_SIDE};

            bool visible{true};
            bool transparent{false};
            bool jitter{false};
        };

        /// Per-frame/per-view scene snapshot consumed by render passes.
        class RenderWorld {
        public:
            uint64_t serial{0};
            uint32_t frame_id{0};
            rhi::Viewport viewport{};

            CameraSnapshot camera;
            LightSnapshot lights;

            std::vector<DrawItem> draw_items;
            std::vector<DrawItem> opaque_items;
            std::vector<DrawItem> transparent_items;
            std::vector<DrawItem> double_sided_transparent_items;

            std::vector<MeshSnapshot> meshes;
            std::vector<MaterialSnapshot> materials;
            std::vector<SkinSnapshot> skins;
            std::vector<TextureSnapshot> textures;

            std::unordered_set<uint64_t> active_node_ids;
            std::unordered_set<uint64_t> active_mesh_ids;
            std::unordered_set<uint64_t> active_material_ids;
            std::unordered_set<uint64_t> active_skin_ids;
            std::unordered_set<uint64_t> active_texture_ids;

            const MeshSnapshot* find_mesh(uint64_t id) const;
            const MaterialSnapshot* find_material(uint64_t id) const;
            const SkinSnapshot* find_skin(uint64_t id) const;
            const TextureSnapshot* find_texture(uint64_t id) const;

        private:
            friend class RenderWorldExtractor;
            void rebuild_lookup();

            std::unordered_map<uint64_t, size_t> _mesh_lookup;
            std::unordered_map<uint64_t, size_t> _material_lookup;
            std::unordered_map<uint64_t, size_t> _skin_lookup;
            std::unordered_map<uint64_t, size_t> _texture_lookup;
        };

        class RenderWorldExtractor {
        public:
            void extract(sg::Scene& scene,
                         sg::Camera* camera_override,
                         const rhi::Viewport& viewport,
                         uint32_t frame_id,
                         RenderWorld& out);

            void extract(sg::Scene& scene,
                         const rhi::Viewport& viewport,
                         uint32_t frame_id,
                         RenderWorld& out);
        };

    }
}
