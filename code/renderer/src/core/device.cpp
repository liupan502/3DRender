
#include <core/physical_device.h>
#include <core/queue.h>
#include <core/instance.h>
#include <core/vk_common.h>

#include <string>

#include <core/device.h>

using namespace zr::core;

bool Device::map_memory_type_to_idx(uint32_t type_bits, VkFlags req_mask, uint32_t *type_idx) const{
    if (!_physical_device) {
        return false;
    }
    return _physical_device->map_memory_type_to_idx(type_bits, req_mask, type_idx);
}

Device::Device(PhysicalDevice *physical_device) : _physical_device(physical_device), _allocator(nullptr){
    assert(physical_device);

    _has_dedicated_transfer_queue = _physical_device->has_dedicated_transfer_queue();
    _transfer_queue_family_idx = _physical_device->get_transfer_queue_family_idx();
    const uint32_t graphic_family = _physical_device->get_graphic_queue_family_idx();

    VkDeviceQueueCreateInfo queue_ci = create_queue_create_info(graphic_family);
    VkDeviceQueueCreateInfo transfer_queue_ci{};
    uint32_t queue_count = 1;
    if (_has_dedicated_transfer_queue &&
        _transfer_queue_family_idx != graphic_family) {
        transfer_queue_ci = create_queue_create_info(_transfer_queue_family_idx);
        queue_count = 2;
    }

    VkDeviceQueueCreateInfo queue_cis[2] = {queue_ci, transfer_queue_ci};
    VkDeviceCreateInfo device_ci{};
    device_ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device_ci.queueCreateInfoCount = queue_count;
    device_ci.pQueueCreateInfos = queue_cis;
    device_ci.enabledLayerCount = 0;
    device_ci.ppEnabledLayerNames = nullptr;
    device_ci.enabledExtensionCount = 1;
    const char* extension_name = "VK_KHR_swapchain";
    device_ci.ppEnabledExtensionNames = &(extension_name);

    // Enable hardware features required by layered/cube-array render targets
    // and anisotropic samplers when the physical device supports them.
    VkPhysicalDeviceFeatures available_features{};
    vkGetPhysicalDeviceFeatures(_physical_device->get(), &available_features);
    VkPhysicalDeviceFeatures enabled_features{};
    enabled_features.imageCubeArray = available_features.imageCubeArray;
    enabled_features.samplerAnisotropy = available_features.samplerAnisotropy;
    device_ci.pEnabledFeatures = &enabled_features;

    CALL_VK(vkCreateDevice(_physical_device->get(), &device_ci, nullptr, &_vk_device));

    VkQueue vk_queue;
    vkGetDeviceQueue(_vk_device, get_graphic_queue_family_idx(), 0, &vk_queue);
    _queue = std::make_shared<Queue>(vk_queue, get_graphic_queue_family_idx(), 0);

    if (_has_dedicated_transfer_queue &&
        _transfer_queue_family_idx != get_graphic_queue_family_idx()) {
        VkQueue vk_transfer_queue = VK_NULL_HANDLE;
        vkGetDeviceQueue(_vk_device, _transfer_queue_family_idx, 0, &vk_transfer_queue);
        _transfer_queue = std::make_shared<Queue>(
            vk_transfer_queue, _transfer_queue_family_idx, 0);
    }

    VmaVulkanFunctions vulkanFunctions = {};
    vulkanFunctions.vkGetInstanceProcAddr = &vkGetInstanceProcAddr;
    vulkanFunctions.vkGetDeviceProcAddr = &vkGetDeviceProcAddr;

    VmaAllocatorCreateInfo allocatorCreateInfo = {};
    allocatorCreateInfo.flags = 0;
    allocatorCreateInfo.vulkanApiVersion = VK_API_VERSION_1_0;
    allocatorCreateInfo.instance = _physical_device->get_instance()->get();
    allocatorCreateInfo.physicalDevice = _physical_device->get();
    allocatorCreateInfo.device = _vk_device;
    allocatorCreateInfo.pVulkanFunctions = &vulkanFunctions;
    vmaCreateAllocator(&allocatorCreateInfo, &_allocator);
}

VkDeviceQueueCreateInfo Device::create_queue_create_info(uint32_t queue_family_idx) const {
    VkDeviceQueueCreateInfo ci{};
    float properties[1] = {1.0f};
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    ci.queueFamilyIndex = queue_family_idx;
    ci.flags = 0;
    ci.queueCount = 1;
    ci.pQueuePriorities = properties;

    return ci;
}

const VkPhysicalDeviceProperties& Device::get_physical_properties() const {
    return _physical_device->get_properties();
}

uint32_t  Device::get_graphic_queue_family_idx() const {
    return _physical_device->get_graphic_queue_family_idx();
}

bool Device::has_dedicated_transfer_queue() const {
    return _has_dedicated_transfer_queue;
}

uint32_t Device::get_transfer_queue_family_idx() const {
    return _transfer_queue_family_idx;
}

uint32_t Device::get_upload_queue_family_idx() const {
    return _has_dedicated_transfer_queue ? _transfer_queue_family_idx
                                         : get_graphic_queue_family_idx();
}

Device::~Device() {
    if (_allocator) {
        vmaDestroyAllocator(_allocator);
    }
    vkDestroyDevice(_vk_device, nullptr);
}