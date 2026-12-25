#pragma once
#include "rhi/rhi_resource.h"
#include <render_context.h>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <memory>
#include <vector>

namespace rhi {
namespace vulkan {

class VulkanBuffer : public rhi::Buffer {
public:
    VulkanBuffer(std::shared_ptr<zr::RenderContext> context,
                 const BufferCreateInfo& create_info);

    virtual ~VulkanBuffer();

    VulkanBuffer(const VulkanBuffer&) = delete;
    VulkanBuffer& operator=(const VulkanBuffer&) = delete;

    inline bool is_valid() const { return _is_valid; }
    virtual VkBuffer get() const;
    inline VkDeviceSize get_size() const { return _size; }
    virtual void update(const uint8_t* data, size_t size, size_t offset = 0, bool do_unmap = true);

    inline bool is_host_visible() const { return _host_visible; }
    inline bool is_device_local() const { return !_host_visible; }
    inline VkBufferUsageFlags get_vk_usage() const { return _vk_usage; }
    inline VmaAllocation get_allocation() const { return _vma_alloc; }
    inline bool is_readback() const { return _readback; }
    inline bool is_staging() const { return _staging; }

    // Tracks the upload-manager frame serial of the most recent upload so
    // updates to resources that may still be in flight can use the graphics
    // queue's submission ordering instead of the dedicated transfer queue.
    inline uint64_t get_last_upload_serial() const { return _last_upload_serial; }
    inline void set_last_upload_serial(uint64_t serial) { _last_upload_serial = serial; }

protected:
    virtual void create_handles(VkDeviceSize size, VkBufferUsageFlags usage);

    bool map();
    void unmap();
    void flush_range(size_t offset, size_t size);

    static VkBufferUsageFlags buffer_usage_to_vk(BufferUsageFlags usage);

protected:
    std::shared_ptr<zr::RenderContext> _context;
    bool _is_valid = false;
    std::vector<VkBuffer> _vk_buffers;
    VmaAllocation _vma_alloc{VK_NULL_HANDLE};
    void* _mapped_addr{nullptr};
    bool _mapped{false};
    VkDeviceSize _size{0};
    VkBufferUsageFlags _vk_usage{0};
    BufferUsageFlags _usage_flags{0};
    bool _host_visible{false};
    bool _readback{false};
    bool _staging{false};
    uint64_t _last_upload_serial{0};
};

} // namespace vulkan
} // namespace rhi
