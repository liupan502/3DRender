#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <rhi/rhi.h>

namespace zr {
    namespace core {
        class RenderGraph;
        class RenderPassModule;

        struct PipelineProfileConfig {
            uint32_t bloom_downsample_levels{4};
            float bloom_threshold{1.0f};
            float bloom_inv_highlight{0.05f};
            bool enable_color_grading{true};
            std::string color_grading_path{"shaders/color_grading.bin"};
        };

        struct PassModuleDescriptor {
            std::string pass_name;
            bool is_swapchain{false};
            std::shared_ptr<RenderPassModule> module;
        };

        struct PipelineProfileBuildContext {
            rhi::SwapchainInfo swapchain_info{};
            rhi::SampleCount sample_count{rhi::SampleCount::SC_COUNT_1};
        };

        class RenderPipelineProfile {
        public:
            virtual ~RenderPipelineProfile() = default;
            virtual const std::string& name() const = 0;
            virtual std::vector<PassModuleDescriptor> build_passes(
                const PipelineProfileBuildContext& ctx) const = 0;

            void apply(RenderGraph& graph, const PipelineProfileBuildContext& ctx) const;
        };

        std::unique_ptr<RenderPipelineProfile> create_pipeline_profile(
            const std::string& name, const PipelineProfileConfig& config);
    }
}
