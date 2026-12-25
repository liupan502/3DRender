#pragma once
#include <string>
#include <memory>
#include <map>
#include <vector>
#include <unordered_map>
#include <unordered_set>

#include <core/fg/fg_render_resource.h>
#include <core/fg/fg_render_pass.h>
#include <rhi/rhi.h>

namespace zr {
    namespace sg {
        class Scene;
    }
    namespace core {
        class RenderCache;

        class RenderGraph {
            private:
            struct ImagePlan;
            struct PoolPlan;
            struct PassPlan;

            public:
            RenderGraph() : _need_bake(true) {}
            explicit RenderGraph(rhi::RHI& rhi);
            virtual ~RenderGraph();

            void reset();
            std::shared_ptr<FgRenderPass> add_pass(const std::string& pass_name, bool is_swapchain = false);

            void bake();

            /// CPU-only compile phase: validates the graph, orders passes, culls
            /// passes that do not contribute to the output, computes resource
            /// lifetimes, pools transient textures and plans automatic layouts.
            bool bake_cpu();

            std::shared_ptr<FgRenderTextureResource> get_tex_res(const std::string& name);

            const std::vector<std::string>& get_ordered_passes() const {
                return _ordered_passes;
            }
            bool contains_tex_res(const std::string& name) const;

            void execute(sg::Scene& scene, RenderCache& cache);

            inline bool need_bake() const {
                return _need_bake;
            }
            inline bool compiled() const {
                return _compiled;
            }

            void add_image_view(const std::string& tex_name, std::shared_ptr<ImageView> img_view);
            std::shared_ptr<ImageView> get_image_view(const std::string& tex_name);

            std::shared_ptr<rhi::Texture> get_image(const std::string& img_name, uint8_t idx = 0);
            rhi::TextureRef get_texture_handle(const std::string& tex_name);

            void set_swapchain_texture(rhi::TextureRef tex);

            // Diagnostics, mainly useful for tests.
            uint32_t pool_count() const { return static_cast<uint32_t>(_pools.size()); }
            int pool_index_for_image(const std::string& img_name) const;

            protected:
            bool compile_cpu();
            bool order_passes();
            bool cull_passes();
            void compute_texture_lifetimes();
            void build_resource_plans();
            bool build_pool_plans();
            bool build_pass_plans();
            bool create_gpu_resources();
            void destroy_gpu_resources();
            rhi::TextureRef get_texture_for_resource(const std::string& resource_name,
                                                      uint32_t slot);
            rhi::RenderTargetRef get_or_create_render_target_impl(
                const PassPlan& pass_plan, uint32_t slot);
            std::shared_ptr<rhi::RenderTarget> get_or_create_render_target(
                const PassPlan& pass_plan, uint32_t slot);

            struct ImagePlan {
                std::string img_name;
                rhi::AttachmentInfo attachment_info;
                std::vector<std::string> resource_names;
                bool swapchain_import{false};
                bool sampled{false};
                uint32_t first_pass{UINT32_MAX};
                uint32_t last_pass{0};
                int pool_index{-1};
            };

            struct PoolPlan {
                rhi::TextureCreateInfo create_info;
                std::vector<rhi::TextureRef> textures;
            };

            struct PassPlan {
                std::string name;
                bool is_swapchain{false};
                std::vector<std::string> color_resources;
                std::vector<std::string> resolve_resources;
                std::vector<std::string> depth_resources;
                std::vector<std::string> input_resources;
                std::vector<rhi::TextureLayout> color_initial_layouts;
                std::vector<rhi::TextureLayout> color_final_layouts;
                std::vector<rhi::TextureLayout> resolve_initial_layouts;
                std::vector<rhi::TextureLayout> resolve_final_layouts;
                rhi::TextureLayout depth_initial_layout{rhi::TextureLayout::Undefined};
                rhi::TextureLayout depth_final_layout{rhi::TextureLayout::Undefined};
            };

            rhi::RHI* _rhi{nullptr};
            bool _need_bake{true};
            bool _compiled{false};

            std::unordered_map<std::string, std::shared_ptr<FgRenderTextureResource>> _tex_res_map;
            std::unordered_map<std::string, std::shared_ptr<FgRenderPass>> _render_pass_map;
            std::string _swapchain_pass_name;
            std::unordered_set<std::string> _swapchain_pass_names;
            std::vector<std::string> _ordered_passes;

            std::unordered_map<std::string, std::unordered_set<std::string>> _pass_dependencies;
            std::unordered_map<std::string, std::string> _resource_to_image;

            std::unordered_map<std::string, ImagePlan> _image_plans;
            std::vector<PoolPlan> _pools;
            std::unordered_map<std::string, PassPlan> _pass_plans;

            // render targets per pass per frame slot (non-swapchain passes)
            std::unordered_map<std::string, std::vector<rhi::RenderTargetRef>> _slot_render_targets;
            // render targets for swapchain pass, keyed by acquired image index
            std::unordered_map<std::string,
                std::unordered_map<uint32_t, rhi::RenderTargetRef>> _swapchain_render_targets;

            // Per frame slot layout state, indexed by pool index.
            std::vector<std::vector<rhi::TextureLayout>> _slot_layouts;
            uint32_t _frames_in_flight{1};

            std::shared_ptr<ImageView> _unused_image_view;
            std::unordered_map<std::string, std::shared_ptr<ImageView>> _image_view_map;
            rhi::TextureRef _swapchain_texture_override;
        };
    }
}
