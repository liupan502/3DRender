#include <rhi/rhi.h>
#include <rhi/vulkan/vulkan_rhi.h>
#include <memory>

namespace rhi {

std::unique_ptr<RHI> create_rhi()
{
    return std::make_unique<VulkanRHI>();
}

}
