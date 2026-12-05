//
// Created by zhida.ji1 on 2022/8/9.
//
#include <core/core.h>
#include <string>
#include <sstream>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <core/fg/fg_render_pass.h>
#include <utils/log.h>
#include <utils/shader_generator.h>
#include <utils/file_helper.h>

// #include "../../vulkan/vulkan_util.h"
using namespace zr::core;

Pipeline::Pipeline(PipelineFeature feature) : _feature(feature) {
}

void Pipeline::create_vtx_input_state() {

}

void Pipeline::create_shader_stage(const std::map<VkShaderStageFlagBits, std::string>& shader_map) {
    
}

bool Pipeline::create(std::shared_ptr<FgRenderPass> fg_render_pass, 
                      uint32_t subpass_idx,
                      std::shared_ptr<DescriptorLayout> desc_layout) {
    VkGraphicsPipelineCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;

    // shader stages
    this->create_shader_stage();
    ci.stageCount = _shader_cis.size();
    ci.pStages = _shader_cis.data();

    // viewport state
    VkExtent2D extent = fg_render_pass->get_display_size();
    create_viewport_state(glm::vec2((float)extent.width, (float)extent.height));
    ci.pViewportState = &_viewport_state;

    // multisample state
    create_multisample_state(fg_render_pass->get_sample_count());
    if (false) {
        ci.pMultisampleState = nullptr;
    }
    else {
        ci.pMultisampleState = &_multisample_state;
    }


    // color blend state
    create_color_blend_state();
    ci.pColorBlendState = &_color_blend_state;

    // rasterization state
    create_rasterization_state();
    ci.pRasterizationState = &_rasterization_state;

    // input assembly state
    create_input_assembly_state();
    ci.pInputAssemblyState = &_input_assembly_state;

    // vertex input state
    create_vtx_input_state();
    ci.pVertexInputState = &_vtx_input_state;

    // depeth stencil state
    create_depth_stencil_state();
    ci.pDepthStencilState = &_depth_stencil_state;

    create_dynamic_states();
    ci.pDynamicState = &_dynamic_state_info;

    // pipeline layout
    if (!_layout) {
        _layout = std::make_shared<PipelineLayout>(_device, desc_layout);
    }
    ci.layout = _layout->get();

    ci.renderPass = fg_render_pass->get_render_pass()->get();
    ci.subpass = subpass_idx;
    ci.basePipelineHandle = VK_NULL_HANDLE;
    ci.basePipelineIndex = 0;

    // pipeline cache
    create_pipeline_cache();
    VkResult ret = vkCreateGraphicsPipelines(_device->get_device(), _vk_pipeline_cache, 1, &ci, nullptr, &_vk_pipeline);
    // CALL_VK(vkCreateGraphicsPipelines(_device->get_device(), _vk_pipeline_cache, 1, &ci, nullptr, &_vk_pipeline));
    if (ret != VK_SUCCESS) {
        LOGD("create graphic pipeline failed");
    }
    else {
        LOGD("create graphic pipeline success");
    }
    return true;
}

void Pipeline::create_input_assembly_state() {
    _input_assembly_state = VkPipelineInputAssemblyStateCreateInfo{};
    _input_assembly_state.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    _input_assembly_state.primitiveRestartEnable = VK_FALSE;
    _input_assembly_state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

void Pipeline::create_depth_stencil_state() {
    _depth_stencil_state = VkPipelineDepthStencilStateCreateInfo{};
    _depth_stencil_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    _depth_stencil_state.stencilTestEnable = VK_FALSE;
    _depth_stencil_state.depthBoundsTestEnable = VK_FALSE;
    _depth_stencil_state.depthCompareOp = VK_COMPARE_OP_LESS;
    _depth_stencil_state.depthTestEnable = _feature.get_material_ability().enable_depth;
    /*if (_feature.get_material_ability().enable_transparent) {
        _depth_stencil_state.depthWriteEnable = VK_FALSE;
    }
    else {
        _depth_stencil_state.depthWriteEnable = VK_TRUE;
    }*/

    _depth_stencil_state.depthWriteEnable = VK_TRUE;
    
    _depth_stencil_state.minDepthBounds = 0.0f;
    _depth_stencil_state.maxDepthBounds = 1.0f;
}

void Pipeline::create_rasterization_state() {
    _rasterization_state = VkPipelineRasterizationStateCreateInfo{};
    _rasterization_state.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    _rasterization_state.depthBiasEnable = VK_FALSE;
    // _rasterization_state.cullMode = VK_CULL_MODE_BACK_BIT;
    _rasterization_state.cullMode = (VkCullModeFlagBits)(_feature.get_material_ability().cull_mode);
    _rasterization_state.polygonMode = VK_POLYGON_MODE_FILL;
    // _rasterization_state.polygonMode = VK_POLYGON_MODE_LINE;
    _rasterization_state.depthClampEnable = VK_FALSE;
    _rasterization_state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE/*VK_FRONT_FACE_CLOCKWISE*/;
    _rasterization_state.lineWidth = 1;
}

void Pipeline::create_color_blend_state() {
    _color_blend_state = VkPipelineColorBlendStateCreateInfo{};
    _color_blend_state.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    _color_blend_state.logicOpEnable = VK_FALSE;
    _vk_pipeline_color_blend_states.clear();
    for (uint8_t i = 0; i < 2; i++) {
        VkPipelineColorBlendAttachmentState vk_pipeline_color_blend_state = VkPipelineColorBlendAttachmentState{
            .blendEnable = VK_TRUE,
            .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
        };
        if (_feature.get_material_ability().enable_transparent) {
            vk_pipeline_color_blend_state.blendEnable = VK_TRUE;
        }
        else {
            vk_pipeline_color_blend_state.blendEnable =
                            _feature.get_material_ability().enable_blend ? VK_TRUE : VK_FALSE;
                    
        }
        vk_pipeline_color_blend_state.alphaBlendOp = VK_BLEND_OP_ADD;
        vk_pipeline_color_blend_state.colorBlendOp = VK_BLEND_OP_ADD;
        vk_pipeline_color_blend_state.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        vk_pipeline_color_blend_state.dstColorBlendFactor =  VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        vk_pipeline_color_blend_state.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        vk_pipeline_color_blend_state.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        _vk_pipeline_color_blend_states.emplace_back(vk_pipeline_color_blend_state);
    }
    
    _color_blend_state.pAttachments = _vk_pipeline_color_blend_states.data();
    _color_blend_state.attachmentCount = _vk_pipeline_color_blend_states.size();
}

void Pipeline::create_multisample_state(rhi::SampleCount sample_count) {

    VkBool32 enable_multisample = VK_TRUE;
    VkSampleCountFlagBits vk_sample_count = static_cast<VkSampleCountFlagBits>(sample_count);
    if (vk_sample_count == VK_SAMPLE_COUNT_1_BIT) {
        enable_multisample = VK_FALSE;
    }

    _multisample_state.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    _multisample_state.alphaToOneEnable = VK_FALSE;
    _multisample_state.alphaToCoverageEnable = VK_FALSE;
    _multisample_state.minSampleShading = 0;
    _multisample_state.sampleShadingEnable = VK_FALSE;
    _multisample_state.rasterizationSamples = vk_sample_count;
    _multisample_state.pSampleMask = &_vk_sample_mask;
}

void Pipeline::create_dynamic_states() {
    _dynamic_state_info = VkPipelineDynamicStateCreateInfo{};
    _dynamic_state_info.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    _dynamic_state_info.pNext = nullptr;
    _dynamic_state_info.flags = 0;
    _dynamic_states.emplace_back(VK_DYNAMIC_STATE_VIEWPORT);
    _dynamic_state_info.dynamicStateCount = _dynamic_states.size();
    _dynamic_state_info.pDynamicStates = _dynamic_states.data();
}

void Pipeline::create_viewport_state(glm::vec2 display_size) {
    _viewport_state = VkPipelineViewportStateCreateInfo{};
    _viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    _viewport_state.scissorCount = 1;
    
    _vk_scissor.offset.x = 0;
    _vk_scissor.offset.y = 0;
    _vk_scissor.extent = VkExtent2D{(uint32_t)display_size.x, (uint32_t)display_size.y};

    _viewport_state.pScissors = &_vk_scissor;
    _viewport_state.viewportCount = 1;

    _vk_viewport.x = 0;
    _vk_viewport.y = 0;
    _vk_viewport.width = display_size.x;
    _vk_viewport.height = display_size.y;
    _vk_viewport.minDepth = 0.0f;
    _vk_viewport.maxDepth = 1.0f;

    _viewport_state.pViewports = &_vk_viewport;
}

void Pipeline::create_pipeline_cache() {
    VkPipelineCacheCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    ci.pInitialData = nullptr;
    ci.initialDataSize = 0;
    CALL_VK(vkCreatePipelineCache(_device->get_device(), &ci, nullptr, &_vk_pipeline_cache));
}

void BasePipeline::create_shader_stage() {
    // Compute variant .spv paths from PipelineFeature
    std::string vert_path = zr::utils::ShaderGenerator::get_shader_path("textured.vert", _feature);
    std::string frag_path = zr::utils::ShaderGenerator::get_shader_path("textured.frag", _feature);

    // vertex shader
    _shader_modules.push_back(std::make_shared<ShaderModule>(_device, vert_path.c_str()));

    // fragment shader
    _shader_modules.push_back(std::make_shared<ShaderModule>(_device, frag_path.c_str()));

    VkPipelineShaderStageCreateInfo vtx_ci{};
    vtx_ci.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vtx_ci.module = _shader_modules[0]->get();
    vtx_ci.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vtx_ci.pName = "main";
    _shader_cis.push_back(vtx_ci);

    VkPipelineShaderStageCreateInfo frag_ci{};
    frag_ci.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    frag_ci.module = _shader_modules[1]->get();
    frag_ci.pName = "main";
    frag_ci.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    _shader_cis.push_back(frag_ci);
}

VkFormat get_data_format(rhi::VertexAttribute type) {
    switch (type) {
        case rhi::VertexAttribute::Position:
            return VK_FORMAT_R32G32B32_SFLOAT;
        case rhi::VertexAttribute::UV:
            return VK_FORMAT_R32G32_SFLOAT;
        case rhi::VertexAttribute::Color:
            return VK_FORMAT_R32G32B32A32_SFLOAT;
        case rhi::VertexAttribute::Normal:
        case rhi::VertexAttribute::Tangent:
        case rhi::VertexAttribute::Bitangent:
            return VK_FORMAT_R32G32B32_SFLOAT;
        case rhi::VertexAttribute::Joint8:
            return VK_FORMAT_R8G8B8_UINT;
        case rhi::VertexAttribute::Joint16:
            return VK_FORMAT_R16G16B16A16_UINT;
        case rhi::VertexAttribute::Weight:
            return VK_FORMAT_R32G32B32A32_SFLOAT;
        case rhi::VertexAttribute::None:
        default:
            return VK_FORMAT_R32G32B32_SFLOAT;
    }
}

static rhi::ColorFormat get_rhi_data_format(rhi::VertexAttribute type) {
    return rhi::get_vertex_attribute_format(type);
}

static rhi::CullMode to_rhi_cull_mode(uint32_t cull_mode) {
    switch (cull_mode) {
        case 0:  return rhi::CullMode::CM_NONE;
        case 1:  return rhi::CullMode::CM_FRONT;
        case 2:  return rhi::CullMode::CM_BACK;
        case 3:  return rhi::CullMode::CM_FRONT_AND_BACK;
        default: return rhi::CullMode::CM_BACK;
    }
}

void BasePipeline::create_vtx_input_state() {

    _vk_input_binding_descs.clear();
    _vk_input_attri_descs.clear();
    auto attrs = _feature.get_attrs();
    for (uint32_t i = 0; i < attrs.size(); i++) {
        VkVertexInputBindingDescription desc = VkVertexInputBindingDescription{
                .binding = i,
                .stride = attrs[i][0].stride,
                .inputRate = VK_VERTEX_INPUT_RATE_VERTEX
        };
        _vk_input_binding_descs.push_back(desc);

        for (uint32_t j = 0; j < attrs[i].size(); j++) {
            auto attr = attrs[i][j];
            _vk_input_attri_descs.emplace_back(VkVertexInputAttributeDescription{
                    .location = attr.location,
                    .binding = i,
                    .format = get_data_format(attr.type),
                    .offset = attr.offset,
            });
        }
    }

    _vtx_input_state =   VkPipelineVertexInputStateCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .pNext = nullptr,
            .vertexBindingDescriptionCount = static_cast<uint32_t>(_vk_input_binding_descs.size()),
            .pVertexBindingDescriptions = _vk_input_binding_descs.data(),
            .vertexAttributeDescriptionCount = static_cast<uint32_t>(_vk_input_attri_descs.size()),
            .pVertexAttributeDescriptions = _vk_input_attri_descs.data(),
    };
}

void BasePipeline::create_pipeline_layout() {
    // _layout = std::make_shared<PipelineLayout>()
}

void BasePipeline::build_rhi_pipeline() {
    auto ability = _feature.get_material_ability();
    const bool use_textured_shader = ability.enable_texture || ability.enable_color;

    std::string vert_path;
    std::string frag_path;
    if (_feature.is_custom_shader()) {
        const auto& shader_desc = _feature.get_custom_shader_desc();
        std::string shader_dir = shader_desc.compiled_shader_dir;
        if (shader_dir.empty()) {
            shader_dir = "shaders/spv/material/" + shader_desc.shader_key;
        }
        std::string variant_key = zr::utils::ShaderGenerator::compute_variant_key(_feature);
        vert_path = shader_dir + "/" + shader_desc.shader_key + ".vert." + variant_key + ".spv";
        frag_path = shader_dir + "/" + shader_desc.shader_key + ".frag." + variant_key + ".spv";
    }
    else {
        const std::string vert_shader_name = use_textured_shader ? "textured.vert" : "untextured.vert";
        const std::string frag_shader_name = use_textured_shader ? "textured.frag" : "untextured.frag";
        vert_path = zr::utils::ShaderGenerator::get_shader_path(vert_shader_name, _feature);
        frag_path = zr::utils::ShaderGenerator::get_shader_path(frag_shader_name, _feature);
    }

    // shader stages
    {
        auto spirv = zr::utils::FileHelper().load_content(vert_path.c_str());
        rhi::ShaderModuleCreateInfo ci{};
        ci.type = rhi::ShaderModuleType::SMT_VERTEX;
        ci.content = reinterpret_cast<uint8_t*>(spirv.data());
        ci.len = static_cast<uint32_t>(spirv.size());
        ci.is_bin = true;
        _ci.vertex_shader = rhi::rhi_instance->create_shader_module(ci);
    }
    {
        auto spirv = zr::utils::FileHelper().load_content(frag_path.c_str());
        rhi::ShaderModuleCreateInfo ci{};
        ci.type = rhi::ShaderModuleType::SMT_FRAGMENT;
        ci.content = reinterpret_cast<uint8_t*>(spirv.data());
        ci.len = static_cast<uint32_t>(spirv.size());
        ci.is_bin = true;
        _ci.fragment_shader = rhi::rhi_instance->create_shader_module(ci);
    }

    // vertex input
    _ci.vertex_bindings.clear();
    _ci.vertex_attributes.clear();
    auto attrs = _feature.get_attrs();
    for (uint32_t i = 0; i < attrs.size(); i++) {
        if (attrs[i].empty()) {
            continue;
        }
        rhi::VertexBindingDesc binding{};
        binding.binding = i;
        binding.stride = attrs[i][0].stride;
        binding.input_rate = rhi::VertexInputRate::VIR_VERTEX;
        _ci.vertex_bindings.emplace_back(binding);

        for (const auto& attr : attrs[i]) {
            rhi::VertexAttributeDesc desc{};
            desc.location = attr.location;
            desc.binding = i;
            desc.format = get_rhi_data_format(attr.type);
            desc.offset = attr.offset;
            _ci.vertex_attributes.emplace_back(desc);
        }
    }

    // fixed states
    _ci.topology = rhi::PrimitiveTopology::PT_TRIANGLE_LIST;
    _ci.primitive_restart_enable = false;
    _ci.polygon_mode = rhi::PolygonMode::PM_FILL;
    _ci.cull_mode = to_rhi_cull_mode(ability.cull_mode);
    _ci.front_face = rhi::FrontFace::FF_COUNTER_CLOCKWISE;
    _ci.depth_clamp_enable = false;
    _ci.line_width = 1.0f;
    _ci.depth_test_enable = ability.enable_depth;
    _ci.depth_write_enable = true;
    _ci.depth_compare_op = rhi::CompareOp::CO_LESS;
    _ci.sample_count = _feature.get_sample_count();

    // color blend attachments
    _ci.color_blend_attachments.clear();
    bool blend_enable = ability.enable_transparent ? true : (ability.enable_blend != 0);
    for (uint32_t i = 0; i < _feature.get_color_attachment_count(); i++) {
        rhi::ColorBlendAttachmentState state{};
        state.blend_enable = blend_enable;
        state.src_color_factor = rhi::BlendFactor::BF_SRC_ALPHA;
        state.dst_color_factor = rhi::BlendFactor::BF_ONE_MINUS_SRC_ALPHA;
        state.color_blend_op = rhi::BlendOp::BO_ADD;
        state.src_alpha_factor = rhi::BlendFactor::BF_ZERO;
        state.dst_alpha_factor = rhi::BlendFactor::BF_ONE;
        state.alpha_blend_op = rhi::BlendOp::BO_ADD;
        state.color_write_mask = 0xF;
        _ci.color_blend_attachments.emplace_back(state);
    }

    _ci.viewport = {0, 0, 0, 0};
    _ci.descriptor_set_layout = _desc_layout->get_rhi_layout();
    _rhi_pipeline = rhi::rhi_instance->create_graphics_pipeline(_ci);
}

BasePipeline::BasePipeline(std::shared_ptr<FgRenderPass> fg_render_pass,
        uint32_t subpass_idx, PipelineFeature feature) : Pipeline(feature) {
    _desc_layout = std::make_shared<BaseDescriptorLayout>(feature);
    build_rhi_pipeline();
}

void Pipeline::bind(std::shared_ptr<CommandBuffer> cmd_buf) {
    vkCmdBindPipeline(cmd_buf->get(), VK_PIPELINE_BIND_POINT_GRAPHICS, _vk_pipeline);
}

PipelineLayout::PipelineLayout(std::shared_ptr<Device> device,
                               std::shared_ptr<DescriptorLayout> desc_set_layout) : _device(device){
    // FIXME: legacy code, body omitted
}

std::shared_ptr<DescriptorSet> Pipeline::get_available_desc_set() {
    return std::make_shared<DescriptorSet>(_desc_layout->get_rhi_layout());
}

Pipeline::~Pipeline() {
    if (!_device) {
        return;
    }

    if (_vk_pipeline_cache != VK_NULL_HANDLE) {
        vkDestroyPipelineCache(_device->get_device(), _vk_pipeline_cache, nullptr);
        _vk_pipeline_cache = VK_NULL_HANDLE;
    }
    if (_vk_pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(_device->get_device(), _vk_pipeline, nullptr);
        _vk_pipeline = VK_NULL_HANDLE;
    }
}

PipelineLayout::~PipelineLayout() {
    // FIXME: legacy code, body omitted
}

uint16_t LightInfo::get_val() {
    // Pack the light counts into a stable key:
    // directional: 3 bits, point: 2 bits, spot: 2 bits, environment: 1 bit.
    uint16_t val = static_cast<uint16_t>(directional_light_count & 0x7u);
    val = static_cast<uint16_t>((val << 2) | (point_light_count & 0x3u));
    val = static_cast<uint16_t>((val << 2) | (spot_light_count & 0x3u));
    val = static_cast<uint16_t>((val << 1) | (environment_light_count & 0x1u));
    return val;
}

uint64_t PipelineFeature::get_val() {
    uint64_t val = _light_info.get_val();
    val = (val << 32) | static_cast<uint64_t>(_material_ability.get_val());
    val = (val << 4) | (static_cast<uint64_t>(_sample_count) & 0xFull);
    val = (val << 8) | (static_cast<uint64_t>(_color_attachment_count) & 0xFFull);
    if (_custom_shader_desc.is_custom) {
        val ^= _custom_shader_desc.layout_hash;
    }
    return val;
}

std::vector<std::string> PipelineFeature::get_defines() const {
    std::vector<std::string> defines;
    defines.emplace_back("#version 450\n");
    std::stringstream ss;
    if (_light_info.point_light_count > 0) {
        ss.str("");
        ss << "#define POINT_LIGHT_COUNT " << _light_info.point_light_count << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_light_info.directional_light_count > 0) {
        ss.str("");
        ss << "#define DIRECTIONAL_LIGHT_COUNT " << _light_info.directional_light_count << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_light_info.spot_light_count > 0) {
        ss.str("");
        ss << "#define SPOT_LIGHT_COUNT " << _light_info.spot_light_count << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_material_ability.enable_skin) {
        ss.str("");
        ss << "#define  SKINNING" << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_material_ability.enable_environment && _light_info.environment_light_count > 0) {
        ss.str("");
        ss << "#define  ENVIRONMENT_LIGHT" << std::endl;
        defines.emplace_back(ss.str());
    }

    if (_material_ability.enable_color) {
        ss.str("");
        ss << "#define  VERTEX_COLOR" << std::endl;
        defines.emplace_back(ss.str());
    }
    return defines;
}

bool PipelineFeature::PipelineFeatureComp::operator()(const PipelineFeature &lhs,
                                                      const PipelineFeature &rhs) const {
    if (lhs.get_light_info().get_val() < rhs.get_light_info().get_val()) {
        return true;
    }
    else if (lhs.get_light_info().get_val() > rhs.get_light_info().get_val()) {
        return false;
    }

    if (lhs._material_ability.get_val() < rhs._material_ability.get_val()) {
        return true;
    }
    else if (lhs._material_ability.get_val() > rhs._material_ability.get_val()) {
        return false;
    }

    if (lhs._custom_shader_desc < rhs._custom_shader_desc) {
        return true;
    }
    else if (rhs._custom_shader_desc < lhs._custom_shader_desc) {
        return false;
    }

    if (lhs._sample_count < rhs._sample_count) {
        return true;
    }
    else if (lhs._sample_count > rhs._sample_count) {
        return false;
    }

    if (lhs._color_attachment_count < rhs._color_attachment_count) {
        return true;
    }
    else if (lhs._color_attachment_count > rhs._color_attachment_count) {
        return false;
    }

    if (lhs.get_attrs() < rhs.get_attrs()) {
        return true;
    }
    else if (lhs.get_attrs() > rhs.get_attrs()) {
        return false;
    }

    return false;
}

bool LightInfo::has_light() {
    return (directional_light_count > 0) || (spot_light_count > 0) || (point_light_count > 0);
}

PipelineFeature::PipelineFeature(LightInfo light_info, std::shared_ptr<sg::Material> material,
                std::vector<std::vector<sg::VertexAttribute>> vtx_attrs,
                rhi::SampleCount sample_count, uint32_t color_attachment_count) :
                            _light_info(light_info), _vtx_attrs(vtx_attrs),
                            _sample_count(sample_count),
                            _color_attachment_count(color_attachment_count){
    if (material) {
        _material_ability = material->get_ability();
        if (material->is_custom()) {
            _custom_shader_desc = material->get_shader_desc();
        }
    }
}




