//
// Created by zhida.ji1 on 2022/9/21.
//
#include <core/core.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <core/pipeline_manager.h>

using namespace zr::core;

std::shared_ptr<Pipeline> PipelineManager::get_pipeline(LightInfo light_info,
                                                        std::shared_ptr<sg::Material> material,
                                                        std::vector<std::vector<sg::VertexAttribute>> vtx_attrs,
                                                        rhi::SampleCount sample_count,
                                                        uint32_t color_attachment_count,
                                                        int cull_mode_override) {
    PipelineFeature feature(light_info, material, vtx_attrs, sample_count,
                            color_attachment_count, cull_mode_override);
    uint64_t key = feature.get_val();
    if (_pipeline_map.find(feature) == _pipeline_map.end()) {
        auto pipeline = create_pipeline(feature);
        _pipeline_map.insert(std::make_pair(feature, pipeline));
    }
    return _pipeline_map[feature];
}

/*std::shared_ptr<Pipeline> PipelineManager::create_pipeline(PipelineFeature feature) {

    return std::make_shared<BasePipeline>(_device, _display_size, _render_pass, feature);
}*/

std::shared_ptr<Pipeline> PipelineManager::create_pipeline(PipelineFeature feature) {
    if (_create_pipeline == nullptr) {
        return std::make_shared<BasePipeline>(*_rhi, /*_fg_render_pass.lock()*/ nullptr, 0, feature);
    }
    return _create_pipeline(*_rhi, feature, /*_fg_render_pass.lock(), _subpass_idx*/ nullptr, 0);
}


