#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <render_context.h>
#include <rhi/rhi.h>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>

namespace rhi {
namespace vulkan {

class VulkanBuffer;
class VulkanTexture;

/// Owns reusable staging rings and batches buffer/image upload work.
/// In a frame, copy-only uploads are submitted on the dedicated transfer
/// queue when available; graphics-requiring work (mip blits) and updates to
/// resources that may still be referenced by an in-flight frame fall back to
/// the frame's graphics command buffer. Outside a frame, uploads are flushed
/// synchronously on the graphics queue for compatibility.
class VulkanUploadManager {
public:
    explicit VulkanUploadManager(std::shared_ptr<zr::RenderContext> context);
    ~VulkanUploadManager();

    VulkanUploadManager(const VulkanUploadManager&) = delete;
    VulkanUploadManager& operator=(const VulkanUploadManager&) = delete;

    bool init();
    void destroy();

    bool has_dedicated_transfer_queue() const;

    void begin_frame(uint32_t slot, VkCommandBuffer frame_cmd_buf);
    void end_frame(uint32_t slot);

    void queue_buffer_upload(const rhi::BufferRef& buffer, const void* data,
                             uint32_t len, uint32_t offset);
    void queue_texture_upload(const rhi::TextureRef& texture, const void* data,
                              uint32_t len, uint8_t base_layer, uint8_t mip_level,
                              bool generate_mipmap);

    void flush_uploads(bool wait);

    bool has_pending() const { return !_pending.empty(); }
    void frame_wait_semaphores(uint32_t slot, std::vector<VkSemaphore>& out) const;

    uint64_t total_records() const { return _total_records; }
    uint64_t transfer_batch_count() const { return _transfer_batch_count; }
    uint64_t graphics_fallback_count() const { return _graphics_fallback_count; }
    uint64_t staging_growth_count() const { return _staging_growth_count; }

private:
    struct StagingRing {
        VkBuffer buffer{VK_NULL_HANDLE};
        VmaAllocation allocation{VK_NULL_HANDLE};
        uint8_t* mapped{nullptr};
        VkDeviceSize capacity{0};
        VkDeviceSize used{0};
    };

    struct PendingUpload {
        enum class Kind { Buffer, Texture };
        Kind kind{Kind::Buffer};
        rhi::BufferRef buffer;
        rhi::TextureRef texture;
        VkBuffer staging_buffer{VK_NULL_HANDLE};
        VkDeviceSize staging_offset{0};
        VkDeviceSize dst_offset{0};
        VkDeviceSize size{0};
        uint8_t base_layer{0};
        uint8_t mip_level{0};
        bool generate_mipmap{false};
        bool transfer_safe{false};
    };

    struct UploadBatch {
        VkCommandBuffer cmd{VK_NULL_HANDLE};
        VkSemaphore semaphore{VK_NULL_HANDLE};
        bool submitted{false};
    };

    struct FrameState {
        StagingRing staging;
        std::vector<UploadBatch> batches;
        uint32_t batches_used{0};
    };

    bool create_staging_ring(VkDeviceSize capacity, StagingRing& out);
    void destroy_staging_ring(StagingRing& ring, bool defer);
    bool copy_to_staging(StagingRing& ring, const void* data, VkDeviceSize size,
                         bool defer_old, VkBuffer& out_buffer,
                         VkDeviceSize& out_offset);

    VkCommandBuffer allocate_command_buffer(VkCommandPool pool);
    UploadBatch& acquire_transfer_batch(uint32_t slot);
    void record_pending(VkCommandBuffer cmd_buf, bool transfer_only);
    bool all_transfer_safe() const;
    void submit_transfer_batch(uint32_t slot, bool wait);
    void submit_sync_graphics();

    static constexpr VkDeviceSize kInitialStagingBytes = 4ull * 1024ull * 1024ull;
    static constexpr VkDeviceSize kStagingAlignment = 16;
    static constexpr uint64_t kSyncUploadSerial = ~0ull;

    std::shared_ptr<zr::RenderContext> _context;
    VkCommandPool _graphics_pool{VK_NULL_HANDLE};
    VkCommandPool _transfer_pool{VK_NULL_HANDLE};
    VkCommandBuffer _sync_cmd{VK_NULL_HANDLE};
    VkFence _sync_fence{VK_NULL_HANDLE};
    VkFence _wait_fence{VK_NULL_HANDLE};

    std::vector<FrameState> _frame_states;
    StagingRing _standalone_staging;
    std::vector<PendingUpload> _pending;

    bool _initialized{false};
    bool _active_frame{false};
    uint32_t _active_slot{0};
    VkCommandBuffer _frame_cmd_buf{VK_NULL_HANDLE};
    uint64_t _frame_serial{0};
    bool _has_dedicated_transfer{false};

    uint64_t _total_records{0};
    uint64_t _transfer_batch_count{0};
    uint64_t _graphics_fallback_count{0};
    uint64_t _staging_growth_count{0};
};

} // namespace vulkan
} // namespace rhi
