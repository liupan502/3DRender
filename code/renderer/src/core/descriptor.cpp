//
// Created by zhida.ji1 on 2022/8/9.
//

#include <core/descriptor.h>
#include <core/buffer.h>

#include <algorithm>
#include <cstring>

using namespace zr::core;

namespace {

constexpr uint64_t kFnvOffset = 1469598103934665603ull;
constexpr uint64_t kFnvPrime = 1099511628211ull;

void hash_mix(uint64_t& hash, uint64_t value) {
    hash ^= value;
    hash *= kFnvPrime;
}

void hash_bytes(uint64_t& hash, const void* data, size_t size) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= kFnvPrime;
    }
}

void hash_string(uint64_t& hash, const std::string& value) {
    hash_mix(hash, value.size());
    hash_bytes(hash, value.data(), value.size());
}

inline uint16_t stage_mask_of(rhi::ShaderStageType stage) {
    return static_cast<uint16_t>(stage);
}

}  // namespace

void DescriptorLayoutDesc::canonicalize() {
    std::sort(bindings.begin(), bindings.end());
}

uint64_t DescriptorLayoutDesc::id() const {
    uint64_t hash = kFnvOffset;
    for (const auto& binding : bindings) {
        hash_string(hash, binding.name);
        hash_mix(hash, binding.set);
        hash_mix(hash, binding.binding);
        hash_mix(hash, static_cast<uint64_t>(binding.type));
        hash_mix(hash, binding.count);
        hash_mix(hash, static_cast<uint64_t>(binding.stage));
    }
    return hash;
}

std::vector<rhi::DescriptorBindingInfo> DescriptorLayoutDesc::to_rhi_bindings() const {
    std::vector<rhi::DescriptorBindingInfo> result;
    result.reserve(bindings.size());
    for (const auto& binding : bindings) {
        rhi::DescriptorBindingInfo info{};
        info.binding_idx = binding.binding;
        info.desc_type = binding.type;
        info.desc_count = binding.count;
        if (stage_mask_of(binding.stage) == 0) {
            info.shader_stage = rhi::ShaderStageType::SST_NONE;
        } else {
            info.shader_stage = static_cast<rhi::ShaderStageType>(
                stage_mask_of(binding.stage));
        }
        result.emplace_back(info);
    }
    return result;
}

bool DescriptorLayoutDesc::find_binding(const std::string& name,
                                        uint32_t& out_binding) const {
    for (const auto& binding : bindings) {
        if (binding.name == name) {
            out_binding = binding.binding;
            return true;
        }
    }
    return false;
}

DescriptorLayout::DescriptorLayout(rhi::RHI& rhi, const DescriptorLayoutDesc& desc)
    : _rhi(&rhi), _desc(desc) {
    _desc.canonicalize();
    rhi::DescriptorSetLayoutCreateInfo ci;
    ci.binding_infos = _desc.to_rhi_bindings();
    _rhi_layout = _rhi->create_descriptor_set_layout(ci);
}

DescriptorLayout::DescriptorLayout(
        rhi::RHI& rhi,
        const std::vector<rhi::DescriptorBindingInfo>& binding_infos)
    : _rhi(&rhi) {
    for (const auto& info : binding_infos) {
        DescriptorBindingDesc binding;
        binding.binding = info.binding_idx;
        binding.type = info.desc_type;
        binding.count = info.desc_count;
        binding.stage = info.shader_stage;
        _desc.bindings.emplace_back(std::move(binding));
    }
    _desc.canonicalize();
    rhi::DescriptorSetLayoutCreateInfo ci;
    ci.binding_infos = _desc.to_rhi_bindings();
    _rhi_layout = _rhi->create_descriptor_set_layout(ci);
}

DescriptorSet::DescriptorSet(rhi::RHI& rhi, rhi::DescriptorSetLayoutRef layout)
    : _rhi(&rhi), _rhi_desc_set_layout(layout) {
    if (!_rhi_desc_set_layout) {
        return;
    }
    const uint32_t frames = _rhi->frames_in_flight();
    _rhi_desc_sets.reserve(frames);
    for (uint32_t i = 0; i < frames; ++i) {
        _rhi_desc_sets.push_back(_rhi->create_descriptor_set(layout));
    }
}

DescriptorSet::DescriptorSet(rhi::RHI& rhi, const std::shared_ptr<DescriptorLayout>& layout)
    : DescriptorSet(rhi, layout ? layout->get_rhi_layout() : nullptr) {
    if (layout) {
        _layout_desc = layout->get_desc();
    }
}

void DescriptorSet::update_desc_set_buffer(
        std::vector<std::shared_ptr<UniformBuffer>> buffers,
        uint32_t desc_count, uint32_t dst_arr_ele) {
    if (buffers.empty() || !buffers[0]) {
        return;
    }
    update_desc_set_buffer_at(buffers[0]->get_binding_idx(), std::move(buffers),
                              desc_count, dst_arr_ele);
}

void DescriptorSet::update_desc_set_buffer_at(
        uint32_t binding_idx,
        std::vector<std::shared_ptr<UniformBuffer>> buffers,
        uint32_t desc_count, uint32_t dst_arr_ele) {
    rhi::DescriptorSetRef desc_set = current_rhi_desc_set();
    if (!desc_set) {
        return;
    }
    const uint32_t write_count =
        std::min(desc_count, static_cast<uint32_t>(buffers.size()));
    for (uint32_t i = 0; i < write_count; i++) {
        if (!buffers[i]) {
            continue;
        }
        _rhi->update_desc_buffer(desc_set, buffers[i]->get(), binding_idx,
                                 dst_arr_ele + i, 0, buffers[i]->get_data_size());
    }
}

void DescriptorSet::update_desc_set_texture(
        rhi::SampleStateRef sampler, rhi::TextureRef image_view,
        uint32_t binding_idx) {
    update_desc_set_texture_at(binding_idx, std::move(sampler),
                               std::move(image_view));
}

void DescriptorSet::update_desc_set_texture_at(
        uint32_t binding_idx, rhi::SampleStateRef sampler,
        rhi::TextureRef image_view) {
    rhi::DescriptorSetRef desc_set = current_rhi_desc_set();
    if (!desc_set) {
        return;
    }
    _rhi->update_desc_texture(desc_set, sampler, image_view, binding_idx);
}

void DescriptorSet::update_desc_set_texture_view_at(
        uint32_t binding_idx, rhi::SampleStateRef sampler,
        rhi::TextureViewRef view) {
    rhi::DescriptorSetRef desc_set = current_rhi_desc_set();
    if (!desc_set) {
        return;
    }
    _rhi->update_desc_texture_view(desc_set, std::move(sampler), std::move(view),
                                   binding_idx);
}

bool DescriptorSet::find_binding(const std::string& name,
                                 uint32_t& out_binding) const {
    return _layout_desc.find_binding(name, out_binding);
}

bool DescriptorSet::update_desc_set_buffer_named(
        const std::string& name, std::vector<std::shared_ptr<UniformBuffer>> buffers,
        uint32_t desc_count, uint32_t dst_arr_ele) {
    uint32_t binding_idx = 0;
    if (!find_binding(name, binding_idx)) {
        return false;
    }
    update_desc_set_buffer_at(binding_idx, std::move(buffers), desc_count,
                              dst_arr_ele);
    return true;
}

bool DescriptorSet::update_desc_set_texture_named(
        const std::string& name, rhi::SampleStateRef sampler,
        rhi::TextureRef img_view) {
    uint32_t binding_idx = 0;
    if (!find_binding(name, binding_idx)) {
        return false;
    }
    update_desc_set_texture_at(binding_idx, std::move(sampler),
                               std::move(img_view));
    return true;
}

bool DescriptorSet::update_desc_set_texture_view_named(
        const std::string& name, rhi::SampleStateRef sampler,
        rhi::TextureViewRef view) {
    uint32_t binding_idx = 0;
    if (!find_binding(name, binding_idx)) {
        return false;
    }
    update_desc_set_texture_view_at(binding_idx, std::move(sampler),
                                    std::move(view));
    return true;
}
