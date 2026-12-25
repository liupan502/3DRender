#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <rhi/rhi.h>
#include <rhi/rhi_resource.h>

namespace zr {
    namespace sg {
        class Scene;
        class Node;
        class Material;
        class Skin;
        class Texture;
        class Camera;
    }

    namespace core {
        class UniformBuffer;
        class DescriptorSet;
        class Pipeline;
        class PipelineManager;
        struct CameraInfo;

        struct RenderFrameContext {
            rhi::RHI* rhi{nullptr};
            class RenderCache* cache{nullptr};
            sg::Scene* scene{nullptr};
            sg::Camera* camera{nullptr};
            const CameraInfo* camera_info{nullptr};
            PipelineManager* pipeline_mgr{nullptr};
            uint32_t frame_id{0};
            uint32_t graph_width{0};
            uint32_t graph_height{0};
        };

        class RenderCache {
        public:
            struct TextureResource {
                rhi::TextureRef texture;
                rhi::SampleStateRef sampler;

                bool valid() const { return texture && sampler; }
            };

            explicit RenderCache(rhi::RHI& rhi);
            ~RenderCache();

            RenderCache(const RenderCache&) = delete;
            RenderCache& operator=(const RenderCache&) = delete;

            void reset();
            void upload_scene(sg::Scene& scene);
            void update_scene(sg::Scene& scene);

            rhi::RenderPrimitive get_render_primitive(sg::Node& node);
            std::shared_ptr<DescriptorSet> get_descriptor_set(sg::Node& node, Pipeline& pipeline);

            std::shared_ptr<UniformBuffer> get_node_uniform_buffer(sg::Node& node);
            std::shared_ptr<UniformBuffer> get_material_pbr_buffer(sg::Material& material);
            std::shared_ptr<UniformBuffer> get_material_fragment_buffer(sg::Material& material);
            std::shared_ptr<UniformBuffer> get_material_custom_buffer(sg::Material& material);
            std::shared_ptr<UniformBuffer> get_skin_palette_buffer(sg::Skin& skin);

            TextureResource get_texture(sg::Texture* texture);
            TextureResource upload_texture(sg::Texture& texture);

            std::vector<std::shared_ptr<UniformBuffer>> get_directional_light_buffers();
            std::shared_ptr<UniformBuffer> get_point_light_buffer();
            std::shared_ptr<UniformBuffer> get_spot_light_buffer();
            std::shared_ptr<UniformBuffer> get_light_vertex_buffer();
            std::shared_ptr<UniformBuffer> get_sh_buffer();

        private:
            struct Impl;
            std::unique_ptr<Impl> _impl;
        };
    }
}
