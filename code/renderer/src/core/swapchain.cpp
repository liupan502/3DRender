//
// Created by zhida.ji1 on 2022/8/9.
//
#include <core/core.h>
#include <algorithm>

using namespace zr::core;

Swapchain::Swapchain(std::shared_ptr<Device> device, VkFormat target_format,
                     VkExtent2D desired_extent, VkSwapchainKHR old_swapchain) :
    _device(device){
    auto gpu = _device->get_gpu(); 
    
    std::vector<VkSurfaceFormatKHR> formats = gpu->get_formats();
    for (auto fmt : formats) {
        if (fmt.format == target_format) {
            _suitable_fmt = fmt;
            break;
        }
    }
    if (_suitable_fmt.format == VK_FORMAT_UNDEFINED && !formats.empty()) {
        _suitable_fmt = formats[0];
    }

    VkSurfaceCapabilitiesKHR surface_cap{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu->get(),
                                             gpu->get_instance()->get_surface(),
                                             &surface_cap);
    if (surface_cap.currentExtent.width != UINT32_MAX) {
        _display_size = surface_cap.currentExtent;
    } else {
        VkExtent2D requested = desired_extent;
        if (requested.width == 0 || requested.height == 0) {
            requested.width = 1280;
            requested.height = 720;
        }
        requested.width = std::clamp(requested.width,
            surface_cap.minImageExtent.width, surface_cap.maxImageExtent.width);
        requested.height = std::clamp(requested.height,
            surface_cap.minImageExtent.height, surface_cap.maxImageExtent.height);
        _display_size = requested;
    }

    if (_display_size.width == 0 || _display_size.height == 0 ||
        _suitable_fmt.format == VK_FORMAT_UNDEFINED) {
        _valid = false;
        return;
    }

    uint32_t desired_image_count = surface_cap.minImageCount + 1;
    if (surface_cap.maxImageCount > 0 && desired_image_count > surface_cap.maxImageCount) {
        desired_image_count = surface_cap.maxImageCount;
    }

    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = gpu->get_instance()->get_surface();
    ci.queueFamilyIndexCount = 1;
    ci.pQueueFamilyIndices = &gpu->get_graphic_queue_family_idx();
    ci.imageExtent = _display_size;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.imageFormat = _suitable_fmt.format;
    ci.imageColorSpace = _suitable_fmt.colorSpace;
    ci.imageArrayLayers = 1;
    ci.clipped = VK_FALSE;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.minImageCount = desired_image_count;
    ci.oldSwapchain = old_swapchain;
    ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;

    VkResult create_result =
        vkCreateSwapchainKHR(_device->get_device(), &ci, nullptr, &_vk_swapchain);
    if (create_result != VK_SUCCESS) {
        _vk_swapchain = VK_NULL_HANDLE;
        _valid = false;
        return;
    }

    init_display();
    _valid = true;
}

void Swapchain::init_display() {
    _display_image_views.clear();
    _display_images.clear();
    uint32_t count = 0;
    CALL_VK(vkGetSwapchainImagesKHR(_device->get_device(), _vk_swapchain, &count, nullptr));
    
    std::vector<VkImage> images(count);
    vkGetSwapchainImagesKHR(_device->get_device(), _vk_swapchain, &count, images.data());
    for (auto& image : images) {
        _display_images.push_back(std::make_shared<Image>(_device, image));
    }

    for (auto& display_image : _display_images) {
        _display_image_views.push_back(std::make_shared<ImageView>(_device,
                display_image,  _suitable_fmt.format, VK_IMAGE_VIEW_TYPE_2D));
    }
}

Swapchain::~Swapchain() {
    if (_vk_swapchain != VK_NULL_HANDLE && _device) {
        vkDestroySwapchainKHR(_device->get_device(), _vk_swapchain, nullptr);
    }
}
