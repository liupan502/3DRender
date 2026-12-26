#pragma once

#include <rhi/rhi_definitions.h>
#include <memory>
#include <vector>
#include <string>
#include <glm/glm.hpp>

namespace rhi {
    class Resource {

    };

    enum class ColorFormat : uint8_t {
        None = 0,
        R8G8B8A8_UNORM = 1,
        R8G8B8A8_SRGB = 2,
        R8G8B8A8_SNORM = 3,
        R8G8B8A8_UINT = 4,
        R8G8B8A8_SINT = 5,
        R16G16B16A16_SFLOAT = 6,
        R32G32B32A32_SFLOAT = 7,
        R32G32_SFLOAT = 8,
        R32G32B32_SFLOAT = 9,
        R16G16_SFLOAT = 10,
        B10G11R11_UFLOAT_PACK32 = 11,
        D32_SFLOAT = 12,
        B8G8R8A8_SRGB = 13,
        R8G8B8_UINT = 14,
        R16G16B16A16_UINT
    };

    enum class TextureType : uint8_t {
        Texture2D,
        Texture2DArray,
        Texture3D,
        TextureCube,
        TextureCubeArray
    };

    enum class TextureCreateFlagBit : uint64_t {
        None = 0,
        RenderTargetable                  = 1ull << 0,
        ResolveTargetable                 = 1ull << 1,
        DepthStencilTargetable            = 1ull << 2,
        ShaderResource                    = 1ull << 3,
        CPUWritable                       = 1ull << 4,
        Dynamic                           = 1ull << 5,
        InputAttachmentRead               = 1ull << 6,
        Memoryless                        = 1ull << 7,
        Presentable                       = 1ull << 8,
        CPUReadback                       = 1ull << 9,
        DepthStencilResolveTarget         = 1ull << 10,
        // 该纹理会被当作传输源读取（例如生成 mipmap 时把自己作为 blit 源）。
        // 映射到后端的 VK_IMAGE_USAGE_TRANSFER_SRC_BIT。
        CpuReadable                       = 1ull << 11,
        // Cube / CubeArray textures use face-size width/height instead of the
        // legacy 4x3 cross-image layout. Render-targetable cubemaps should set
        // this flag so dimensions match the render-target attachment size.
        CubeFaceDimensions                = 1ull << 12,
    };
    using TextureCreateFlags = uint64_t;

    inline constexpr TextureCreateFlags operator|(TextureCreateFlagBit lhs, TextureCreateFlagBit rhs) noexcept {
        return static_cast<TextureCreateFlags>(lhs) | static_cast<TextureCreateFlags>(rhs);
    }
    inline constexpr TextureCreateFlags operator|(TextureCreateFlags lhs, TextureCreateFlagBit rhs) noexcept {
        return lhs | static_cast<TextureCreateFlags>(rhs);
    }
    inline constexpr TextureCreateFlags operator|(TextureCreateFlagBit lhs, TextureCreateFlags rhs) noexcept {
        return static_cast<TextureCreateFlags>(lhs) | rhs;
    }
    inline constexpr TextureCreateFlags& operator|=(TextureCreateFlags& lhs, TextureCreateFlagBit rhs) noexcept {
        return lhs = lhs | static_cast<TextureCreateFlags>(rhs);
    }
    inline constexpr TextureCreateFlags operator&(TextureCreateFlags lhs, TextureCreateFlagBit rhs) noexcept {
        return lhs & static_cast<TextureCreateFlags>(rhs);
    }

    struct TextureCreateInfo {
    public:
        uint16_t width = 1;
        uint16_t height = 1;
        uint16_t depth = 1;
        uint16_t mip_num = 1;
        uint16_t layer_num = 1;
        TextureType type = TextureType::Texture2D;
        ColorFormat format = ColorFormat::R8G8B8A8_UNORM;
        TextureCreateFlags flags = 0;
        SampleCount samples = SampleCount::SC_COUNT_1;
    };

    /// Backend-independent resolved texture allocation shape. Cube textures
    /// without CubeFaceDimensions keep the legacy 4x3 cross-image semantics;
    /// with the flag, width/height are already face dimensions.
    struct TextureResolution {
        uint32_t width{1};
        uint32_t height{1};
        uint32_t depth{1};
        uint32_t array_layers{1};
        uint32_t mip_levels{1};
        bool cube{false};
        bool face_dimensions{false};
    };

    TextureResolution resolve_texture_resolution(const TextureCreateInfo& info);

    class Texture : public Resource {
    public:
    protected:
    TextureCreateInfo _create_info;
    };

    /// Descriptor for a subresource view of a texture. Zero counts mean
    /// "all remaining levels/layers"; a layer-count of 1 produces a 2D view
    /// suitable for framebuffer attachments (including cubemap faces).
    struct TextureViewCreateInfo {
        std::shared_ptr<Texture> texture;
        uint32_t base_mip_level = 0;
        uint32_t mip_level_count = 0;
        uint32_t base_array_layer = 0;
        uint32_t array_layer_count = 0;
    };

    class TextureView : public Resource {
    public:
        explicit TextureView(const TextureViewCreateInfo& info) : _ci(info) {}
        virtual ~TextureView() = default;
        const TextureViewCreateInfo& get_create_info() const { return _ci; }
    protected:
        TextureViewCreateInfo _ci;
    };
    using TextureViewRef = std::shared_ptr<TextureView>;

    enum class BufferUsageFlagBit : uint32_t {
        None = 0,
        VertexBuffer = 1u << 1,
        IndexBuffer = 1u << 2,
        UniformBuffer = 1u << 3,
        StorageBuffer = 1u << 4,
        IndirectBuffer = 1u << 5,
        Static = 1u << 6,
        Dynamic = 1u << 7,
        ShaderResource = 1u << 8,
        CopySrc = 1u << 9,
        CopyDst = 1u << 10,
        // Memory placement hints. Static (without host hints) maps to
        // device-local memory, HostVisible/Dynamic/UniformBuffer map to
        // persistently mappable memory, Readback maps to host-readable memory
        // and Staging maps to a mappable transfer-source buffer.
        HostVisible = 1u << 11,
        Readback = 1u << 12,
        Staging = 1u << 13
    };
    using BufferUsageFlags = uint32_t;

    inline constexpr BufferUsageFlags operator|(BufferUsageFlagBit lhs, BufferUsageFlagBit rhs) noexcept {
        return static_cast<BufferUsageFlags>(lhs) | static_cast<BufferUsageFlags>(rhs);
    }
    inline constexpr BufferUsageFlags operator|(BufferUsageFlags lhs, BufferUsageFlagBit rhs) noexcept {
        return lhs | static_cast<BufferUsageFlags>(rhs);
    }
    inline constexpr BufferUsageFlags operator|(BufferUsageFlagBit lhs, BufferUsageFlags rhs) noexcept {
        return static_cast<BufferUsageFlags>(lhs) | rhs;
    }
    inline constexpr BufferUsageFlags& operator|=(BufferUsageFlags& lhs, BufferUsageFlagBit rhs) noexcept {
        return lhs = lhs | static_cast<BufferUsageFlags>(rhs);
    }
    inline constexpr BufferUsageFlags operator&(BufferUsageFlags lhs, BufferUsageFlagBit rhs) noexcept {
        return lhs & static_cast<BufferUsageFlags>(rhs);
    }

    struct BufferCreateInfo {
    public:
       uint32_t size = 0; 
       uint32_t stride = 0;
       BufferUsageFlags usage = 0;   
    };


    class Buffer : public Resource {
    public:
    protected:
        BufferCreateInfo _create_info;
    };

    struct SampleStateCreateInfo {
        SamplerFilterType min_filter_type = SamplerFilterType::SF_LINEAR;
        SamplerFilterType mag_filter_type = SamplerFilterType::SF_LINEAR;
        SamplerMipmapMode mipmap_mode = SamplerMipmapMode::SMM_NEAREST;
        SamplerAddressMode address_u = SamplerAddressMode::SAM_REPEAT;
        SamplerAddressMode address_v = SamplerAddressMode::SAM_REPEAT;
        SamplerAddressMode address_w = SamplerAddressMode::SAM_REPEAT;
        float mip_bias = 0;
        uint32_t max_anisotropy = 0;
        float min_mip_level = 0;
        float max_mip_level = 1000.0;
        uint32_t border_color = 0;
        SamplerCompareFunction scf = SamplerCompareFunction::SCF_NEVER;
    };

    class SampleState : public Resource {

    };

    struct ShaderModuleCreateInfo {
        ShaderModuleType type = ShaderModuleType::SMT_NONE;
        uint8_t* content = nullptr;
        uint32_t len = 0;
        bool is_bin = true;
    };

    class ShaderModule : public Resource {
        public:
        ShaderModule(const ShaderModuleCreateInfo& info) : _ci(info) {};
        protected:
        ShaderModuleCreateInfo _ci;
    };

    enum class VertexAttribute : uint8_t {
        None = 0,
        Position = 1,
        UV = 2,
        Normal = 3,
        Color = 4,
        Tangent = 5,
        Bitangent = 6,
        Joint8 = 7,
        Joint16 = 8,
        Weight = 9,
        UV2 = 10,
    };

    ColorFormat get_vertex_attribute_format(VertexAttribute attribute);

    struct VertexBuffer {
        std::shared_ptr<Buffer> buffer;
        VertexAttribute attribute = VertexAttribute::None;
        uint32_t binding = 0;
        uint32_t location = 0;
        uint32_t offset = 0;
        uint32_t stride = 0;
        ColorFormat format = ColorFormat::None;
    };

    struct VertexAttributeDesc {
        uint32_t location = 0;
        uint32_t binding = 0;
        ColorFormat format = ColorFormat::R32G32B32_SFLOAT;
        uint32_t offset = 0;
    };

    struct VertexBindingDesc {
        uint32_t binding = 0;
        uint32_t stride = 0;
        VertexInputRate input_rate = VertexInputRate::VIR_VERTEX;
    };

    struct ColorBlendAttachmentState {
        bool blend_enable = false;
        BlendFactor src_color_factor = BlendFactor::BF_SRC_ALPHA;
        BlendFactor dst_color_factor = BlendFactor::BF_ONE_MINUS_SRC_ALPHA;
        BlendOp color_blend_op = BlendOp::BO_ADD;
        BlendFactor src_alpha_factor = BlendFactor::BF_ZERO;
        BlendFactor dst_alpha_factor = BlendFactor::BF_ONE;
        BlendOp alpha_blend_op = BlendOp::BO_ADD;
        uint8_t color_write_mask = 0xF;
    };

    struct Viewport {
        int32_t left = 0;
        int32_t top = 0;
        uint32_t width = 0;
        uint32_t height = 0;
    };

    struct Extent2D {
        uint32_t width = 0;
        uint32_t height = 0;
    };

    struct PushConstantRange {
        ShaderStageType stage = ShaderStageType::SST_NONE;
        uint32_t offset = 0;
        uint32_t size = 0;

        bool operator==(const PushConstantRange& rhs) const {
            return stage == rhs.stage && offset == rhs.offset && size == rhs.size;
        }
    };

    class DescriptorSet;
    class DescriptorSetLayout;

    struct GraphicsPipelineCreateInfo {
        std::shared_ptr<ShaderModule> vertex_shader = nullptr;
        std::shared_ptr<ShaderModule> fragment_shader = nullptr;

        std::vector<VertexBindingDesc> vertex_bindings;
        std::vector<VertexAttributeDesc> vertex_attributes;

        PrimitiveTopology topology = PrimitiveTopology::PT_TRIANGLE_LIST;
        bool primitive_restart_enable = false;

        PolygonMode polygon_mode = PolygonMode::PM_FILL;
        CullMode cull_mode = CullMode::CM_BACK;
        FrontFace front_face = FrontFace::FF_COUNTER_CLOCKWISE;
        bool depth_clamp_enable = false;
        float line_width = 1.0f;

        SampleCount sample_count = SampleCount::SC_COUNT_1;

        bool depth_test_enable = true;
        bool depth_write_enable = true;
        CompareOp depth_compare_op = CompareOp::CO_LESS;

        // Depth bias rasterization state (defaults off, leaving material and
        // existing engine pipelines unchanged).
        bool depth_bias_enable = false;
        float depth_bias_constant_factor = 0.0f;
        float depth_bias_slope_scale = 0.0f;
        float depth_bias_clamp = 0.0f;

        std::vector<ColorBlendAttachmentState> color_blend_attachments;

        Viewport viewport;

        uint32_t subpass = 0;

        std::vector<PushConstantRange> push_constant_ranges;
        std::string vertex_entry_point{"main"};
        std::string fragment_entry_point{"main"};

        std::shared_ptr<DescriptorSetLayout> descriptor_set_layout;
    };

    class GraphicsPipeline : public Resource {
    public:
        GraphicsPipeline(const GraphicsPipelineCreateInfo& info) : _ci(info) {};
        virtual ~GraphicsPipeline() = default;
    protected:
        GraphicsPipelineCreateInfo _ci;
    };

    enum class TextureLayout : uint8_t {
        Undefined = 0,
        ColorAttachment,
        DepthStencilAttachment,
        ShaderReadOnly,
        TransferDst,
        TransferSrc,
        Present
    };

    struct AttachmentInfo {
        public:
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t depth = 1;        
        rhi::ColorFormat fmt = ColorFormat::None;
        rhi::TextureType type = TextureType::Texture2D;
        rhi::SampleCount samples = SampleCount::SC_COUNT_1;
        rhi::AttachmentLoadOp load_op = AttachmentLoadOp::ALO_CLEAR;
        rhi::AttachmentStoreOp store_op = AttachmentStoreOp::ASO_STORE;
        uint16_t level = 0;
        uint16_t layer = 0;
        uint16_t mip_num = 1;
        uint16_t layer_num = 1;    

        rhi::TextureCreateFlags img_usage = static_cast<uint64_t>(TextureCreateFlagBit::ShaderResource);
        glm::vec4 color_clear_val = glm::vec4(0.0f);
        float depth_clear_val = 1.0f;
        uint32_t stencil_clear_val = 0;
        std::string img_name;
        // 对应的image是否在不同的frame buffer 中复用，如果复用则不同的frame buffer 中的image view 指向
        // 相同的image，反之则image 与image view一一对应
        bool is_reused = true;
        rhi::TextureLayout initial_layout = rhi::TextureLayout::Undefined;
        rhi::TextureLayout final_layout = rhi::TextureLayout::Undefined;
        // Optional explicit subresource view used by render target
        // attachments. When null the backend derives a layer/face view from
        // `layer` and `level`.
        TextureViewRef view;
    };

    using Attachment = std::pair<AttachmentInfo, std::shared_ptr<Texture>>;
    struct RenderTargetCreateInfo {
        std::vector<Attachment> color_attachments;
        Attachment depth_attachment;
        Attachment stencil_attachment;
        // 与 color_attachments 一一对应；没有 resolve 的槽位 fmt == None
        std::vector<Attachment> resolve_attachments;
        bool is_swapchain = false;
    };

    class RenderTarget : public Resource {
    public:
        RenderTarget(const RenderTargetCreateInfo& info) : _ci(info) {};
        virtual ~RenderTarget() = default;

        SampleCount get_sample_count() const {
            if (!_ci.color_attachments.empty())
                return _ci.color_attachments[0].first.samples;
            return _ci.depth_attachment.first.samples;
        }

        uint32_t get_color_attachment_count() const {
            return static_cast<uint32_t>(_ci.color_attachments.size());
        }

        const RenderTargetCreateInfo& get_create_info() const {
            return _ci;
        }

        Extent2D get_extent() const {
            if (!_ci.color_attachments.empty()) {
                return Extent2D{_ci.color_attachments[0].first.width,
                                _ci.color_attachments[0].first.height};
            }
            if (_ci.depth_attachment.first.fmt != ColorFormat::None) {
                return Extent2D{_ci.depth_attachment.first.width,
                                _ci.depth_attachment.first.height};
            }
            return Extent2D{};
        }

    protected:
        RenderTargetCreateInfo _ci;
    };


    struct RenderTargetClearInfo{
        glm::vec4 color;
        double depth;
        uint32_t stencil;
    };

    struct RenderPassParams {
        Viewport vp;
        RenderTargetClearInfo ci;
    };

    enum class IndexFormat : uint8_t {
        UINT16 = 0,
        UINT32 = 1,
    };

    struct RenderPrimitive {
        std::vector<VertexBuffer> vtx_bufs;
        std::shared_ptr<Buffer> idx_buf;
        std::shared_ptr<DescriptorSet> desc_set;
        IndexFormat index_format = IndexFormat::UINT16;

        // Optional per-draw push constants, uploaded after binding the
        // pipeline and before recording the draw.
        const void* push_constant_data = nullptr;
        uint32_t push_constant_size = 0;
        uint32_t push_constant_offset = 0;
        ShaderStageType push_constant_stages = ShaderStageType::SST_NONE;
    };

    struct DescriptorBindingInfo {
            uint32_t binding_idx;
            ShaderStageType shader_stage;
            DescriptorType desc_type;
            uint32_t desc_count;
    };

    struct DescriptorSetLayoutCreateInfo {
        std::vector<DescriptorBindingInfo> binding_infos;
    };

    class DescriptorSetLayout : public Resource {
        public:
        DescriptorSetLayout(const DescriptorSetLayoutCreateInfo& ci) : _ci(ci) {};

        protected:
        DescriptorSetLayoutCreateInfo _ci;
    };

    class DescriptorSet : public Resource {
        public:
        DescriptorSet(std::shared_ptr<DescriptorSetLayout> layout) {};
    };
};