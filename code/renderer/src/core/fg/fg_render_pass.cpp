#include <core/fg/fg_render_pass.h>
#include <core/fg/frame_graph.h>
#include <core/pipeline_manager.h>
#include <core/renderers/render_pass_module.h>
#include <assert.h>
#include <algorithm>

using namespace zr::core;

bool FgRenderPass::add_color_input(const std::string& name) {
    if (!_fg->contains_tex_res(name)) {
        return false;
    }
    auto tex_res = _fg->get_tex_res(name);
    _color_inputs.emplace_back(name);
    _inputs.emplace_back(name);
    tex_res->add_read_pass(get_name());
    tex_res->add_img_usage(static_cast<uint64_t>(rhi::TextureCreateFlagBit::InputAttachmentRead));
    return true;
}

void FgRenderPass::add_color_output(const std::string &output_name, const rhi::AttachmentInfo &attachment_info) {
    std::string name = output_name;
    assert(_fg->contains_tex_res(name) == false);
    auto tex = _fg->get_tex_res(name);

    tex->add_img_usage(static_cast<uint64_t>(rhi::TextureCreateFlagBit::RenderTargetable));
    tex->set_attachment_info(attachment_info);
    _color_outputs.emplace_back(name);
    tex->set_write_pass(get_name());
}

FgRenderPass::~FgRenderPass() = default;

void FgRenderPass::add_reslove_output(const std::string &name, const rhi::AttachmentInfo &attachment_info) {
    assert(_fg->contains_tex_res(name) == false);
    auto tex = _fg->get_tex_res(name);
    _resloved_outputs.emplace_back(name);
    tex->add_img_usage(rhi::TextureCreateFlagBit::RenderTargetable | 0);
    tex->set_attachment_info(attachment_info);
    tex->set_write_pass(get_name());
}

bool FgRenderPass::add_depth_stencil_input(const std::string& name) {
    if (!_fg->contains_tex_res(name)) {
        return false;
    }
    _depth_stencil_inputs.emplace_back(name);
    _inputs.emplace_back(name);
    auto tex_res = _fg->get_tex_res(name);
    tex_res->add_read_pass(get_name());
    tex_res->add_img_usage(static_cast<uint64_t>(rhi::TextureCreateFlagBit::InputAttachmentRead));
    return true;
}

void FgRenderPass::add_depth_stencil_output(const std::string &name, const rhi::AttachmentInfo &attachment_info) {
    assert(_fg->contains_tex_res(name) == false);
    auto tex = _fg->get_tex_res(name);
    tex->add_img_usage(rhi::TextureCreateFlagBit::DepthStencilTargetable | 0);
    tex->set_attachment_info(attachment_info);
    _depth_stencil_outputs.emplace_back(name);
    tex->set_write_pass(get_name());
}

bool FgRenderPass::add_texture_sample(const std::string& name) {
    if (!_fg->contains_tex_res(name)) {
        return false;
    }
    auto tex_res = _fg->get_tex_res(name);
    tex_res->add_img_usage(rhi::TextureCreateFlagBit::ShaderResource | 0);
    _texture_samples.emplace_back(name);
    _inputs.emplace_back(name);
    tex_res->add_read_pass(get_name());
    return true;
}

std::unordered_set<std::string> FgRenderPass::get_outputs() const {
    std::unordered_set<std::string> outputs;
    auto &resloved_outputs = get_resloved_outputs();
    outputs.insert(resloved_outputs.begin(), resloved_outputs.end());
    auto &color_outputs = get_color_outputs();
    outputs.insert(color_outputs.begin(), color_outputs.end());
    auto &depth_stencil_outputs = get_depth_stencil_outputs();
    outputs.insert(depth_stencil_outputs.begin(), depth_stencil_outputs.end());
    return outputs;
}

void FgRenderPass::prepare(const PassResources& res, const RenderFrameContext& ctx) {
    if (_module) {
        _module->prepare(ctx, *this, res);
    }
}

void FgRenderPass::execute(const PassResources& res, const RenderFrameContext& ctx) {
    if (_module) {
        _module->execute(ctx, *this, res);
    }
}

void FgRenderPass::set_module(std::shared_ptr<RenderPassModule> module) {
    _module = std::move(module);
    _pipeline_mgr.reset();
    _gpu_state = PassGpuState{};
}

std::shared_ptr<PipelineManager> FgRenderPass::get_or_create_pipeline_manager(rhi::RHI& rhi) {
    if (!_pipeline_mgr && _module) {
        _pipeline_mgr = std::make_shared<PipelineManager>(rhi);
        _pipeline_mgr->set_pipeline_create(_module->get_pipeline_creator());
    }
    return _pipeline_mgr;
}

rhi::SampleCount FgRenderPass::get_sample_count() {
    if (_color_outputs.size() > 0) {
        return _fg->get_tex_res(*_color_outputs.begin())->get_attachment_info().samples;
    }
    return rhi::SampleCount::SC_COUNT_1;
}

rhi::Extent2D FgRenderPass::get_display_size() {
    if (_color_outputs.size() > 0) {
        auto& attach_info =  _fg->get_tex_res(*_color_outputs.begin())->get_attachment_info();
        return rhi::Extent2D {attach_info.width, attach_info.height};
    }
    auto& attach_info =  _fg->get_tex_res(*_depth_stencil_outputs.begin())->get_attachment_info();
    return rhi::Extent2D {attach_info.width, attach_info.height};
}

std::vector<rhi::TextureRef> FgRenderPass::get_color_output_textures() {
    std::vector<rhi::TextureRef> textures;
    if (!_fg) return textures;
    for (auto& name : _color_outputs) {
        textures.push_back(_fg->get_texture_handle(name));
    }
    return textures;
}
