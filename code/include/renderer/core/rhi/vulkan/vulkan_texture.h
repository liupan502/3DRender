#pragma once
#include "rhi/rhi_resource.h"
#include <render_context.h>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <memory>

namespace rhi {
namespace vulkan {

class VulkanTexture : public rhi::Texture {
public:
    VulkanTexture(std::shared_ptr<zr::RenderContext> context,
                  const TextureCreateInfo& create_info);

    VulkanTexture(std::shared_ptr<zr::RenderContext> context,
                  const TextureCreateInfo& create_info,
                  VkImage existing_image);

    virtual ~VulkanTexture() ;

    VulkanTexture(const VulkanTexture&) = delete;
    VulkanTexture& operator=(const VulkanTexture&) = delete;

    // Accessors
    inline VkImage get_image() const { return _vk_image; }
    inline VkImageView get_image_view() const { return _vk_image_view; }
    inline VkFormat get_vk_format() const { return _vk_format; }
    inline VkExtent3D get_extent() const { return _extent; }
    inline VkImageUsageFlags get_vk_usage() const { return _vk_usage; }
    inline VkSampleCountFlagBits get_sample_count() const { return _sample_count; }
    inline VkImageSubresource get_subresource() const { return _subresource; }
    inline uint32_t get_array_layer_count() const { return _array_layer_count; }
    inline uint16_t get_mip_num() const { return _create_info.mip_num; }
    inline TextureType get_texture_type() const { return _create_info.type; }

    /// Create a view for an explicit subresource range. A single-layer range
    /// yields a 2D view (required for framebuffer attachments such as
    /// cubemap faces); full cube/cube-array ranges yield cube view types.
    VkImageView create_image_view_range(uint32_t base_mip_level,
                                        uint32_t mip_level_count,
                                        uint32_t base_array_layer,
                                        uint32_t array_layer_count) const;

    void set_layout(VkCommandBuffer cmd_buf,
                    VkImageLayout old_layout, VkImageLayout new_layout,
                    VkPipelineStageFlags src_stages, VkPipelineStageFlags dst_stages);

    /// Record the transfer commands for one staged subresource upload into
    /// `cmd_buf`. When `transfer_only_queue` is true the final layout barrier
    /// targets the transfer pipe rather than fragment shader stages.
    void record_upload(VkCommandBuffer cmd_buf, VkBuffer staging_buffer,
                       VkDeviceSize staging_offset, uint8_t base_layer,
                       uint8_t mip_level, bool generated_mip_map,
                       bool transfer_only_queue);

    void transition_image_layout(VkFormat fmt,
                                 VkImageLayout old_layout, VkImageLayout new_layout,
                                 uint8_t base_mip_level = 0, uint8_t mip_level_count = 1);

    inline uint64_t get_last_upload_serial() const { return _last_upload_serial; }
    inline void set_last_upload_serial(uint64_t serial) { _last_upload_serial = serial; }

private:
    void create_image();
    void create_image_view();
    VkFormat color_format_to_vk(ColorFormat fmt) const;
    VkImageType texture_type_to_vk_image_type(TextureType type) const;
    VkImageViewType texture_type_to_vk_image_view_type(TextureType type) const;
    VkImageUsageFlags texture_flags_to_vk_usage(TextureCreateFlags flags) const;
    VkImageLayout get_final_layout() const;

    void transition_image_layout_internal(VkFormat fmt,
                                          VkImageLayout old_layout, VkImageLayout new_layout,
                                          VkCommandBuffer cmd_buf,
                                          uint16_t base_mip_level, uint16_t mip_level_count,
                                          uint8_t base_layer, uint16_t layer_count,
                                          bool transfer_only_queue = false);

    void copy_buffer_to_image(VkBuffer buf, VkCommandBuffer cmd_buf,
                              std::vector<VkBufferImageCopy> regions);

    VkBufferImageCopy create_buffer_image_copy(uint8_t mip_level, uint8_t base_layer,
                                               VkDeviceSize buffer_offset = 0) const;

private:
    std::shared_ptr<zr::RenderContext> _context;
    VkImage _vk_image{VK_NULL_HANDLE};
    VkImageView _vk_image_view{VK_NULL_HANDLE};
    VmaAllocation _vma_alloc{VK_NULL_HANDLE};
    bool _owns_image{true};

    VkExtent3D _extent{};
    VkFormat _vk_format{};
    VkImageUsageFlags _vk_usage{};
    VkSampleCountFlagBits _sample_count{VK_SAMPLE_COUNT_1_BIT};
    VkImageTiling _tiling{VK_IMAGE_TILING_OPTIMAL};
    VkImageSubresource _subresource{};
    uint32_t _array_layer_count{1};
    VkImageType _img_type{VK_IMAGE_TYPE_2D};
    uint64_t _last_upload_serial{0};
};

class VulkanTextureView : public rhi::TextureView {
public:
    VulkanTextureView(std::shared_ptr<zr::RenderContext> context,
                      const rhi::TextureViewCreateInfo& create_info);
    ~VulkanTextureView() override;

    VulkanTextureView(const VulkanTextureView&) = delete;
    VulkanTextureView& operator=(const VulkanTextureView&) = delete;

    inline VkImageView get_image_view() const { return _vk_image_view; }
    inline VkExtent3D get_extent() const { return _extent; }
    inline uint32_t get_base_mip_level() const { return _base_mip_level; }
    inline uint32_t get_mip_level_count() const { return _mip_level_count; }
    inline uint32_t get_base_array_layer() const { return _base_array_layer; }
    inline uint32_t get_array_layer_count() const { return _array_layer_count; }

private:
    std::shared_ptr<zr::RenderContext> _context;
    VkImageView _vk_image_view{VK_NULL_HANDLE};
    bool _owns_view{true};
    VkExtent3D _extent{};
    uint32_t _base_mip_level{0};
    uint32_t _mip_level_count{1};
    uint32_t _base_array_layer{0};
    uint32_t _array_layer_count{1};
};

class VulkanSampleState : public rhi::SampleState {
public:
    VulkanSampleState(std::shared_ptr<zr::RenderContext> context,
                      const SampleStateCreateInfo& create_info);

    ~VulkanSampleState();

    VulkanSampleState(const VulkanSampleState&) = delete;
    VulkanSampleState& operator=(const VulkanSampleState&) = delete;

    inline VkSampler get_vk_sampler() const { return _vk_sampler; }

private:
    static VkFilter filter_type_to_vk(SamplerFilterType type);
    static VkSamplerMipmapMode mipmap_mode_to_vk(SamplerMipmapMode mode);
    static VkSamplerAddressMode address_mode_to_vk(SamplerAddressMode mode);
    static VkCompareOp compare_function_to_vk(SamplerCompareFunction scf);

private:
    std::shared_ptr<zr::RenderContext> _context;
    VkSampler _vk_sampler{VK_NULL_HANDLE};
};

} // namespace vulkan
} // namespace rhi
