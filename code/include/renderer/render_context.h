//
// Created by zhida.ji1 on 2022/8/15.
//
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>
#include <vulkan/vulkan.h>

#ifdef PLATFORM_ANDROID
#include <android/asset_manager.h>
#include <android/native_window.h>
#elif PLATFORM_GLFW
#include <GLFW/glfw3.h>
#endif

namespace zr{
    namespace core {
        class Instance;
        class PhysicalDevice;
        class Device;
        class Queue;
        class CommandPool;
        class Swapchain;
        class DescriptorPool;
        class PipelineLayout;
        class DescriptorLayout;
        class CommandBuffer;
    }

    class RenderContext{
    public:
        RenderContext() {};
        virtual ~RenderContext();
#ifdef PLATFORM_ANDROID
        bool init(AAssetManager* asset_mgr, ANativeWindow* window, VkFormat swapchain_fmt);
#elif  PLATFORM_GLFW
        bool init(GLFWwindow* window, VkFormat swapchain_fmt);
#endif
        inline std::shared_ptr<core::Swapchain> get_swapchain() { return _swap_chain;};
        inline std::shared_ptr<core::CommandPool> get_cmd_pool() { return _cmd_pool;};
        inline std::shared_ptr<core::Device> get_device() { return _device;};
        // inline std::shared_ptr<core::DescriptorPool> get_desc_pool() { return _desc_pool;};
        inline std::shared_ptr<core::PhysicalDevice> get_gpu() { return _physical_device;};
        inline std::shared_ptr<core::Queue> get_queue() { return _queue;};
        inline std::shared_ptr<core::Instance> get_instance() { return _instance; };
        // inline std::shared_ptr<core::PipelineLayout> get_pipeline_layout() { return _pipeline_layout;};

        // Swapchain management
        bool recreate_swapchain(VkExtent2D desired_extent = {0, 0});
        VkResult acquire_image(VkSemaphore signal_semaphore, uint32_t* out_image_index,
                               uint64_t timeout = UINT64_MAX);
        VkResult present(VkQueue queue, uint32_t image_index,
                         VkSemaphore wait_semaphore = VK_NULL_HANDLE);

        // Command submission
        void submit(VkQueue queue, VkCommandBuffer cmd_buf, VkSemaphore wait_semaphore,
                   VkPipelineStageFlags wait_stage, VkFence fence,
                   VkSemaphore signal_semaphore = VK_NULL_HANDLE);
        void submit(VkQueue queue, VkCommandBuffer cmd_buf,
                   const std::vector<VkSemaphore>& wait_semaphores,
                   const std::vector<VkPipelineStageFlags>& wait_stages,
                   VkFence fence, VkSemaphore signal_semaphore = VK_NULL_HANDLE);

        // Deferred GPU resource destruction: retire at least two frame sequences
        // later, so both in-flight slots are guaranteed finished before release.
        void set_retire_sequence(uint32_t sequence) { _retire_sequence = sequence; }
        void defer_release(std::function<void()> release);
        void collect_retired(uint32_t completed_sequence);
        void flush_retired();

    private:
        void setup_debug_messenger();
        std::shared_ptr<core::PhysicalDevice> _physical_device;
        std::shared_ptr<core::Instance> _instance;
        std::shared_ptr<core::Device> _device;
        std::shared_ptr<core::CommandPool> _cmd_pool;
        std::shared_ptr<core::Queue> _queue;
        std::shared_ptr<core::Swapchain> _swap_chain;
        VkFormat _swapchain_format{VK_FORMAT_B8G8R8A8_SRGB};
        uint32_t _retire_sequence{0};
        std::vector<std::pair<uint32_t, std::function<void()>>> _retire_queue;
        // std::shared_ptr<core::DescriptorPool> _desc_pool;
        // std::shared_ptr<core::DescriptorLayout> _desc_layout;
        // std::shared_ptr<core::PipelineLayout> _pipeline_layout;

        VkDebugUtilsMessengerEXT _debug_messenger{VK_NULL_HANDLE};
    };
}
