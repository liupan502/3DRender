#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <glm/glm.hpp>

#include <rhi/rhi.h>
#include <rhi/rhi_resource.h>
#include <core/render_world.h>

namespace zr {
    namespace sg {
        class Texture;
    }

    namespace core {
        class UniformBuffer;
        class DescriptorSet;
        class Pipeline;
        class AssetManager;

        /// Renderer-owned GPU resource registry. All resources are keyed by the
        /// stable object ids extracted into RenderWorld; scene pointers are only
        /// used transiently to read upload data.
        class RenderResourceRegistry {
        public:
            struct TextureResource {
                rhi::TextureRef texture;
                rhi::SampleStateRef sampler;

                bool valid() const { return texture && sampler; }
            };

            struct MeshDrawInfo {
                rhi::RenderPrimitive primitive;
                uint32_t index_count{0};
            };

            explicit RenderResourceRegistry(rhi::RHI& rhi);
            ~RenderResourceRegistry();

            RenderResourceRegistry(const RenderResourceRegistry&) = delete;
            RenderResourceRegistry& operator=(const RenderResourceRegistry&) = delete;

            void reset();
            /// Attach the renderer-owned asset runtime. When set, prepare()
            /// pumps pending GPU asset uploads before scene resources and
            /// asset-backed textures are ensured ready on first use.
            void set_asset_manager(AssetManager* asset_manager);
            /// Synchronize CPU snapshots into GPU resources: prune removed
            /// objects, upload dirty meshes/textures, and refresh uniform data.
            void prepare(const RenderWorld& world);
            /// Commit per-node history (previous world transforms) after the
            /// graph has been executed for this RenderWorld.
            void commit_frame(const RenderWorld& world);

            MeshDrawInfo get_mesh_draw_info(uint64_t mesh_id);
            uint32_t get_mesh_index_count(uint64_t mesh_id) const;
            rhi::IndexFormat get_mesh_index_format(uint64_t mesh_id) const;

            std::shared_ptr<DescriptorSet> get_descriptor_set(uint64_t node_id,
                                                              Pipeline& pipeline,
                                                              uint32_t variant = 0);
            std::shared_ptr<UniformBuffer> get_node_uniform_buffer(uint64_t node_id);
            /// Per-node shadow pass UBO. shadow_slot indexes the flat
            /// directional/spot/point shadow UBO slot space.
            std::shared_ptr<UniformBuffer> get_node_shadow_uniform_buffer(
                uint64_t node_id, uint32_t shadow_slot = 0);
            glm::mat4 get_node_pre_world_mat(uint64_t node_id, const glm::mat4& fallback) const;
            void set_node_pre_world_mat(uint64_t node_id, const glm::mat4& mat);

            std::shared_ptr<UniformBuffer> get_material_pbr_buffer(uint64_t material_id);
            std::shared_ptr<UniformBuffer> get_material_fragment_buffer(uint64_t material_id);
            std::shared_ptr<UniformBuffer> get_material_custom_buffer(uint64_t material_id);
            std::shared_ptr<UniformBuffer> get_skin_palette_buffer(uint64_t skin_id);

            TextureResource get_texture(uint64_t texture_id) const;
            /// Upload a texture that is not part of a scene RenderWorld (for
            /// example pass-owned lookup textures). It is retained across prune.
            TextureResource upload_texture(const sg::Texture& texture);

            std::vector<std::shared_ptr<UniformBuffer>> get_directional_light_buffers();
            std::shared_ptr<UniformBuffer> get_point_light_buffer();
            std::shared_ptr<UniformBuffer> get_spot_light_buffer();
            std::shared_ptr<UniformBuffer> get_light_vertex_buffer();
            std::shared_ptr<UniformBuffer> get_sh_buffer();
            std::shared_ptr<UniformBuffer> get_shadow_globals_buffer();

            // Diagnostics, mainly useful for tests.
            size_t node_count() const;
            size_t material_count() const;
            size_t mesh_count() const;
            size_t skin_count() const;
            size_t texture_count() const;
            bool has_mesh(uint64_t mesh_id) const;
            bool has_material(uint64_t material_id) const;
            bool has_skin(uint64_t skin_id) const;
            bool has_texture(uint64_t texture_id) const;

        private:
            struct Impl;
            std::unique_ptr<Impl> _impl;
        };
    }
}
