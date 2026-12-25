#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <rhi/rhi.h>

namespace zr {
    namespace engine {
        class View;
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
        void shutdown();

        FrameResult render(engine::View& view);
        void request_resize(uint32_t width, uint32_t height);
        void wait_idle();

        rhi::RHI* get_rhi() const;
        rhi::SwapchainInfo get_swapchain_info() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> _impl;
    };
}
