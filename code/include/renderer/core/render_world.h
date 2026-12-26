#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#define GLM_FORCE_RADIANS
#include <glm/glm.hpp>

#include <rhi/rhi.h>
#include <core/pipeline.h>
#include <core/shadow_data.h>
#include <scenegraph/bounding_box.h>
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
            float near_plane{0.1f};
            float far_plane{100.0f};
            bool perspective{false};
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
            bool cast_shadow{true};
            bool receive_shadow{true};
            bool alpha_mask{false};
            float alpha_cutoff{0.5f};
            TextureSnapshot diffuse_texture;
            TextureSnapshot emissive_texture;
            TextureSnapshot occlusion_texture;
            std::vector<MaterialTextureSnapshot> custom_textures;
        };

        struct MeshSnapshot {
            uint64_t id{0};
            uint32_t version{0};
            std::shared_ptr<sg::Mesh> mesh;
            bool is_dynamic{false};
            sg::BoundingBox local_bounds;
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
            sg::ShadowSettings shadow;
            bool cast_shadow{false};
        };

        /// Snapshot of the active directional shadow map. Cascade-aware so the
        /// shadow pass and material sampling can consume one layer per cascade
        /// and future light types (G3) can extend it without changing pass
        /// contracts.
        struct DirectionalShadowSnapshot {
            bool enabled{false};
            uint32_t light_index{UINT32_MAX};
            uint32_t caster_count{0};
            uint32_t cascade_count{1};
            uint32_t max_cascades{kMaxShadowCascades};
            uint32_t map_size{2048};
            /// Cascade 0 light matrix (kept for single-cascade compatibility).
            glm::mat4 light_view_proj{1.0f};
            std::array<glm::mat4, kMaxShadowCascades> cascade_light_view_proj{};
            /// View-space far depth of each cascade.
            std::array<float, kMaxShadowCascades> split_depths{};
            std::array<float, kMaxShadowCascades> cascade_texel_size{};
            glm::mat4 camera_view{1.0f};
            glm::vec3 light_direction{0.0f, 1.0f, 0.0f};
            float depth_bias{0.0015f};
            float normal_bias{0.02f};
            float softness{1.0f};
            float light_size{kDefaultShadowLightSize};
            float near_plane{0.01f};
            float far_plane{100.0f};
            float max_distance{100.0f};
            float blend_fraction{0.1f};
            float world_texel_size{0.0f};
            ShadowQuality quality{ShadowQuality::Pcf};
            /// Per-cascade culled caster counts (indexed by cascade). The
            /// shared RenderWorld::shadow_casters list is preserved for spot
            /// and point shadow passes.
            std::array<uint32_t, kMaxShadowCascades> cascade_caster_count{};
            sg::BoundingBox world_bounds;
            ShadowDebugMode debug_mode{ShadowDebugMode::Off};
        };

        struct PointLightSnapshot {
            sg::PointLight::PointLightInfo info{};
            glm::vec4 world_position{0.0f, 0.0f, 0.0f, 1.0f};
            sg::ShadowSettings shadow;
            bool cast_shadow{false};
        };

        struct SpotLightSnapshot {
            sg::SpotLight::SpotLightInfo info{};
            glm::vec4 world_position{0.0f, 0.0f, 0.0f, 1.0f};
            sg::ShadowSettings shadow;
            bool cast_shadow{false};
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

        /// Resolve the cull mode for a draw after accounting for a negative
        /// determinant world transform. Cull mode bits: 1 = front, 2 = back.
        /// Winding flip swaps front and back while leaving none/front+back alone.
        inline uint32_t effective_cull_mode(uint32_t material_cull_mode,
                                            bool winding_flipped) {
            const uint32_t cull_mode = material_cull_mode & 0x3u;
            if (!winding_flipped) {
                return cull_mode;
            }
            return ((cull_mode & 0x1u) << 1) | ((cull_mode & 0x2u) >> 1);
        }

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
            /// True when world_mat has a negative determinant (mirrored/node
            /// negative scale), which reverses triangle winding.
            bool winding_flipped{false};
        };

        /// Per-frame/per-view scene snapshot consumed by render passes.
        class RenderWorld {
        public:
            uint64_t serial{0};
            uint32_t frame_id{0};
            rhi::Viewport viewport{};
            glm::vec4 clear_color{1.0f, 1.0f, 1.0f, 1.0f};
            float exposure{1.0f};

            CameraSnapshot camera;
            LightSnapshot lights;
            DirectionalShadowSnapshot shadow;
            std::array<SpotShadowSnapshot, kMaxShadowedSpotLights> spot_shadows{};
            std::array<PointShadowSnapshot, kMaxShadowedPointLights> point_shadows{};
            uint32_t spot_shadow_count{0};
            uint32_t point_shadow_count{0};

            std::vector<DrawItem> draw_items;
            std::vector<DrawItem> opaque_items;
            std::vector<DrawItem> transparent_items;
            std::vector<DrawItem> double_sided_transparent_items;
            std::vector<DrawItem> shadow_casters;
            /// Indices into shadow_casters retained by each directional
            /// cascade light-frustum cull. Empty when directional shadows are
            /// disabled.
            std::array<std::vector<uint32_t>, kMaxShadowCascades>
                cascade_shadow_caster_indices;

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

            /// Shadow map resolution used when fitting the directional light.
            /// Defaults to 2048 to match the default pipeline profile.
            /// Oversized values are clamped to kMaxShadowMapResolution; zero
            /// disables shadow map fitting for that light type.
            void set_shadow_map_size(uint32_t size) {
                _shadow_map_size = normalize_shadow_map_resolution(size);
            }
            uint32_t shadow_map_size() const { return _shadow_map_size; }

            /// Per-type shadow map resolutions for spot layers and point cube
            /// faces. Defaults match the default pipeline profile.
            void set_spot_shadow_map_size(uint32_t size) {
                _spot_shadow_map_size = normalize_shadow_map_resolution(size);
            }
            uint32_t spot_shadow_map_size() const {
                return _spot_shadow_map_size;
            }
            void set_point_shadow_map_size(uint32_t size) {
                _point_shadow_map_size = normalize_shadow_map_resolution(size);
            }
            uint32_t point_shadow_map_size() const {
                return _point_shadow_map_size;
            }

            /// Point cube-array shadows require VkPhysicalDeviceFeatures::
            /// imageCubeArray. When unavailable the renderer disables point
            /// shadow extraction/host passes gracefully.
            void set_point_shadows_enabled(bool enabled) {
                _point_shadows_enabled = enabled;
            }
            bool point_shadows_enabled() const {
                return _point_shadows_enabled;
            }

            /// Upper bound on per-light cascade count (clamped to 1..4).
            void set_shadow_max_cascades(uint32_t count) {
                _shadow_max_cascades = normalize_shadow_max_cascades(count);
            }
            uint32_t shadow_max_cascades() const { return _shadow_max_cascades; }

            void set_shadow_debug_mode(ShadowDebugMode mode) {
                _shadow_debug_mode = normalize_shadow_debug_mode(mode);
            }
            ShadowDebugMode shadow_debug_mode() const { return _shadow_debug_mode; }

            /// Renderer-wide shadow filter preset (PCF or PCSS). Individual
            /// lights may override it through ShadowSettings.
            void set_shadow_quality(ShadowQuality quality) {
                _shadow_quality = normalize_shadow_quality(quality);
            }
            ShadowQuality shadow_quality() const { return _shadow_quality; }

        private:
            uint32_t _shadow_map_size{2048};
            uint32_t _spot_shadow_map_size{1024};
            uint32_t _point_shadow_map_size{512};
            bool _point_shadows_enabled{true};
            uint32_t _shadow_max_cascades{kMaxShadowCascades};
            ShadowDebugMode _shadow_debug_mode{ShadowDebugMode::Off};
            ShadowQuality _shadow_quality{ShadowQuality::Pcf};
        };

    }
}
