#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <rhi/rhi.h>
#include <core/descriptor.h>
#include <core/pipeline.h>
#include <core/pipeline_key.h>

namespace zr {
namespace platform {
class VirtualFileSystem;
}
namespace core {

/// Small helper used by the RHI to load/save persistent pipeline cache blobs.
struct PipelineBlob {
    static bool load(const std::string& path, std::vector<uint8_t>& out,
                     std::string* error = nullptr);
    static bool save(const std::string& path, const uint8_t* data, size_t size,
                     std::string* error = nullptr);
};

struct PipelineCacheStats {
    uint64_t hits{0};
    uint64_t misses{0};
    uint64_t descriptor_layout_hits{0};
    uint64_t descriptor_layout_misses{0};
};

/// Engine-level pipeline cache. Owns the canonical PipelineKey -> Pipeline map
/// and deduplicates descriptor layouts across passes. Persistent Vulkan
/// pipeline cache blobs are handled by the RHI boundary.
class PipelineCache {
public:
    using Factory = std::function<std::shared_ptr<Pipeline>(const PipelineKey&)>;

    explicit PipelineCache(rhi::RHI* rhi = nullptr,
                           platform::VirtualFileSystem* vfs = nullptr);
    ~PipelineCache() = default;

    PipelineCache(const PipelineCache&) = delete;
    PipelineCache& operator=(const PipelineCache&) = delete;

    std::shared_ptr<Pipeline> get_or_create(const PipelineKey& key,
                                            const Factory& factory);
    bool contains(const PipelineKey& key) const;
    size_t size() const { return _pipelines.size(); }
    const PipelineCacheStats& stats() const { return _stats; }
    void clear();

    std::shared_ptr<DescriptorLayout> get_or_create_descriptor_layout(
        const DescriptorLayoutDesc& desc);
    size_t descriptor_layout_count() const { return _descriptor_layouts.size(); }

    rhi::RHI* rhi() const { return _rhi; }
    void set_vfs(platform::VirtualFileSystem* vfs) { _vfs = vfs; }
    platform::VirtualFileSystem* vfs() const { return _vfs; }

    /// Build or fetch a material pipeline. Converts the legacy PipelineFeature
    /// input into an explicit PipelineKey using reflected package metadata.
    std::shared_ptr<Pipeline> get_or_create_material_pipeline(
        const PipelineFeature& feature,
        const rhi::RenderTargetCreateInfo* render_target);

    /// Explicit description used by fullscreen/quad style passes.
    struct EnginePipelineDesc {
        std::string shader_key;
        std::string vertex_spv_path;
        std::string fragment_spv_path;
        DescriptorLayoutDesc descriptor_layout;
        std::vector<rhi::PushConstantRange> push_constant_ranges;
        std::vector<PipelineVertexBinding> vertex_bindings;
        std::vector<PipelineVertexAttribute> vertex_attributes;
        bool depth_test_enable{false};
        bool depth_write_enable{false};
        rhi::CompareOp depth_compare_op{rhi::CompareOp::CO_LESS};
        rhi::CullMode cull_mode{rhi::CullMode::CM_NONE};
        rhi::FrontFace front_face{rhi::FrontFace::FF_COUNTER_CLOCKWISE};
        bool blend_enable{false};
        bool depth_bias_enable{false};
        float depth_bias_constant_factor{0.0f};
        float depth_bias_slope_scale{0.0f};
        float depth_bias_clamp{0.0f};
    };

    std::shared_ptr<Pipeline> get_or_create_engine_pipeline(
        const EnginePipelineDesc& desc,
        rhi::SampleCount sample_count,
        const rhi::RenderTargetCreateInfo* render_target);

private:
    rhi::RHI* _rhi{nullptr};
    platform::VirtualFileSystem* _vfs{nullptr};
    std::unordered_map<PipelineKey, std::shared_ptr<Pipeline>, PipelineKeyHash> _pipelines;
    std::unordered_map<uint64_t, std::shared_ptr<DescriptorLayout>> _descriptor_layouts;
    PipelineCacheStats _stats;
};

/// Render target attachment state extracted from an RHI render target.
struct PipelineRenderTargetState {
    std::vector<rhi::ColorFormat> color_formats;
    rhi::ColorFormat depth_format{rhi::ColorFormat::None};
    bool has_depth_attachment{false};
    uint32_t color_attachment_count{0};
};

PipelineRenderTargetState extract_render_target_state(
    const rhi::RenderTargetCreateInfo* render_target);

}  // namespace core
}  // namespace zr
