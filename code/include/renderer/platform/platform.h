#pragma once

#include <memory>
#include <string>
#include <vector>

#include <vulkan/vulkan.h>

namespace zr {
namespace platform {

enum class SurfaceKind {
    Unknown = 0,
    Glfw = 1,
    Android = 2,
};

/// Platform window/surface abstraction. The engine only talks to this
/// interface; backend headers (GLFW, Android NDK) stay in platform/
/// implementation files.
class Surface {
public:
    virtual ~Surface() = default;
    virtual bool valid() const = 0;
    virtual void* native_handle() const = 0;
    virtual SurfaceKind kind() const = 0;
};

/// Desktop GLFW window surface.
class GlfwSurface final : public Surface {
public:
    explicit GlfwSurface(void* glfw_window);
    ~GlfwSurface() override = default;

    bool valid() const override;
    void* native_handle() const override;
    SurfaceKind kind() const override { return SurfaceKind::Glfw; }

    void* glfw_window() const { return _window; }

private:
    void* _window{nullptr};
};

/// Android ANativeWindow surface.
class AndroidSurface final : public Surface {
public:
    explicit AndroidSurface(void* native_window);
    ~AndroidSurface() override = default;

    bool valid() const override;
    void* native_handle() const override;
    SurfaceKind kind() const override { return SurfaceKind::Android; }

    void* native_window() const { return _window; }

private:
    void* _window{nullptr};
};

/// Everything the RHI/context bootstrap needs from the host platform:
/// the native surface plus the platform asset manager and optional asset root.
struct PlatformContext {
    std::shared_ptr<Surface> surface;
    /// AAssetManager* on Android; null on desktop.
    void* asset_manager{nullptr};
    /// Root used by the desktop directory VFS. Empty keeps the current
    /// compatibility base directory.
    std::string asset_root;

    bool valid() const { return surface && surface->valid(); }
};

/// Build the concrete surface for the current platform build.
/// On desktop `native_window` is a GLFWwindow*; on Android it is an
/// ANativeWindow*.
std::shared_ptr<Surface> create_surface(void* native_window);

/// Build a platform context from the compatibility NativeWindowHandle values.
PlatformContext make_platform_context(void* native_window,
                                      void* asset_manager = nullptr,
                                      const std::string& asset_root = {});

/// Instance extensions required by the platform surface implementation.
std::vector<const char*> required_instance_extensions(const PlatformContext& context);

/// Create a VkSurfaceKHR from the platform surface. Backend-specific code is
/// contained in the platform implementation.
bool create_vulkan_surface(VkInstance instance,
                           const Surface& surface,
                           VkSurfaceKHR& out_surface,
                           std::string* error = nullptr);

/// Swapchain format preferred by the platform presentation engine.
VkFormat default_swapchain_format(const PlatformContext& context);

bool is_android_platform(const PlatformContext& context);

}  // namespace platform
}  // namespace zr
