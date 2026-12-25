//
// Created by zhida.ji1 on 2022/8/9.
//

#pragma once
#include <vector>
#include <memory>
#include <map>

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
        class ImageView;
        class Sampler;

        
        class DescriptorLayout {

        public:
            DescriptorLayout(rhi::RHI& rhi, PipelineFeature feature);

            DescriptorLayout(rhi::RHI& rhi);

            DescriptorLayout(rhi::RHI& rhi, const std::vector<rhi::DescriptorBindingInfo>& binding_infos);

            // inline VkDescriptorSetLayout get() const { return _vk_desc_set_layout;};
            // std::map<VkDescriptorType, uint32_t> get_types() const;
            virtual ~DescriptorLayout() = default;

            inline rhi::DescriptorSetLayoutRef get_rhi_layout() const { return _rhi_layout; }
        protected:

            void create_layout(PipelineFeature feature);

            virtual void init_bindings(PipelineFeature feature);

            virtual void init_push_constants(PipelineFeature feature);

            void add_vertex_uniform_binding(uint32_t binding, uint32_t desc_count);

            void add_fragment_uniform_binding(uint32_t binding, uint32_t desc_count);

            void add_fragment_image_sampler_binding(uint32_t binding, uint32_t desc_count);

            void add_binding(
                    uint32_t binding_idx,
                    rhi::DescriptorType desc_type,
                    uint32_t desc_count,
                    rhi::ShaderStageType stage_flags);

            // void add_push_constant_range(uint32_t size, uint32_t offset, VkShaderStageFlagBits stage);
        private:
            // std::shared_ptr<Device> _device;
            // bool _is_created{false};
            // std::vector<VkDescriptorSetLayoutBinding> _bindings;
            // std::vector<VkPushConstantRange> _push_constant_ranges;
            // VkDescriptorSetLayout _vk_desc_set_layout{VK_NULL_HANDLE};

            rhi::RHI* _rhi{nullptr};
            std::vector<rhi::DescriptorBindingInfo> _binding_infos;

            rhi::DescriptorSetLayoutRef _rhi_layout;

        };

        class BaseDescriptorLayout : public DescriptorLayout {

        public:
            BaseDescriptorLayout(rhi::RHI& rhi, PipelineFeature feature);
            BaseDescriptorLayout(rhi::RHI& rhi);
            virtual ~BaseDescriptorLayout() = default;

        protected:
            void try_enable_light(PipelineFeature feature);
            void try_enable_skin(PipelineFeature feature);
        protected:
            virtual void init_bindings(PipelineFeature feature) override;
            virtual void init_push_constants(PipelineFeature feature) override;
        };

        class DescriptorSet {
        public:
            DescriptorSet(rhi::RHI& rhi, rhi::DescriptorSetLayoutRef layout)
                : _rhi(&rhi), _rhi_desc_set_layout(layout)
            {
                const uint32_t frames = _rhi->frames_in_flight();
                _rhi_desc_sets.reserve(frames);
                for (uint32_t i = 0; i < frames; ++i) {
                    _rhi_desc_sets.push_back(_rhi->create_descriptor_set(layout));
                }
            };
            // inline VkDescriptorSet get() const { return _vk_desc_set;};

            // void update_desc_set_buffer(std::vector<std::shared_ptr<Buffer>> buffers, uint32_t binding_idx,
            //                             uint32_t desc_count = 1, uint32_t arr_len = 1);

            void update_desc_set_buffer(std::vector<std::shared_ptr<UniformBuffer>> buffers, uint32_t desc_count = 1, uint32_t dst_arr_ele = 0);

            void update_desc_set_texture(rhi::SampleStateRef sampler, rhi::TextureRef img_view, 
                                uint32_t binding_idx);

            inline rhi::DescriptorSetRef get_rhi_desc_set() const {
                return current_rhi_desc_set();
            }

            // void update_desc_set_input_attachment(std::shared_ptr<ImageView> img_view, uint32_t binding_idx);

            // void bind(std::shared_ptr<CommandBuffer> cmd_buf, std::shared_ptr<PipelineLayout> pipeline_layout);

            // virtual ~DescriptorSet();


        private:
            /*std::shared_ptr<Device> _device;
            VkDescriptorSet _vk_desc_set{VK_NULL_HANDLE};
            std::vector<VkWriteDescriptorSet> _write_desc_sets;

            std::vector<VkDescriptorBufferInfo> _buffer_infos;
            uint16_t _buffer_current_idx = 0;
            std::vector<VkDescriptorImageInfo> _img_infos;
            uint16_t _img_current_idx = 0;
            std::vector<std::shared_ptr<Sampler>> _samplers;*/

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
        };

        /*class DescriptorPool {
        public:
            DescriptorPool(std::shared_ptr<Device> device, std::shared_ptr<DescriptorLayout> layout, uint32_t size);

            DescriptorPool(std::shared_ptr<Device> device,
                           const std::vector<rhi::DescriptorBindingInfo>& binding_infos, uint32_t size);

            virtual ~DescriptorPool();

            std::vector<std::shared_ptr<DescriptorSet>> get_available_desc_sets(uint32_t count);

            inline VkDescriptorPool get() const { return _vk_desc_pool;};

            inline std::shared_ptr<DescriptorLayout> get_layout() {
                return _layout;
            }

        protected:
            void create_pool(uint32_t desc_count);

        private:
            std::vector<VkDescriptorSet> create_vk_desc_sets(uint32_t count);

        private:
            std::shared_ptr<Device> _device;
            std::shared_ptr<DescriptorLayout> _layout;
            std::vector<std::shared_ptr<DescriptorSet>> _desc_sets;
            VkDescriptorPool _vk_desc_pool {VK_NULL_HANDLE};
        };*/
    }
}
