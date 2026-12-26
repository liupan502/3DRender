//
// Created by zhida.ji1 on 2022/8/9.
//

#pragma once
#include <vector>
#include <memory>
#include <map>
#include <string>

#include <rhi/rhi.h>
namespace zr {

    namespace sg {
        class Texture;
    };
    namespace core {
        class Device;
        class Buffer;
        class UniformBuffer;

        class CommandBuffer;
        class PipelineLayout;
        class PipelineFeature;
        class Sampler;

        /// Engine-level descriptor binding description. Binding numbers and names
        /// come from reflected shader/package metadata and are shared by the
        /// descriptor layout builder, the pipeline cache and descriptor updates.
        struct DescriptorBindingDesc {
            std::string name;
            uint16_t set{0};
            uint32_t binding{0};
            rhi::DescriptorType type{rhi::DescriptorType::DT_NONE};
            uint32_t count{1};
            rhi::ShaderStageType stage{rhi::ShaderStageType::SST_NONE};

            bool operator==(const DescriptorBindingDesc& rhs) const {
                return name == rhs.name && set == rhs.set &&
                       binding == rhs.binding && type == rhs.type &&
                       count == rhs.count && stage == rhs.stage;
            }
            bool operator<(const DescriptorBindingDesc& rhs) const {
                if (set != rhs.set) return set < rhs.set;
                if (binding != rhs.binding) return binding < rhs.binding;
                if (name != rhs.name) return name < rhs.name;
                if (type != rhs.type) return type < rhs.type;
                if (count != rhs.count) return count < rhs.count;
                return stage < rhs.stage;
            }
        };

        /// Complete descriptor set layout description derived from shader
        /// metadata. The id is a stable hash used by PipelineKey and the
        /// centralized descriptor layout cache.
        struct DescriptorLayoutDesc {
            std::vector<DescriptorBindingDesc> bindings;

            void canonicalize();
            uint64_t id() const;
            std::vector<rhi::DescriptorBindingInfo> to_rhi_bindings() const;
            bool find_binding(const std::string& name, uint32_t& out_binding) const;
            bool operator==(const DescriptorLayoutDesc& rhs) const {
                return bindings == rhs.bindings;
            }
        };

        struct DescriptorLayoutDescHash {
            size_t operator()(const DescriptorLayoutDesc& desc) const {
                return static_cast<size_t>(desc.id());
            }
        };

        /// Unified descriptor layout builder. Owns the RHI descriptor set layout
        /// created from a DescriptorLayoutDesc.
        class DescriptorLayout {

        public:
            DescriptorLayout(rhi::RHI& rhi, const DescriptorLayoutDesc& desc);
            DescriptorLayout(rhi::RHI& rhi, const std::vector<rhi::DescriptorBindingInfo>& binding_infos);
            virtual ~DescriptorLayout() = default;

            inline rhi::DescriptorSetLayoutRef get_rhi_layout() const { return _rhi_layout; }
            inline const DescriptorLayoutDesc& get_desc() const { return _desc; }

        private:
            rhi::RHI* _rhi{nullptr};
            DescriptorLayoutDesc _desc;
            rhi::DescriptorSetLayoutRef _rhi_layout;
        };

        class DescriptorSet {
        public:
            DescriptorSet(rhi::RHI& rhi, rhi::DescriptorSetLayoutRef layout);
            DescriptorSet(rhi::RHI& rhi, const std::shared_ptr<DescriptorLayout>& layout);

            void update_desc_set_buffer(std::vector<std::shared_ptr<UniformBuffer>> buffers,
                                        uint32_t desc_count = 1, uint32_t dst_arr_ele = 0);

            void update_desc_set_texture(rhi::SampleStateRef sampler, rhi::TextureRef img_view,
                                         uint32_t binding_idx);

            void update_desc_set_buffer_at(uint32_t binding_idx,
                                           std::vector<std::shared_ptr<UniformBuffer>> buffers,
                                           uint32_t desc_count = 1, uint32_t dst_arr_ele = 0);
            void update_desc_set_texture_at(uint32_t binding_idx, rhi::SampleStateRef sampler,
                                            rhi::TextureRef img_view);
            void update_desc_set_texture_view_at(uint32_t binding_idx,
                                                 rhi::SampleStateRef sampler,
                                                 rhi::TextureViewRef view);

            bool update_desc_set_buffer_named(
                const std::string& name,
                std::vector<std::shared_ptr<UniformBuffer>> buffers,
                uint32_t desc_count = 1, uint32_t dst_arr_ele = 0);
            bool update_desc_set_texture_named(const std::string& name,
                                               rhi::SampleStateRef sampler,
                                               rhi::TextureRef img_view);
            bool update_desc_set_texture_view_named(const std::string& name,
                                                    rhi::SampleStateRef sampler,
                                                    rhi::TextureViewRef view);
            bool find_binding(const std::string& name, uint32_t& out_binding) const;

            inline rhi::DescriptorSetRef get_rhi_desc_set() const {
                return current_rhi_desc_set();
            }

        private:
            rhi::DescriptorSetRef current_rhi_desc_set() const {
                if (!_rhi || _rhi_desc_sets.empty()) {
                    return nullptr;
                }
                const uint32_t frame = _rhi->current_frame_index() % _rhi_desc_sets.size();
                return _rhi_desc_sets[frame];
            }

            rhi::RHI* _rhi{nullptr};
            std::vector<rhi::DescriptorSetRef> _rhi_desc_sets;
            rhi::DescriptorSetLayoutRef _rhi_desc_set_layout;
            DescriptorLayoutDesc _layout_desc;
        };
    }
}
