#include <platform/platform.h>

#include <utils/log.h>

#if defined(PLATFORM_ANDROID)
#include <android/native_window.h>
#include <vulkan/vulkan_android.h>
#elif defined(PLATFORM_GLFW)
#include <GLFW/glfw3.h>
#endif

namespace zr {
namespace platform {

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

}  // namespace

GlfwSurface::GlfwSurface(void* glfw_window) : _window(glfw_window) {}

bool GlfwSurface::valid() const {
    return _window != nullptr;
}

void* GlfwSurface::native_handle() const {
    return _window;
}

AndroidSurface::AndroidSurface(void* native_window) : _window(native_window) {}

bool AndroidSurface::valid() const {
    return _window != nullptr;
}

void* AndroidSurface::native_handle() const {
    return _window;
}

std::shared_ptr<Surface> create_surface(void* native_window) {
    if (!native_window) {
        return nullptr;
    }
#if defined(PLATFORM_ANDROID)
    return std::make_shared<AndroidSurface>(native_window);
#else
    return std::make_shared<GlfwSurface>(native_window);
#endif
}

PlatformContext make_platform_context(void* native_window,
                                      void* asset_manager,
                                      const std::string& asset_root) {
    PlatformContext context;
    context.surface = create_surface(native_window);
    context.asset_manager = asset_manager;
    context.asset_root = asset_root;
    return context;
}

std::vector<const char*> required_instance_extensions(const PlatformContext& context) {
    std::vector<const char*> extensions;
    if (!context.surface) {
        return extensions;
    }
    switch (context.surface->kind()) {
        case SurfaceKind::Android:
            extensions.emplace_back("VK_KHR_surface");
            extensions.emplace_back("VK_KHR_android_surface");
            break;
        case SurfaceKind::Glfw:
#if defined(PLATFORM_GLFW)
        {
            uint32_t count = 0;
            const char** glfw_extensions =
                glfwGetRequiredInstanceExtensions(&count);
            for (uint32_t i = 0; i < count; ++i) {
                if (glfw_extensions[i]) {
                    extensions.emplace_back(glfw_extensions[i]);
                }
            }
        }
#endif
            break;
        default:
            break;
    }
    return extensions;
}

bool create_vulkan_surface(VkInstance instance,
                           const Surface& surface,
                           VkSurfaceKHR& out_surface,
                           std::string* error) {
    out_surface = VK_NULL_HANDLE;
    if (instance == VK_NULL_HANDLE) {
        set_error(error, "null VkInstance");
        return false;
    }
    if (!surface.valid()) {
        set_error(error, "invalid platform surface");
        return false;
    }
    switch (surface.kind()) {
        case SurfaceKind::Android: {
#if defined(PLATFORM_ANDROID)
            VkAndroidSurfaceCreateInfoKHR create_info{};
            create_info.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
            create_info.window =
                static_cast<ANativeWindow*>(surface.native_handle());
            const VkResult result = vkCreateAndroidSurfaceKHR(
                instance, &create_info, nullptr, &out_surface);
            if (result != VK_SUCCESS) {
                set_error(error, "vkCreateAndroidSurfaceKHR failed");
                out_surface = VK_NULL_HANDLE;
                return false;
            }
            return true;
#else
            set_error(error, "Android surface is not available in this build");
            return false;
#endif
        }
        case SurfaceKind::Glfw: {
#if defined(PLATFORM_GLFW)
            GLFWwindow* window =
                static_cast<GLFWwindow*>(surface.native_handle());
            const VkResult result =
                glfwCreateWindowSurface(instance, window, nullptr, &out_surface);
            if (result != VK_SUCCESS) {
                set_error(error, "glfwCreateWindowSurface failed");
                out_surface = VK_NULL_HANDLE;
                return false;
            }
            return true;
#else
            set_error(error, "GLFW surface is not available in this build");
            return false;
#endif
        }
        default:
            set_error(error, "unsupported platform surface kind");
            return false;
    }
}

VkFormat default_swapchain_format(const PlatformContext& context) {
    if (context.surface && context.surface->kind() == SurfaceKind::Android) {
        return VK_FORMAT_R8G8B8A8_SRGB;
    }
    return VK_FORMAT_B8G8R8A8_SRGB;
}

bool is_android_platform(const PlatformContext& context) {
    return context.surface && context.surface->kind() == SurfaceKind::Android;
}

}  // namespace platform
}  // namespace zr
