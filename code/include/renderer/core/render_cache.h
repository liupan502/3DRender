#pragma once

#include <cstdint>

#include <rhi/rhi.h>
#include <core/render_world.h>
#include <core/render_resource_registry.h>

namespace zr {
    namespace core {
        class PipelineManager;
        struct CameraInfo;

        /// Per-pass execution context. Passes consume the extracted RenderWorld
        /// snapshot and the renderer-owned GPU resource registry; they never
        /// touch the scene directly.
        struct RenderFrameContext {
            rhi::RHI* rhi{nullptr};
            RenderResourceRegistry* registry{nullptr};
            const RenderWorld* world{nullptr};
            const CameraInfo* camera_info{nullptr};
            PipelineManager* pipeline_mgr{nullptr};
            uint32_t frame_id{0};
            uint32_t graph_width{0};
            uint32_t graph_height{0};
            rhi::Viewport viewport{};
        };

        /// Compatibility façade: the old scene-coupled cache is now backed by
        /// the renderer-owned GPU resource registry.
        using RenderCache = RenderResourceRegistry;
    }
}
