#pragma once
#include <vector>
#include <unordered_set>
#include <string>
#include <memory>

#include <rhi/rhi_definitions.h>
#include <rhi/rhi_resource.h>
#include <rhi/rhi.h>

namespace zr {

    namespace core {
        class FgRenderTextureResource;
        class RenderGraph;
        class RenderPassModule;
        class Pipeline;
        class DescriptorSet;
        struct RenderFrameContext;

        struct PassResources {
            std::vector<rhi::TextureRef> input_textures;
            // Subresource views aligned with input_textures. Layered/cube
            // resources expose a view of the declared layer/face; plain 2D
            // resources expose their full default view.
            std::vector<rhi::TextureViewRef> input_texture_views;
            std::vector<rhi::AttachmentInfo> input_attachment_infos;
            rhi::RenderTargetRef render_target;
        };

        struct PassGpuState {
            std::shared_ptr<Pipeline> pipeline;
            std::shared_ptr<DescriptorSet> descriptor_set;
            rhi::SampleStateRef sampler;
        };

        class FgRenderPass {

            public:
            FgRenderPass() : _fg{nullptr}, _name("") {};
            FgRenderPass(RenderGraph* fg, const std::string& pass_name) : _fg(fg), _name(pass_name) {};
            virtual ~FgRenderPass();
            void add_depth_stencil_output(const std::string& name, const rhi::AttachmentInfo& attachment_info);
            bool add_depth_stencil_input(const std::string& name);
            void add_reslove_output(const std::string& name, const rhi::AttachmentInfo& attachment_info);
            bool add_color_input(const std::string& name);
            void add_color_output(const std::string& name, const rhi::AttachmentInfo& attachment_info);
            void add_preserve(const std::string& name);
            bool add_texture_sample(const std::string& name);
            void prepare(const PassResources& res, const RenderFrameContext& ctx);
            void execute(const PassResources& res, const RenderFrameContext& ctx);
            std::unordered_set<std::string> get_outputs() const;

            std::vector<rhi::TextureRef> get_color_output_textures();

            inline const std::vector<std::string>& get_depth_stencil_inputs() const {
                return _depth_stencil_inputs;
            }

            inline const std::vector<std::string>& get_color_inputs() const {
                return _color_inputs;
            }

            inline const std::vector<std::string>& get_inputs() const {
                return _inputs;
            }

            inline const std::vector<std::string>& get_color_outputs() const {
                return _color_outputs;
            }

            inline const std::vector<std::string>& get_resloved_outputs() const {
                return _resloved_outputs;
            }

            inline const std::vector<std::string>& get_depth_stencil_outputs() const {
                return _depth_stencil_outputs;
            }

            inline const std::string& get_name() const {
                return _name;
            }

            void set_module(std::shared_ptr<RenderPassModule> module);
            inline std::shared_ptr<RenderPassModule> get_module() const {
                return _module;
            }

            inline PassGpuState& gpu_state() {
                return _gpu_state;
            }

            inline const PassGpuState& gpu_state() const {
                return _gpu_state;
            }

            inline const std::vector<std::string>& get_texture_samples() {
                return _texture_samples;
            }

            rhi::SampleCount get_sample_count();

            rhi::Extent2D get_display_size();

            protected:
            private:
            RenderGraph* _fg;
            std::string _name;
            std::vector<std::string> _depth_stencil_inputs;
            std::vector<std::string> _color_inputs;
            std::vector<std::string> _inputs;
            std::vector<std::string> _color_outputs;
            std::vector<std::string> _depth_stencil_outputs;
            std::vector<std::string> _resloved_outputs;
            std::vector<std::string> _texture_samples;
            std::shared_ptr<RenderPassModule> _module;
            PassGpuState _gpu_state;
        };
    }
}
