//
// Created by zhida.ji1 on 2022/8/9.
//

#pragma once
#include <vector>
#include <unordered_map>
#include <memory>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <rhi/rhi.h>
#include <glm/glm.hpp>
#include <core/pipeline_key.h>


namespace zr {
    namespace sg{
        class Material;
    }
    namespace core {
        constexpr uint32_t kMaxDirectionalLights = 5;
        constexpr uint32_t kMaxPointLights = 3;
        constexpr uint32_t kMaxSpotLights = 3;

        class DescriptorSet;
        class DescriptorLayout;

        struct LightInfo {
            // max for 5
            uint32_t directional_light_count{0};

            // max for 3
            uint32_t point_light_count{0};

            // max for 3
            uint32_t spot_light_count{0};

            uint32_t environment_light_count;
            uint16_t get_val() const;
            bool has_light() const;
        };

        /// Legacy input description for material pipeline selection. It is no
        /// longer used as a cache identity; PipelineCache converts it into an
        /// explicit PipelineKey plus reflected descriptor metadata.
        class PipelineFeature{

        public:
            class PipelineFeatureComp{
            public:
                bool operator() (const PipelineFeature& lhs, const PipelineFeature& rhs) const;
            };

        public:

            PipelineFeature(LightInfo light_info, std::shared_ptr<sg::Material> material,
                            std::vector<std::vector<sg::VertexAttribute>> vtx_attrs,
                            rhi::SampleCount sample_count = rhi::SampleCount::SC_COUNT_1,
                            uint32_t color_attachment_count = 1,
                            int cull_mode_override = -1);

            inline sg::Material::MaterialAbility get_material_ability() const { return _material_ability;};
            inline LightInfo get_light_info() const { return _light_info;};
            inline std::vector<std::vector<sg::VertexAttribute>> get_attrs() const { return _vtx_attrs;};
            inline rhi::SampleCount get_sample_count() const { return _sample_count;};
            inline uint32_t get_color_attachment_count() const { return _color_attachment_count;};
            inline bool is_custom_shader() const { return _custom_shader_desc.is_custom;};
            inline const sg::MaterialShaderDesc& get_custom_shader_desc() const { return _custom_shader_desc;};
            uint64_t get_val() const;

            std::vector<std::string> get_defines() const;

        private:
            LightInfo _light_info;
            sg::Material::MaterialAbility _material_ability;
            sg::MaterialShaderDesc _custom_shader_desc;
            std::vector<std::vector<sg::VertexAttribute>> _vtx_attrs;
            rhi::SampleCount _sample_count{rhi::SampleCount::SC_COUNT_1};
            uint32_t _color_attachment_count{1};
        };

        class Pipeline {
        public:
            Pipeline() = default;
            Pipeline(rhi::RHI& rhi, const PipelineKey& key,
                     std::shared_ptr<DescriptorLayout> desc_layout,
                     rhi::GraphicsPipelineCreateInfo ci);
            virtual ~Pipeline() = default;

            inline rhi::RHI& rhi() const { return *_rhi; }

            inline rhi::GraphicsPipelineRef get_rhi_pipeline() const { return _rhi_pipeline; };
            inline const PipelineKey& get_key() const { return _key; }
            inline const std::shared_ptr<DescriptorLayout>& get_desc_layout() const { return _desc_layout; }
            inline bool valid() const { return _rhi_pipeline != nullptr; }

            std::shared_ptr<DescriptorSet> get_available_desc_set();

        protected:
            std::shared_ptr<DescriptorLayout> _desc_layout;
            rhi::RHI* _rhi{nullptr};
            PipelineKey _key;
            rhi::GraphicsPipelineCreateInfo _ci;
            rhi::GraphicsPipelineRef _rhi_pipeline;
        };
    }
}
