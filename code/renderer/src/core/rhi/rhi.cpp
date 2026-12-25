#include <rhi/rhi.h>
#include <rhi/vulkan/vulkan_rhi.h>
#include <platform/platform.h>
#include <memory>

namespace rhi {

void RHI::init(const void* window)
{
    init(zr::platform::make_platform_context(
        const_cast<void*>(window), nullptr, std::string()));
}

std::unique_ptr<RHI> create_rhi()
{
    return std::make_unique<VulkanRHI>();
}

}
