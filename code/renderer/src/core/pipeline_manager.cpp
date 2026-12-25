//
// Created by zhida.ji1 on 2022/9/21.
//
#include <core/pipeline_manager.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>

using namespace zr::core;

std::shared_ptr<Pipeline> PipelineManager::get_pipeline(
        LightInfo light_info, std::shared_ptr<sg::Material> material,
        std::vector<std::vector<sg::VertexAttribute>> vtx_attrs,
        rhi::SampleCount sample_count, uint32_t color_attachment_count,
        int cull_mode_override,
        const rhi::RenderTargetCreateInfo* render_target) {
    PipelineFeature feature(light_info, material, vtx_attrs, sample_count,
                            color_attachment_count, cull_mode_override);
    return _cache->get_or_create_material_pipeline(feature, render_target);
}
