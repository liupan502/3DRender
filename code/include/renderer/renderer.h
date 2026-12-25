#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <rhi/rhi.h>

namespace zr {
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
