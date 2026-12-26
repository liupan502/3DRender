#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <rhi/rhi.h>
#include <core/shadow_data.h>

namespace zr {
    using core::ShadowDebugMode;
    namespace engine {
        class View;
    }
    namespace platform {
        struct PlatformContext;
        class VirtualFileSystem;
    }
    namespace core {
        class AssetManager;
    }

    struct NativeWindowHandle {
        void* window{nullptr};
        void* asset_manager{nullptr};
    };

    struct RendererConfig {
        rhi::SampleCount samples = rhi::SampleCount::SC_COUNT_8;
        uint32_t frames_in_flight = 2;
        bool enable_validation = true;
        std::string profile = "default";
        /// Path for the persistent Vulkan pipeline cache blob. Empty disables
        /// persistence.
        std::string pipeline_cache_path;
        /// Optional asset root for the per-renderer VFS. Empty keeps using the
        /// compatibility FileHelper base directory.
        std::string asset_base_dir;
        /// Directional shadow map resolution per cascade (fixed, independent
        /// of swapchain).
        uint32_t shadow_map_size{2048};
        /// Spot shadow map resolution per shadow slot layer.
        uint32_t spot_shadow_map_size{1024};
        /// Point shadow cube face resolution per face (six faces per slot).
        uint32_t point_shadow_map_size{512};
        /// Upper bound on per-light directional cascade count (clamped 1..4).
        uint32_t shadow_max_cascades{core::kMaxShadowCascades};
        /// Shadow debug visualization mode; Off preserves normal rendering.
        core::ShadowDebugMode shadow_debug_mode{core::ShadowDebugMode::Off};
        /// Shadow filter preset. Pcf preserves the original shadow output;
        /// Pcss enables blocker-search soft shadows. Individual lights may
        /// override this via ShadowSettings::use_quality_override.
        core::ShadowQuality shadow_quality{core::ShadowQuality::Pcf};
    };

    enum class FrameResult {
        Ok,
        Skipped,
        Failed
    };

    class Renderer {
    public:
        Renderer();
        ~Renderer();
        Renderer(const Renderer&) = delete;
        Renderer& operator=(const Renderer&) = delete;

        bool init(const NativeWindowHandle& window, const RendererConfig& config = {});
        /// Bootstrap through the platform context abstraction. NativeWindowHandle
        /// overload routes through this one.
        bool init(const platform::PlatformContext& context,
                  const RendererConfig& config = {});
        void shutdown();

        FrameResult render(engine::View& view);
        void request_resize(uint32_t width, uint32_t height);
        void wait_idle();

        rhi::RHI* get_rhi() const;
        rhi::SwapchainInfo get_swapchain_info() const;
        platform::VirtualFileSystem* get_vfs() const;
        core::AssetManager* get_asset_manager() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> _impl;
    };
}
