#include <core/pipeline_cache.h>

#include <core/material_package.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <utils/file_helper.h>
#include <platform/virtual_file_system.h>
#include <utils/log.h>
#include <utils/shader_generator.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace zr {
namespace core {

namespace {

rhi::CullMode to_rhi_cull_mode(uint32_t cull_mode) {
    switch (cull_mode) {
        case 0:  return rhi::CullMode::CM_NONE;
        case 1:  return rhi::CullMode::CM_FRONT;
        case 2:  return rhi::CullMode::CM_BACK;
        case 3:  return rhi::CullMode::CM_FRONT_AND_BACK;
        default: return rhi::CullMode::CM_BACK;
    }
}

rhi::GraphicsPipelineCreateInfo make_rhi_pipeline_info(
        const PipelineKey& key,
        std::shared_ptr<DescriptorLayout> layout) {
    rhi::GraphicsPipelineCreateInfo ci{};
    ci.vertex_bindings.reserve(key.vertex_bindings.size());
    for (const auto& binding : key.vertex_bindings) {
        rhi::VertexBindingDesc desc{};
        desc.binding = binding.binding;
        desc.stride = binding.stride;
        desc.input_rate = binding.input_rate;
        ci.vertex_bindings.emplace_back(desc);
    }
    ci.vertex_attributes.reserve(key.vertex_attributes.size());
    for (const auto& attribute : key.vertex_attributes) {
        rhi::VertexAttributeDesc desc{};
        desc.location = attribute.location;
        desc.binding = attribute.binding;
        desc.offset = attribute.offset;
        desc.format = attribute.format;
        ci.vertex_attributes.emplace_back(desc);
    }
    ci.topology = key.topology;
    ci.primitive_restart_enable = key.primitive_restart_enable;
    ci.polygon_mode = key.polygon_mode;
    ci.cull_mode = key.cull_mode;
    ci.front_face = key.front_face;
    ci.depth_clamp_enable = key.depth_clamp_enable;
    ci.line_width = key.line_width;
    ci.sample_count = key.sample_count;
    ci.depth_test_enable = key.depth_test_enable;
    ci.depth_write_enable = key.depth_write_enable;
    ci.depth_compare_op = key.depth_compare_op;
    ci.depth_bias_enable = key.depth_bias_enable;
    ci.depth_bias_constant_factor = key.depth_bias_constant_factor;
    ci.depth_bias_slope_scale = key.depth_bias_slope_scale;
    ci.depth_bias_clamp = key.depth_bias_clamp;
    ci.color_blend_attachments = key.color_blend_attachments;
    ci.viewport = {0, 0, 0, 0};
    ci.subpass = key.subpass;
    ci.push_constant_ranges = key.push_constant_ranges;
    ci.vertex_entry_point = key.vertex_entry_point;
    ci.fragment_entry_point = key.fragment_entry_point;
    ci.descriptor_set_layout = layout ? layout->get_rhi_layout() : nullptr;
    return ci;
}

bool build_material_layout_desc(
        const MaterialShaderVariantView& variant,
        const sg::MaterialShaderDesc& shader_desc,
        DescriptorLayoutDesc& layout_desc,
        std::string* error) {
    layout_desc = DescriptorLayoutDesc{};
    if (variant.bindings) {
        layout_desc.bindings.reserve(variant.bindings->size() +
                                     shader_desc.textures.size());
        for (const auto& info : *variant.bindings) {
            DescriptorBindingDesc binding;
            binding.name = info.name;
            binding.set = info.set;
            binding.binding = info.binding;
            binding.type = static_cast<rhi::DescriptorType>(info.descriptor_type);
            binding.count = info.descriptor_count;
            binding.stage = static_cast<rhi::ShaderStageType>(info.stage_flags);
            layout_desc.bindings.emplace_back(std::move(binding));
        }
    }
    // Validate custom .mat texture slots against the engine-reserved range and
    // the variant's reflected bindings before adding any extra layout entries.
    std::vector<MaterialTextureBindingRef> texture_refs;
    texture_refs.reserve(shader_desc.textures.size());
    for (const auto& texture : shader_desc.textures) {
        texture_refs.push_back(
            MaterialTextureBindingRef{texture.name, texture.binding});
    }
    const std::vector<ShaderBindingInfo> empty_bindings;
    const std::vector<ShaderBindingInfo>& reflected =
        variant.bindings ? *variant.bindings : empty_bindings;
    if (!validate_custom_texture_bindings(reflected, texture_refs, error)) {
        return false;
    }
    // Custom material textures declared by the .mat asset may not be present in
    // the shader source; preserve the legacy layout behaviour by adding them.
    for (const auto& texture : shader_desc.textures) {
        bool exists = false;
        for (const auto& binding : layout_desc.bindings) {
            if (binding.set == 0 && binding.binding == texture.binding) {
                exists = true;
                break;
            }
        }
        if (exists) {
            continue;
        }
        DescriptorBindingDesc binding;
        binding.name = texture.name.empty()
            ? ("custom_texture_" + std::to_string(texture.binding))
            : texture.name;
        binding.set = 0;
        binding.binding = texture.binding;
        binding.type = rhi::DescriptorType::DT_SAMPLER_2D;
        binding.count = 1;
        binding.stage = rhi::ShaderStageType::SST_FRAGMENT;
        layout_desc.bindings.emplace_back(std::move(binding));
    }
    layout_desc.canonicalize();
    return true;
}

}  // namespace

PipelineRenderTargetState extract_render_target_state(
        const rhi::RenderTargetCreateInfo* render_target) {
    PipelineRenderTargetState state;
    if (!render_target) {
        return state;
    }
    state.color_formats.reserve(render_target->color_attachments.size());
    for (const auto& attachment : render_target->color_attachments) {
        state.color_formats.push_back(attachment.first.fmt);
    }
    state.color_attachment_count =
        static_cast<uint32_t>(render_target->color_attachments.size());
    if (render_target->depth_attachment.first.fmt != rhi::ColorFormat::None) {
        state.depth_format = render_target->depth_attachment.first.fmt;
        state.has_depth_attachment = true;
    }
    return state;
}

bool PipelineBlob::load(const std::string& path, std::vector<uint8_t>& out,
                        std::string* error) {
    out.clear();
    if (path.empty()) {
        if (error) *error = "empty pipeline cache path";
        return false;
    }
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        if (error) *error = "pipeline cache file not found: " + path;
        return false;
    }
    const std::streamoff length = input.tellg();
    if (length <= 0) {
        if (error) *error = "pipeline cache file is empty: " + path;
        return false;
    }
    input.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(length));
    if (!input.read(reinterpret_cast<char*>(out.data()), length)) {
        out.clear();
        if (error) *error = "failed to read pipeline cache file: " + path;
        return false;
    }
    return true;
}

bool PipelineBlob::save(const std::string& path, const uint8_t* data,
                        size_t size, std::string* error) {
    if (path.empty()) {
        if (error) *error = "empty pipeline cache path";
        return false;
    }
    if (!data || size == 0) {
        if (error) *error = "empty pipeline cache data";
        return false;
    }
    std::error_code ec;
    const std::filesystem::path file_path(path);
    if (file_path.has_parent_path()) {
        std::filesystem::create_directories(file_path.parent_path(), ec);
        if (ec) {
            if (error) *error = "failed to create pipeline cache directory: " + path;
            return false;
        }
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error) *error = "cannot open pipeline cache file for writing: " + path;
        return false;
    }
    output.write(reinterpret_cast<const char*>(data),
                 static_cast<std::streamsize>(size));
    if (!output) {
        if (error) *error = "failed to write pipeline cache file: " + path;
        return false;
    }
    return true;
}

PipelineCache::PipelineCache(rhi::RHI* rhi, platform::VirtualFileSystem* vfs)
    : _rhi(rhi), _vfs(vfs) {}

std::shared_ptr<Pipeline> PipelineCache::get_or_create(
        const PipelineKey& key, const Factory& factory) {
    auto it = _pipelines.find(key);
    if (it != _pipelines.end()) {
        ++_stats.hits;
        return it->second;
    }
    ++_stats.misses;
    std::shared_ptr<Pipeline> pipeline = factory ? factory(key) : nullptr;
    if (!pipeline) {
        return nullptr;
    }
    _pipelines.emplace(key, pipeline);
    return pipeline;
}

bool PipelineCache::contains(const PipelineKey& key) const {
    return _pipelines.find(key) != _pipelines.end();
}

void PipelineCache::clear() {
    _pipelines.clear();
    _descriptor_layouts.clear();
    _stats = PipelineCacheStats{};
}

std::shared_ptr<DescriptorLayout> PipelineCache::get_or_create_descriptor_layout(
        const DescriptorLayoutDesc& desc) {
    DescriptorLayoutDesc canonical = desc;
    canonical.canonicalize();
    const uint64_t id = canonical.id();
    auto it = _descriptor_layouts.find(id);
    if (it != _descriptor_layouts.end()) {
        ++_stats.descriptor_layout_hits;
        return it->second;
    }
    ++_stats.descriptor_layout_misses;
    if (!_rhi) {
        return nullptr;
    }
    auto layout = std::make_shared<DescriptorLayout>(*_rhi, canonical);
    _descriptor_layouts.emplace(id, layout);
    return layout;
}

std::shared_ptr<Pipeline> PipelineCache::get_or_create_material_pipeline(
        const PipelineFeature& feature,
        const rhi::RenderTargetCreateInfo* render_target) {
    if (!_rhi) {
        return nullptr;
    }
    const sg::MaterialShaderDesc& shader_desc = feature.get_custom_shader_desc();
    const std::string variant_key =
        zr::utils::ShaderGenerator::compute_variant_key(feature);
    std::string package_error;
    std::shared_ptr<const MaterialPackage> package;
    if (_vfs) {
        package = _vfs->material_package_cache().load(*_vfs, shader_desc.shader_package,
                                                      &package_error);
    } else {
        package = MaterialPackage::load(shader_desc.shader_package, &package_error);
    }
    if (!package) {
        LOGE("material package load failed: %s", package_error.c_str());
        return nullptr;
    }
    const MaterialShaderEntry* shader_entry =
        package->get_shader(shader_desc.shader_key);
    MaterialShaderVariantView variant;
    if (!shader_entry ||
        shader_entry->lit() != shader_desc.lit ||
        !shader_entry->get_variant(variant_key, variant) ||
        !variant.vert || variant.vert_size == 0 ||
        !variant.frag || variant.frag_size == 0) {
        LOGD("material shader variant not found: %s#%s (%s)",
             shader_desc.shader_package.c_str(),
             shader_desc.shader_key.c_str(), variant_key.c_str());
        return nullptr;
    }

    DescriptorLayoutDesc layout_desc;
    std::string layout_error;
    if (!build_material_layout_desc(variant, shader_desc, layout_desc,
                                    &layout_error)) {
        LOGE("material binding conflict for %s#%s: %s",
             shader_desc.shader_package.c_str(),
             shader_desc.shader_key.c_str(), layout_error.c_str());
        return nullptr;
    }
    auto ability = feature.get_material_ability();

    PipelineKey key;
    key.shader_package = shader_desc.shader_package;
    key.shader_key = shader_desc.shader_key;
    key.variant_key = variant_key;
    key.vertex_entry_point = shader_entry->has_vertex_stage()
        ? shader_entry->vertex_entry_point() : "main";
    key.fragment_entry_point = shader_entry->has_fragment_stage()
        ? shader_entry->fragment_entry_point() : "main";
    key.descriptor_layout_id = layout_desc.id();

    auto attrs = feature.get_attrs();
    for (uint32_t i = 0; i < attrs.size(); ++i) {
        if (attrs[i].empty()) {
            continue;
        }
        PipelineVertexBinding binding;
        binding.binding = i;
        binding.stride = attrs[i][0].stride;
        binding.input_rate = rhi::VertexInputRate::VIR_VERTEX;
        key.vertex_bindings.emplace_back(binding);
        for (const auto& attr : attrs[i]) {
            PipelineVertexAttribute attribute;
            attribute.location = attr.location;
            attribute.binding = i;
            attribute.offset = attr.offset;
            attribute.format = rhi::get_vertex_attribute_format(attr.type);
            key.vertex_attributes.emplace_back(attribute);
        }
    }

    key.topology = rhi::PrimitiveTopology::PT_TRIANGLE_LIST;
    key.primitive_restart_enable = false;
    key.polygon_mode = rhi::PolygonMode::PM_FILL;
    key.cull_mode = to_rhi_cull_mode(ability.cull_mode);
    key.front_face = rhi::FrontFace::FF_COUNTER_CLOCKWISE;
    key.depth_clamp_enable = false;
    key.line_width = 1.0f;
    key.sample_count = feature.get_sample_count();
    key.depth_test_enable = ability.enable_depth;
    key.depth_write_enable = ability.enable_depth_write;
    key.depth_compare_op = rhi::CompareOp::CO_LESS;

    const bool blend_enable =
        ability.enable_transparent ? true : (ability.enable_blend != 0);
    for (uint32_t i = 0; i < feature.get_color_attachment_count(); ++i) {
        rhi::ColorBlendAttachmentState state{};
        state.blend_enable = blend_enable;
        state.src_color_factor = rhi::BlendFactor::BF_SRC_ALPHA;
        state.dst_color_factor = rhi::BlendFactor::BF_ONE_MINUS_SRC_ALPHA;
        state.color_blend_op = rhi::BlendOp::BO_ADD;
        state.src_alpha_factor = rhi::BlendFactor::BF_ZERO;
        state.dst_alpha_factor = rhi::BlendFactor::BF_ONE;
        state.alpha_blend_op = rhi::BlendOp::BO_ADD;
        state.color_write_mask = 0xF;
        key.color_blend_attachments.emplace_back(state);
    }

    const PipelineRenderTargetState rt_state =
        extract_render_target_state(render_target);
    key.color_formats = rt_state.color_formats;
    key.depth_format = rt_state.depth_format;
    key.has_depth_attachment = rt_state.has_depth_attachment;

    if (variant.push_constants) {
        key.push_constant_ranges.reserve(variant.push_constants->size());
        for (const auto& info : *variant.push_constants) {
            rhi::PushConstantRange range;
            range.stage = static_cast<rhi::ShaderStageType>(info.stage_flags);
            range.offset = info.offset;
            range.size = info.size;
            key.push_constant_ranges.emplace_back(range);
        }
    }

    return get_or_create(key, [&](const PipelineKey& resolved_key) {
        auto layout = get_or_create_descriptor_layout(layout_desc);
        if (!layout) {
            return std::shared_ptr<Pipeline>();
        }
        rhi::GraphicsPipelineCreateInfo ci =
            make_rhi_pipeline_info(resolved_key, layout);
        {
            rhi::ShaderModuleCreateInfo shader_ci{};
            shader_ci.type = rhi::ShaderModuleType::SMT_VERTEX;
            shader_ci.content = const_cast<uint8_t*>(variant.vert);
            shader_ci.len = variant.vert_size;
            shader_ci.is_bin = true;
            ci.vertex_shader = _rhi->create_shader_module(shader_ci);
        }
        {
            rhi::ShaderModuleCreateInfo shader_ci{};
            shader_ci.type = rhi::ShaderModuleType::SMT_FRAGMENT;
            shader_ci.content = const_cast<uint8_t*>(variant.frag);
            shader_ci.len = variant.frag_size;
            shader_ci.is_bin = true;
            ci.fragment_shader = _rhi->create_shader_module(shader_ci);
        }
        return std::make_shared<Pipeline>(*_rhi, resolved_key, layout,
                                          std::move(ci));
    });
}

std::shared_ptr<Pipeline> PipelineCache::get_or_create_engine_pipeline(
        const EnginePipelineDesc& desc,
        rhi::SampleCount sample_count,
        const rhi::RenderTargetCreateInfo* render_target) {
    if (!_rhi) {
        return nullptr;
    }
    DescriptorLayoutDesc layout_desc = desc.descriptor_layout;
    layout_desc.canonicalize();
    const PipelineRenderTargetState rt_state =
        extract_render_target_state(render_target);

    PipelineKey key;
    key.shader_package = "engine";
    key.shader_key = desc.shader_key;
    key.variant_key = "pass";
    key.vertex_entry_point = "main";
    key.fragment_entry_point = "main";
    key.descriptor_layout_id = layout_desc.id();
    key.vertex_bindings = desc.vertex_bindings;
    key.vertex_attributes = desc.vertex_attributes;
    key.topology = rhi::PrimitiveTopology::PT_TRIANGLE_LIST;
    key.primitive_restart_enable = false;
    key.polygon_mode = rhi::PolygonMode::PM_FILL;
    key.cull_mode = desc.cull_mode;
    key.front_face = desc.front_face;
    key.depth_clamp_enable = false;
    key.line_width = 1.0f;
    key.sample_count = sample_count;
    key.depth_test_enable = desc.depth_test_enable;
    key.depth_write_enable = desc.depth_write_enable;
    key.depth_compare_op = desc.depth_compare_op;
    key.depth_bias_enable = desc.depth_bias_enable;
    key.depth_bias_constant_factor = desc.depth_bias_constant_factor;
    key.depth_bias_slope_scale = desc.depth_bias_slope_scale;
    key.depth_bias_clamp = desc.depth_bias_clamp;

    // Depth-only render targets (zero color attachments) legitimately have no
    // color blend state; do not clamp to one attachment.
    for (uint32_t i = 0; i < rt_state.color_attachment_count; ++i) {
        rhi::ColorBlendAttachmentState state{};
        state.blend_enable = desc.blend_enable;
        state.color_write_mask = 0xF;
        key.color_blend_attachments.emplace_back(state);
    }
    key.color_formats = rt_state.color_formats;
    key.depth_format = rt_state.depth_format;
    key.has_depth_attachment = rt_state.has_depth_attachment;
    key.push_constant_ranges = desc.push_constant_ranges;

    return get_or_create(key, [&](const PipelineKey& resolved_key) {
        auto layout = get_or_create_descriptor_layout(layout_desc);
        if (!layout) {
            return std::shared_ptr<Pipeline>();
        }
        std::string vert_spirv;
        std::string frag_spirv;
        if (_vfs) {
            vert_spirv = _vfs->load_content(desc.vertex_spv_path.c_str());
            if (!desc.fragment_spv_path.empty()) {
                frag_spirv = _vfs->load_content(desc.fragment_spv_path.c_str());
            }
        } else {
            auto vfs = utils::FileHelper::vfs();
            vert_spirv = vfs ? vfs->load_content(desc.vertex_spv_path.c_str())
                             : std::string();
            if (!desc.fragment_spv_path.empty()) {
                frag_spirv = vfs ? vfs->load_content(desc.fragment_spv_path.c_str())
                                 : std::string();
            }
        }
        if (vert_spirv.empty() ||
            (!desc.fragment_spv_path.empty() && frag_spirv.empty())) {
            LOGE("engine shader SPIR-V missing: %s / %s",
                 desc.vertex_spv_path.c_str(), desc.fragment_spv_path.c_str());
            return std::shared_ptr<Pipeline>();
        }
        rhi::GraphicsPipelineCreateInfo ci =
            make_rhi_pipeline_info(resolved_key, layout);
        {
            rhi::ShaderModuleCreateInfo shader_ci{};
            shader_ci.type = rhi::ShaderModuleType::SMT_VERTEX;
            shader_ci.content = reinterpret_cast<uint8_t*>(vert_spirv.data());
            shader_ci.len = static_cast<uint32_t>(vert_spirv.size());
            shader_ci.is_bin = true;
            ci.vertex_shader = _rhi->create_shader_module(shader_ci);
        }
        if (!frag_spirv.empty()) {
            rhi::ShaderModuleCreateInfo shader_ci{};
            shader_ci.type = rhi::ShaderModuleType::SMT_FRAGMENT;
            shader_ci.content = reinterpret_cast<uint8_t*>(frag_spirv.data());
            shader_ci.len = static_cast<uint32_t>(frag_spirv.size());
            shader_ci.is_bin = true;
            ci.fragment_shader = _rhi->create_shader_module(shader_ci);
        }
        return std::make_shared<Pipeline>(*_rhi, resolved_key, layout,
                                          std::move(ci));
    });
}

}  // namespace core
}  // namespace zr
