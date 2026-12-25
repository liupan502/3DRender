//
// Created by zhida.ji1 on 2022/9/21.
//

#pragma once

#include <memory>
#include <vector>

#include "pipeline.h"
#include <core/pipeline_cache.h>
#include <scenegraph/components/mesh.h>
namespace zr{

    namespace sg{
        class Node;
        class Material;
    }

    namespace core{

        /// Compatibility wrapper around the centralized PipelineCache. New code
        /// should use PipelineCache directly through RenderFrameContext.
        class PipelineManager{
        public:
            explicit PipelineManager(rhi::RHI& rhi)
                : _owned_cache(&rhi), _cache(&_owned_cache) {}
            explicit PipelineManager(PipelineCache& cache) : _cache(&cache) {}

            std::shared_ptr<Pipeline> get_pipeline(
                LightInfo light_info, std::shared_ptr<sg::Material> material,
                std::vector<std::vector<sg::VertexAttribute>> vtx_attrs,
                rhi::SampleCount sample_count = rhi::SampleCount::SC_COUNT_1,
                uint32_t color_attachment_count = 1,
                int cull_mode_override = -1,
                const rhi::RenderTargetCreateInfo* render_target = nullptr);

            PipelineCache& cache() { return *_cache; }

        private:
            PipelineCache _owned_cache;
            PipelineCache* _cache{nullptr};
        };
    }
}
