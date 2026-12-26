#include <core/fg/frame_graph.h>
#include <core/render_cache.h>
#include <core/renderers/render_pass_module.h>
#include <rhi/rhi.h>
#include <rhi/rhi_resource.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

using namespace zr::core;

namespace {

bool is_sampled_in_passes(const std::unordered_set<std::string>& read_resources,
                          const std::string& name) {
    return read_resources.find(name) != read_resources.end();
}

std::string make_texture_key(const rhi::TextureCreateInfo& ci) {
    std::ostringstream ss;
    ss << ci.width << 'x' << ci.height << 'x' << ci.depth
       << ':' << ci.mip_num << ':' << ci.layer_num
       << ':' << static_cast<int>(ci.type)
       << ':' << static_cast<int>(ci.format)
       << ':' << static_cast<int>(ci.samples)
       << ':' << ci.flags;
    return ss.str();
}

} // namespace

RenderGraph::RenderGraph(rhi::RHI& rhi)
    : _rhi(&rhi), _need_bake(true) {
    _frames_in_flight = std::max(1u, rhi.frames_in_flight());
}

RenderGraph::~RenderGraph() {
    reset();
}

void RenderGraph::destroy_gpu_resources() {
    _slot_render_targets.clear();
    _swapchain_render_targets.clear();
    _resource_views.clear();
    for (auto& pool : _pools) {
        pool.textures.clear();
    }
    _slot_layouts.clear();
}

void RenderGraph::reset() {
    destroy_gpu_resources();
    _tex_res_map.clear();
    _render_pass_map.clear();
    _ordered_passes.clear();
    _pass_dependencies.clear();
    _resource_to_image.clear();
    _image_plans.clear();
    _pools.clear();
    _pass_plans.clear();
    _swapchain_pass_name.clear();
    _swapchain_pass_names.clear();
    _swapchain_texture_override.reset();
    _need_bake = true;
    _compiled = false;
}

bool RenderGraph::contains_tex_res(const std::string& name) const {
    return _tex_res_map.find(name) != _tex_res_map.end();
}

std::shared_ptr<FgRenderTextureResource> RenderGraph::get_tex_res(const std::string& name) {
    auto it = _tex_res_map.find(name);
    if (it == _tex_res_map.end()) {
        it = _tex_res_map.insert(
            std::make_pair(name, std::make_shared<FgRenderTextureResource>(name))).first;
    }
    return it->second;
}

std::shared_ptr<FgRenderPass> RenderGraph::add_pass(const std::string& pass_name, bool is_swapchain) {
    auto it = _render_pass_map.find(pass_name);
    if (it == _render_pass_map.end()) {
        it = _render_pass_map.insert(
            std::make_pair(pass_name, std::make_shared<FgRenderPass>(this, pass_name))).first;
    }
    if (is_swapchain) {
        _swapchain_pass_name = pass_name;
        _swapchain_pass_names.insert(pass_name);
    }
    _need_bake = true;
    _compiled = false;
    return it->second;
}

void RenderGraph::bake() {
    if (!_need_bake && _compiled) {
        return;
    }
    if (!_rhi) {
        if (bake_cpu()) {
            _need_bake = false;
        }
        return;
    }
    destroy_gpu_resources();
    if (!bake_cpu()) {
        _need_bake = true;
        return;
    }
    if (!create_gpu_resources()) {
        _need_bake = true;
        return;
    }
    _need_bake = false;
}

bool RenderGraph::bake_cpu() {
    if (!compile_cpu()) {
        _compiled = false;
        return false;
    }
    return true;
}

bool RenderGraph::compile_cpu() {
    _image_plans.clear();
    _pools.clear();
    _pass_plans.clear();
    _resource_to_image.clear();
    _pass_dependencies.clear();

    if (!order_passes()) {
        return false;
    }
    if (!cull_passes()) {
        _ordered_passes.clear();
        return false;
    }
    compute_texture_lifetimes();
    build_resource_plans();
    if (!build_pool_plans()) {
        _ordered_passes.clear();
        return false;
    }
    if (!build_pass_plans()) {
        _ordered_passes.clear();
        return false;
    }
    _compiled = true;
    return true;
}

bool RenderGraph::order_passes() {
    _ordered_passes.clear();
    _pass_dependencies.clear();

    for (auto& pair : _render_pass_map) {
        const std::string& pass_name = pair.first;
        auto& pass = pair.second;
        std::unordered_set<std::string> deps;

        for (const auto& input : pass->get_inputs()) {
            auto tex_it = _tex_res_map.find(input);
            if (tex_it == _tex_res_map.end()) {
                continue;
            }
            const std::string& write_pass = tex_it->second->get_write_pass();
            if (!write_pass.empty() && write_pass != pass_name &&
                _render_pass_map.find(write_pass) != _render_pass_map.end()) {
                deps.insert(write_pass);
            }
        }
        _pass_dependencies.insert({pass_name, deps});
    }

    std::unordered_map<std::string, uint32_t> indegree;
    std::unordered_map<std::string, std::vector<std::string>> dependents;
    for (auto& pair : _render_pass_map) {
        indegree[pair.first] = 0;
    }
    for (const auto& dep_pair : _pass_dependencies) {
        for (const auto& dep : dep_pair.second) {
            indegree[dep_pair.first]++;
            dependents[dep].push_back(dep_pair.first);
        }
    }

    std::set<std::string> ready;
    for (const auto& pair : indegree) {
        if (pair.second == 0) {
            ready.insert(pair.first);
        }
    }

    while (!ready.empty()) {
        std::string pass_name = *ready.begin();
        ready.erase(ready.begin());
        _ordered_passes.emplace_back(pass_name);
        for (const auto& dependent : dependents[pass_name]) {
            if (--indegree[dependent] == 0) {
                ready.insert(dependent);
            }
        }
    }

    if (_ordered_passes.size() != _render_pass_map.size()) {
        _ordered_passes.clear();
        return false;
    }
    return true;
}

bool RenderGraph::cull_passes() {
    if (_render_pass_map.empty()) {
        _ordered_passes.clear();
        return true;
    }

    std::unordered_set<std::string> roots;
    if (!_swapchain_pass_name.empty() &&
        _render_pass_map.find(_swapchain_pass_name) != _render_pass_map.end()) {
        roots.insert(_swapchain_pass_name);
    } else {
        std::unordered_map<std::string, uint32_t> consumers;
        for (const auto& pass_pair : _render_pass_map) {
            for (const auto& input : pass_pair.second->get_inputs()) {
                auto tex_it = _tex_res_map.find(input);
                if (tex_it == _tex_res_map.end()) {
                    continue;
                }
                const std::string& writer = tex_it->second->get_write_pass();
                if (!writer.empty() && writer != pass_pair.first) {
                    consumers[writer]++;
                }
            }
        }
        for (const auto& pass_pair : _render_pass_map) {
            if (consumers[pass_pair.first] == 0) {
                roots.insert(pass_pair.first);
            }
        }
    }
    if (roots.empty()) {
        return false;
    }

    std::unordered_set<std::string> reachable;
    std::vector<std::string> stack(roots.begin(), roots.end());
    while (!stack.empty()) {
        std::string name = stack.back();
        stack.pop_back();
        if (!reachable.insert(name).second) {
            continue;
        }
        auto dep_it = _pass_dependencies.find(name);
        if (dep_it == _pass_dependencies.end()) {
            continue;
        }
        for (const auto& dep : dep_it->second) {
            if (reachable.find(dep) == reachable.end()) {
                stack.push_back(dep);
            }
        }
    }

    std::vector<std::string> filtered;
    filtered.reserve(_ordered_passes.size());
    for (const auto& pass_name : _ordered_passes) {
        if (reachable.find(pass_name) != reachable.end()) {
            filtered.push_back(pass_name);
        }
    }
    _ordered_passes = std::move(filtered);
    return true;
}

void RenderGraph::compute_texture_lifetimes() {
    std::unordered_map<std::string, uint16_t> pass_index_map;
    for (uint16_t i = 0; i < _ordered_passes.size(); i++) {
        pass_index_map[_ordered_passes[i]] = i;
    }

    for (auto& pair : _tex_res_map) {
        auto& tex_res = pair.second;
        tex_res->set_first_pass_idx(UINT16_MAX);
        tex_res->set_last_pass_idx(0);
    }

    for (uint16_t i = 0; i < _ordered_passes.size(); i++) {
        auto& pass = _render_pass_map[_ordered_passes[i]];
        for (const auto& output : pass->get_outputs()) {
            auto it = _tex_res_map.find(output);
            if (it == _tex_res_map.end()) continue;
            auto& tex_res = it->second;
            if (i < tex_res->get_first_pass_idx()) {
                tex_res->set_first_pass_idx(i);
            }
            if (i > tex_res->get_last_pass_idx()) {
                tex_res->set_last_pass_idx(i);
            }
        }
        for (const auto& input : pass->get_inputs()) {
            auto it = _tex_res_map.find(input);
            if (it == _tex_res_map.end()) continue;
            auto& tex_res = it->second;
            if (i > tex_res->get_last_pass_idx()) {
                tex_res->set_last_pass_idx(i);
            }
        }
    }

    for (auto& pair : _tex_res_map) {
        auto& tex_res = pair.second;
        if (tex_res->get_first_pass_idx() == UINT16_MAX) {
            const auto& write_pass = tex_res->get_write_pass();
            auto fit = pass_index_map.find(write_pass);
            if (fit != pass_index_map.end()) {
                tex_res->set_first_pass_idx(fit->second);
            }
        }
        if (tex_res->get_last_pass_idx() < tex_res->get_first_pass_idx()) {
            tex_res->set_last_pass_idx(tex_res->get_first_pass_idx());
        }
    }
}

void RenderGraph::build_resource_plans() {
    struct ResourceTemp {
        rhi::AttachmentInfo info;
        rhi::TextureCreateFlags usage{0};
        bool sampled{false};
        bool swapchain_import{false};
    };
    std::unordered_map<std::string, ResourceTemp> resources;
    std::unordered_map<std::string, rhi::TextureCreateFlags> resource_usage;

    std::shared_ptr<FgRenderPass> swapchain_pass;
    auto swapchain_it = _render_pass_map.find(_swapchain_pass_name);
    if (swapchain_it != _render_pass_map.end()) {
        swapchain_pass = swapchain_it->second;
    }
    std::unordered_set<std::string> swapchain_outputs;
    if (swapchain_pass) {
        for (const auto& name : swapchain_pass->get_color_outputs()) {
            swapchain_outputs.insert(name);
        }
        for (const auto& name : swapchain_pass->get_resloved_outputs()) {
            swapchain_outputs.insert(name);
        }
        for (const auto& name : swapchain_pass->get_depth_stencil_outputs()) {
            swapchain_outputs.insert(name);
        }
    }

    for (const auto& pass_name : _ordered_passes) {
        auto& pass = _render_pass_map[pass_name];
        std::unordered_set<std::string> color_outputs(pass->get_color_outputs().begin(),
                                                      pass->get_color_outputs().end());
        std::unordered_set<std::string> resolve_outputs(pass->get_resloved_outputs().begin(),
                                                        pass->get_resloved_outputs().end());
        std::unordered_set<std::string> depth_outputs(pass->get_depth_stencil_outputs().begin(),
                                                      pass->get_depth_stencil_outputs().end());
        for (const auto& name : pass->get_outputs()) {
            auto tex_it = _tex_res_map.find(name);
            if (tex_it == _tex_res_map.end()) continue;
            auto& temp = resources[name];
            temp.info = tex_it->second->get_attachment_info();
            temp.usage |= tex_it->second->get_img_usage();
            if (color_outputs.count(name) || resolve_outputs.count(name)) {
                temp.usage |= rhi::TextureCreateFlagBit::RenderTargetable;
            } else if (depth_outputs.count(name)) {
                temp.usage |= rhi::TextureCreateFlagBit::DepthStencilTargetable;
            }
            temp.swapchain_import = swapchain_outputs.count(name) > 0;
        }
        for (const auto& name : pass->get_inputs()) {
            auto tex_it = _tex_res_map.find(name);
            if (tex_it == _tex_res_map.end()) continue;
            auto& temp = resources[name];
            temp.usage |= tex_it->second->get_img_usage();
            temp.usage |= rhi::TextureCreateFlagBit::ShaderResource;
            temp.sampled = true;
        }
        for (const auto& name : pass->get_color_inputs()) {
            auto tex_it = _tex_res_map.find(name);
            if (tex_it == _tex_res_map.end()) continue;
            auto& temp = resources[name];
            temp.usage |= tex_it->second->get_img_usage();
            temp.sampled = true;
        }
        for (const auto& name : pass->get_depth_stencil_inputs()) {
            auto tex_it = _tex_res_map.find(name);
            if (tex_it == _tex_res_map.end()) continue;
            auto& temp = resources[name];
            temp.usage |= tex_it->second->get_img_usage();
            temp.sampled = true;
        }
        for (const auto& name : pass->get_texture_samples()) {
            auto tex_it = _tex_res_map.find(name);
            if (tex_it == _tex_res_map.end()) continue;
            auto& temp = resources[name];
            temp.usage |= tex_it->second->get_img_usage();
            temp.usage |= rhi::TextureCreateFlagBit::ShaderResource;
            temp.sampled = true;
        }
    }

    _image_plans.clear();
    _resource_to_image.clear();

    for (const auto& res_pair : resources) {
        const std::string& res_name = res_pair.first;
        const ResourceTemp& temp = res_pair.second;
        auto tex_it = _tex_res_map.find(res_name);
        if (tex_it == _tex_res_map.end()) continue;
        auto& tex_res = tex_it->second;
        std::string img_name = temp.info.img_name.empty()
            ? res_name : temp.info.img_name;
        _resource_to_image[res_name] = img_name;

        auto plan_it = _image_plans.find(img_name);
        if (plan_it == _image_plans.end()) {
            ImagePlan plan;
            plan.img_name = img_name;
            plan.attachment_info = temp.info;
            plan.resource_names.push_back(res_name);
            plan.swapchain_import = temp.swapchain_import;
            plan.sampled = temp.sampled;
            plan.first_pass = tex_res->get_first_pass_idx();
            plan.last_pass = tex_res->get_last_pass_idx();
            plan_it = _image_plans.insert(std::make_pair(img_name, std::move(plan))).first;
        } else {
            ImagePlan& plan = plan_it->second;
            auto& merged = plan.attachment_info;
            if (merged.fmt != temp.info.fmt || merged.samples != temp.info.samples) {
                // Incompatible shared image declarations: keep the first format so
                // the failure is surfaced by validation rather than silently aliasing.
            } else {
                merged.width = std::max(merged.width, temp.info.width);
                merged.height = std::max(merged.height, temp.info.height);
                merged.depth = std::max(merged.depth, temp.info.depth);
                merged.layer = std::max(merged.layer, temp.info.layer);
                merged.level = std::max(merged.level, temp.info.level);
                merged.layer_num = std::max(merged.layer_num, temp.info.layer_num);
                merged.mip_num = std::max(merged.mip_num, temp.info.mip_num);
                if (temp.info.type != rhi::TextureType::Texture2D) {
                    merged.type = temp.info.type;
                }
                // Merge layer ranges so the shared image always covers every
                // declared layer (layer is the base layer, layer_num total).
                merged.layer_num = std::max<uint16_t>(
                    merged.layer_num, static_cast<uint16_t>(merged.layer + 1));
            }
            merged.img_usage |= temp.info.img_usage;
            plan.resource_names.push_back(res_name);
            plan.sampled = plan.sampled || temp.sampled;
            plan.swapchain_import = plan.swapchain_import || temp.swapchain_import;
            plan.first_pass = std::min(plan.first_pass,
                static_cast<uint32_t>(tex_res->get_first_pass_idx()));
            plan.last_pass = std::max(plan.last_pass,
                static_cast<uint32_t>(tex_res->get_last_pass_idx()));
        }

        auto usage_it = resource_usage.find(img_name);
        if (usage_it == resource_usage.end()) {
            resource_usage[img_name] = temp.usage;
        } else {
            usage_it->second |= temp.usage;
        }
    }

    for (auto& plan_pair : _image_plans) {
        ImagePlan& plan = plan_pair.second;
        auto usage_it = resource_usage.find(plan.img_name);
        if (usage_it != resource_usage.end()) {
            plan.attachment_info.img_usage |= usage_it->second;
        }
        if (plan.sampled) {
            plan.attachment_info.img_usage |= rhi::TextureCreateFlagBit::ShaderResource;
        }
    }
}

bool RenderGraph::build_pool_plans() {
    _pools.clear();

    std::vector<ImagePlan*> ordered_plans;
    ordered_plans.reserve(_image_plans.size());
    for (auto& pair : _image_plans) {
        pair.second.pool_index = -1;
        if (!pair.second.swapchain_import) {
            ordered_plans.push_back(&pair.second);
        }
    }
    std::sort(ordered_plans.begin(), ordered_plans.end(),
        [](const ImagePlan* lhs, const ImagePlan* rhs) {
            if (lhs->first_pass != rhs->first_pass) {
                return lhs->first_pass < rhs->first_pass;
            }
            return lhs->img_name < rhs->img_name;
        });

    std::map<std::string, std::vector<std::pair<int, uint32_t>>> pools_by_key;
    for (ImagePlan* plan : ordered_plans) {
        const auto& info = plan->attachment_info;
        rhi::TextureCreateInfo ci;
        ci.width = static_cast<uint16_t>(info.width);
        ci.height = static_cast<uint16_t>(info.height);
        ci.depth = static_cast<uint16_t>(std::max<uint32_t>(info.depth, 1));
        ci.mip_num = static_cast<uint16_t>(std::max<uint32_t>(
            1, std::max<uint32_t>(info.mip_num, info.level + 1)));
        ci.layer_num = static_cast<uint16_t>(std::max<uint32_t>(
            1, std::max<uint32_t>(info.layer_num, info.layer + 1)));
        ci.format = info.fmt;
        ci.type = info.type;
        if (ci.type == rhi::TextureType::Texture2D && ci.layer_num > 1) {
            ci.type = rhi::TextureType::Texture2DArray;
        }
        if (ci.type == rhi::TextureType::TextureCube) {
            ci.layer_num = 6;
        } else if (ci.type == rhi::TextureType::TextureCubeArray) {
            // Graph declarations address individual faces, so normalize the
            // required array size up to a multiple of six layers.
            const uint32_t required = std::max<uint32_t>(
                1, std::max<uint32_t>(info.layer_num, info.layer + 1));
            ci.layer_num = static_cast<uint16_t>(((required + 5) / 6) * 6);
        }
        ci.flags = info.img_usage;
        if (ci.type == rhi::TextureType::TextureCube ||
            ci.type == rhi::TextureType::TextureCubeArray) {
            // Graph-declared attachment dimensions for cube targets are face
            // dimensions, not the legacy 4x3 cross-image layout.
            ci.flags |= rhi::TextureCreateFlagBit::CubeFaceDimensions;
        }
        ci.samples = info.samples;
        if (plan->sampled) {
            ci.flags |= rhi::TextureCreateFlagBit::ShaderResource;
        }

        if (ci.width == 0 || ci.height == 0 || ci.format == rhi::ColorFormat::None) {
            return false;
        }

        const std::string key = make_texture_key(ci);
        auto& group = pools_by_key[key];
        int chosen = -1;
        for (auto& entry : group) {
            if (entry.second < plan->first_pass) {
                chosen = entry.first;
                entry.second = plan->last_pass;
                break;
            }
        }
        if (chosen < 0) {
            chosen = static_cast<int>(_pools.size());
            PoolPlan pool;
            pool.create_info = ci;
            _pools.push_back(std::move(pool));
            group.emplace_back(chosen, plan->last_pass);
        }
        plan->pool_index = chosen;
    }
    return true;
}

bool RenderGraph::build_pass_plans() {
    _pass_plans.clear();

    std::unordered_set<std::string> read_resources;
    for (const auto& pass_name : _ordered_passes) {
        auto& pass = _render_pass_map[pass_name];
        for (const auto& input : pass->get_inputs()) {
            read_resources.insert(input);
        }
    }

    struct AttachmentFinal {
        std::vector<rhi::TextureLayout> color;
        std::vector<rhi::TextureLayout> resolve;
        rhi::TextureLayout depth{rhi::TextureLayout::Undefined};
    };
    std::unordered_map<std::string, AttachmentFinal> finals;

    auto final_for_resource = [&](const std::string& resource, bool is_depth,
                                  bool is_swapchain_output) {
        if (is_swapchain_output) {
            return rhi::TextureLayout::Present;
        }
        if (is_sampled_in_passes(read_resources, resource)) {
            return rhi::TextureLayout::ShaderReadOnly;
        }
        return is_depth ? rhi::TextureLayout::DepthStencilAttachment
                        : rhi::TextureLayout::ColorAttachment;
    };

    for (const auto& pass_name : _ordered_passes) {
        auto& pass = _render_pass_map[pass_name];
        PassPlan plan;
        plan.name = pass_name;
        plan.is_swapchain = pass_name == _swapchain_pass_name;
        plan.color_resources = pass->get_color_outputs();
        plan.resolve_resources = pass->get_resloved_outputs();
        plan.depth_resources = pass->get_depth_stencil_outputs();
        plan.input_resources = pass->get_inputs();

        if (plan.resolve_resources.size() > plan.color_resources.size()) {
            return false;
        }

        auto tex_it = _tex_res_map.find(plan.color_resources.empty()
            ? std::string() : plan.color_resources[0]);
        const bool swapchain_pass = plan.is_swapchain;

        AttachmentFinal final_layouts;
        for (size_t i = 0; i < plan.color_resources.size(); ++i) {
            const bool is_swapchain_output = swapchain_pass && i == 0;
            final_layouts.color.push_back(
                final_for_resource(plan.color_resources[i], false, is_swapchain_output));
        }
        for (size_t i = 0; i < plan.resolve_resources.size(); ++i) {
            final_layouts.resolve.push_back(
                final_for_resource(plan.resolve_resources[i], false, false));
        }
        if (!plan.depth_resources.empty()) {
            final_layouts.depth =
                final_for_resource(plan.depth_resources[0], true, false);
        }
        finals[pass_name] = final_layouts;
        _pass_plans[pass_name] = plan;
    }

    // Two passes of layout simulation produce steady-state initial layouts even
    // for persistent resources reused with LOAD across frames.
    std::vector<rhi::TextureLayout> state(_pools.size(), rhi::TextureLayout::Undefined);
    for (int iteration = 0; iteration < 2; ++iteration) {
        for (const auto& pass_name : _ordered_passes) {
            PassPlan& plan = _pass_plans[pass_name];
            auto& pass = _render_pass_map[pass_name];
            const auto& final_layouts = finals[pass_name];

            plan.color_initial_layouts.resize(plan.color_resources.size());
            plan.color_final_layouts = final_layouts.color;
            for (size_t i = 0; i < plan.color_resources.size(); ++i) {
                const bool swapchain_output = plan.is_swapchain && i == 0;
                const std::string& resource = plan.color_resources[i];
                auto img_it = _resource_to_image.find(resource);
                int pool = -1;
                if (img_it != _resource_to_image.end()) {
                    auto plan_it = _image_plans.find(img_it->second);
                    if (plan_it != _image_plans.end()) {
                        pool = plan_it->second.pool_index;
                    }
                }
                auto tex_it2 = _tex_res_map.find(resource);
                rhi::AttachmentLoadOp load_op = rhi::AttachmentLoadOp::ALO_CLEAR;
                if (tex_it2 != _tex_res_map.end()) {
                    load_op = tex_it2->second->get_attachment_info().load_op;
                }
                rhi::TextureLayout initial = rhi::TextureLayout::Undefined;
                if (load_op == rhi::AttachmentLoadOp::ALO_LOAD && pool >= 0) {
                    initial = state[pool];
                }
                if (swapchain_output) {
                    initial = rhi::TextureLayout::Undefined;
                }
                plan.color_initial_layouts[i] = initial;
                if (pool >= 0) {
                    state[pool] = plan.color_final_layouts[i];
                }
            }

            plan.resolve_initial_layouts.resize(plan.resolve_resources.size());
            plan.resolve_final_layouts = final_layouts.resolve;
            for (size_t i = 0; i < plan.resolve_resources.size(); ++i) {
                const std::string& resource = plan.resolve_resources[i];
                auto img_it = _resource_to_image.find(resource);
                int pool = -1;
                if (img_it != _resource_to_image.end()) {
                    auto plan_it = _image_plans.find(img_it->second);
                    if (plan_it != _image_plans.end()) {
                        pool = plan_it->second.pool_index;
                    }
                }
                auto tex_it2 = _tex_res_map.find(resource);
                rhi::AttachmentLoadOp load_op = rhi::AttachmentLoadOp::ALO_CLEAR;
                if (tex_it2 != _tex_res_map.end()) {
                    load_op = tex_it2->second->get_attachment_info().load_op;
                }
                rhi::TextureLayout initial = rhi::TextureLayout::Undefined;
                if (load_op == rhi::AttachmentLoadOp::ALO_LOAD && pool >= 0) {
                    initial = state[pool];
                }
                plan.resolve_initial_layouts[i] = initial;
                if (pool >= 0) {
                    state[pool] = plan.resolve_final_layouts[i];
                }
            }

            if (!plan.depth_resources.empty()) {
                const std::string& resource = plan.depth_resources[0];
                auto img_it = _resource_to_image.find(resource);
                int pool = -1;
                if (img_it != _resource_to_image.end()) {
                    auto plan_it = _image_plans.find(img_it->second);
                    if (plan_it != _image_plans.end()) {
                        pool = plan_it->second.pool_index;
                    }
                }
                auto tex_it2 = _tex_res_map.find(resource);
                rhi::AttachmentLoadOp load_op = rhi::AttachmentLoadOp::ALO_CLEAR;
                if (tex_it2 != _tex_res_map.end()) {
                    load_op = tex_it2->second->get_attachment_info().load_op;
                }
                rhi::TextureLayout initial = rhi::TextureLayout::Undefined;
                if (load_op == rhi::AttachmentLoadOp::ALO_LOAD && pool >= 0) {
                    initial = state[pool];
                }
                plan.depth_initial_layout = initial;
                plan.depth_final_layout = final_layouts.depth;
                if (pool >= 0) {
                    state[pool] = plan.depth_final_layout;
                }
            } else {
                plan.depth_initial_layout = rhi::TextureLayout::Undefined;
                plan.depth_final_layout = rhi::TextureLayout::Undefined;
            }

            (void)pass;
        }
    }

    return true;
}

bool RenderGraph::create_gpu_resources() {
    if (!_rhi) {
        return false;
    }
    _frames_in_flight = std::max(1u, _rhi->frames_in_flight());
    destroy_gpu_resources();

    for (auto& pool : _pools) {
        pool.textures.resize(_frames_in_flight);
        for (uint32_t slot = 0; slot < _frames_in_flight; ++slot) {
            pool.textures[slot] = _rhi->create_texture(pool.create_info);
            if (!pool.textures[slot]) {
                destroy_gpu_resources();
                return false;
            }
        }
    }
    _slot_layouts.assign(_frames_in_flight,
        std::vector<rhi::TextureLayout>(_pools.size(), rhi::TextureLayout::Undefined));
    return true;
}

rhi::TextureRef RenderGraph::get_texture_for_resource(const std::string& resource_name,
                                                        uint32_t slot) {
    auto map_it = _resource_to_image.find(resource_name);
    if (map_it == _resource_to_image.end()) {
        return nullptr;
    }
    auto plan_it = _image_plans.find(map_it->second);
    if (plan_it == _image_plans.end()) {
        return nullptr;
    }
    const ImagePlan& plan = plan_it->second;
    if (plan.swapchain_import) {
        if (_swapchain_texture_override) {
            return _swapchain_texture_override;
        }
        return _rhi ? _rhi->get_swapchain_texture() : nullptr;
    }
    if (plan.pool_index < 0 ||
        static_cast<size_t>(plan.pool_index) >= _pools.size()) {
        return nullptr;
    }
    const auto& textures = _pools[plan.pool_index].textures;
    if (textures.empty()) {
        return nullptr;
    }
    return textures[slot % textures.size()];
}

rhi::TextureViewRef RenderGraph::get_or_create_resource_view(
        const std::string& resource_name, uint32_t slot) {
    auto tex_it = _tex_res_map.find(resource_name);
    if (tex_it == _tex_res_map.end()) {
        return nullptr;
    }
    auto img_it = _resource_to_image.find(resource_name);
    if (img_it == _resource_to_image.end()) {
        return nullptr;
    }
    auto plan_it = _image_plans.find(img_it->second);
    if (plan_it == _image_plans.end() || plan_it->second.swapchain_import) {
        // Swapchain textures are wrapped per acquired image; let the backend
        // use the texture's default view rather than caching a stale view.
        return nullptr;
    }
    auto& per_slot = _resource_views[resource_name];
    if (per_slot.size() <= slot) {
        per_slot.resize(slot + 1);
    }
    if (per_slot[slot]) {
        return per_slot[slot];
    }
    rhi::TextureRef tex = get_texture_for_resource(resource_name, slot);
    if (!tex || !_rhi) {
        return nullptr;
    }
    const auto& info = tex_it->second->get_attachment_info();
    rhi::TextureViewCreateInfo view_ci{};
    view_ci.texture = tex;
    view_ci.base_mip_level = info.level;
    view_ci.mip_level_count = (info.level == 0 && info.mip_num > 1)
        ? std::max<uint32_t>(1, info.mip_num) : 1;
    view_ci.base_array_layer = info.layer;
    view_ci.array_layer_count = 1;
    auto view = _rhi->create_texture_view(view_ci);
    if (!view) {
        return nullptr;
    }
    per_slot[slot] = view;
    return view;
}

rhi::RenderTargetRef RenderGraph::get_or_create_render_target_impl(
        const PassPlan& pass_plan, uint32_t slot) {
    auto pass_it = _render_pass_map.find(pass_plan.name);
    if (pass_it == _render_pass_map.end()) {
        return nullptr;
    }
    auto& pass = pass_it->second;

    rhi::RenderTargetCreateInfo ci;
    ci.is_swapchain = pass_plan.is_swapchain;

    auto build_attachment = [&](const std::string& resource,
                                rhi::TextureLayout initial,
                                rhi::TextureLayout final_layout) {
        rhi::Attachment attachment;
        auto tex_it = _tex_res_map.find(resource);
        if (tex_it == _tex_res_map.end()) {
            return attachment;
        }
        attachment.first = tex_it->second->get_attachment_info();
        attachment.first.initial_layout = initial;
        attachment.first.final_layout = final_layout;
        attachment.second = get_texture_for_resource(resource, slot);
        attachment.first.view = get_or_create_resource_view(resource, slot);
        return attachment;
    };

    for (size_t i = 0; i < pass_plan.color_resources.size(); ++i) {
        auto attachment = build_attachment(pass_plan.color_resources[i],
            pass_plan.color_initial_layouts[i], pass_plan.color_final_layouts[i]);
        if (!attachment.second) {
            return nullptr;
        }
        ci.color_attachments.emplace_back(std::move(attachment));
    }

    if (!pass_plan.resolve_resources.empty()) {
        ci.resolve_attachments.resize(pass_plan.color_resources.size());
        for (size_t i = 0; i < pass_plan.resolve_resources.size(); ++i) {
            auto attachment = build_attachment(pass_plan.resolve_resources[i],
                pass_plan.resolve_initial_layouts[i],
                pass_plan.resolve_final_layouts[i]);
            if (!attachment.second) {
                return nullptr;
            }
            ci.resolve_attachments[i] = std::move(attachment);
        }
    }

    if (!pass_plan.depth_resources.empty()) {
        auto attachment = build_attachment(pass_plan.depth_resources[0],
            pass_plan.depth_initial_layout, pass_plan.depth_final_layout);
        if (!attachment.second) {
            return nullptr;
        }
        ci.depth_attachment = std::move(attachment);
    }

    return _rhi->create_render_target(ci);
}

std::shared_ptr<rhi::RenderTarget> RenderGraph::get_or_create_render_target(
        const PassPlan& pass_plan, uint32_t slot) {
    if (pass_plan.is_swapchain) {
        const uint32_t image_index = _rhi ? _rhi->current_image_index() : 0;
        auto& targets = _swapchain_render_targets[pass_plan.name];
        auto it = targets.find(image_index);
        if (it != targets.end()) {
            return it->second;
        }
        auto target = get_or_create_render_target_impl(pass_plan, slot);
        if (target) {
            targets.insert(std::make_pair(image_index, target));
        }
        return target;
    }

    auto& targets = _slot_render_targets[pass_plan.name];
    if (targets.size() < _frames_in_flight) {
        targets.resize(_frames_in_flight);
    }
    if (!targets[slot]) {
        targets[slot] = get_or_create_render_target_impl(pass_plan, slot);
    }
    return targets[slot];
}

void RenderGraph::execute(const RenderWorld& world, RenderResourceRegistry& registry,
                          const CameraInfo* camera_info, uint32_t frame_id,
                          const rhi::Viewport& output_viewport,
                          rhi::RenderTargetRef output_target) {
    if (!_rhi) {
        return;
    }
    if (_need_bake || !_compiled) {
        bake();
    }
    if (!_compiled || _pools.size() != 0 && _slot_layouts.empty()) {
        return;
    }

    const uint32_t frames = std::max(1u, _frames_in_flight);
    const uint32_t slot = _rhi->current_frame_index() % frames;
    if (_slot_layouts.size() != frames) {
        _slot_layouts.assign(frames,
            std::vector<rhi::TextureLayout>(_pools.size(), rhi::TextureLayout::Undefined));
    }

    RenderFrameContext ctx;
    ctx.rhi = _rhi;
    ctx.registry = &registry;
    ctx.world = &world;
    ctx.camera_info = camera_info;
    ctx.frame_id = frame_id;
    ctx.viewport = output_viewport;
    const auto swapchain_info = _rhi->get_swapchain_info();
    ctx.graph_width = swapchain_info.width;
    ctx.graph_height = swapchain_info.height;

    for (const auto& pass_name : _ordered_passes) {
        auto pass_it = _render_pass_map.find(pass_name);
        auto plan_it = _pass_plans.find(pass_name);
        if (pass_it == _render_pass_map.end() || plan_it == _pass_plans.end()) {
            continue;
        }
        auto& pass = pass_it->second;
        const PassPlan& plan = plan_it->second;

        PassResources res;
        for (const auto& input : pass->get_inputs()) {
            auto tex_it = _tex_res_map.find(input);
            if (tex_it == _tex_res_map.end()) continue;
            auto tex = get_texture_for_resource(input, slot);
            if (!tex) continue;

            auto img_it = _resource_to_image.find(input);
            if (img_it != _resource_to_image.end()) {
                auto image_it = _image_plans.find(img_it->second);
                if (image_it != _image_plans.end() && !image_it->second.swapchain_import &&
                    image_it->second.pool_index >= 0 &&
                    static_cast<size_t>(image_it->second.pool_index) < _slot_layouts[slot].size()) {
                    auto& layout = _slot_layouts[slot][image_it->second.pool_index];
                    if (layout != rhi::TextureLayout::ShaderReadOnly) {
                        _rhi->transition_texture(tex, layout, rhi::TextureLayout::ShaderReadOnly);
                        layout = rhi::TextureLayout::ShaderReadOnly;
                    }
                }
            }
            res.input_textures.emplace_back(tex);
            res.input_texture_views.emplace_back(
                get_or_create_resource_view(input, slot));
            res.input_attachment_infos.emplace_back(
                tex_it->second->get_attachment_info());
        }

        if (plan.is_swapchain && output_target) {
            res.render_target = output_target;
        } else {
            res.render_target = get_or_create_render_target(plan, slot);
        }

        ctx.pipeline_cache = _pipeline_cache;
        pass->prepare(res, ctx);
        // Passes may create resources (for example lookup textures) during
        // prepare; flush those uploads before recording the draw pass.
        _rhi->flush_uploads(false);

        if (res.render_target) {
            rhi::RenderPassParams params{};
            auto display_size = pass->get_display_size();
            params.vp.left = 0;
            params.vp.top = 0;
            params.vp.width = display_size.width;
            params.vp.height = display_size.height;
            if (plan.is_swapchain) {
                if (output_viewport.width > 0 && output_viewport.height > 0) {
                    params.vp = output_viewport;
                } else if (output_target) {
                    const auto target_extent = output_target->get_extent();
                    if (target_extent.width > 0 && target_extent.height > 0) {
                        params.vp.left = 0;
                        params.vp.top = 0;
                        params.vp.width = target_extent.width;
                        params.vp.height = target_extent.height;
                    }
                }
            }
            params.ci.color = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
            params.ci.depth = 1.0f;
            params.ci.stencil = 0;

            if (!plan.color_resources.empty()) {
                auto tex_it = _tex_res_map.find(plan.color_resources[0]);
                if (tex_it != _tex_res_map.end()) {
                    const auto& att = tex_it->second->get_attachment_info();
                    params.ci.color = att.color_clear_val;
                }
            }
            if (!plan.depth_resources.empty()) {
                auto tex_it = _tex_res_map.find(plan.depth_resources[0]);
                if (tex_it != _tex_res_map.end()) {
                    const auto& att = tex_it->second->get_attachment_info();
                    params.ci.depth = att.depth_clear_val;
                    params.ci.stencil = att.stencil_clear_val;
                }
            }

            if (auto module = pass->get_module()) {
                glm::vec4 resolved_clear_color;
                if (module->resolve_clear_color(world, resolved_clear_color)) {
                    params.ci.color = resolved_clear_color;
                }
            }

            _rhi->begin_render_pass(res.render_target, params);
        }

        pass->execute(res, ctx);

        if (res.render_target) {
            _rhi->end_render_pass();
        }

        auto update_layout = [&](const std::string& resource, rhi::TextureLayout final_layout) {
            auto map_it = _resource_to_image.find(resource);
            if (map_it == _resource_to_image.end()) return;
            auto image_it = _image_plans.find(map_it->second);
            if (image_it == _image_plans.end()) return;
            const int pool = image_it->second.pool_index;
            if (pool >= 0 && static_cast<size_t>(pool) < _slot_layouts[slot].size()) {
                _slot_layouts[slot][pool] = final_layout;
            }
        };
        for (size_t i = 0; i < plan.color_resources.size(); ++i) {
            update_layout(plan.color_resources[i], plan.color_final_layouts[i]);
        }
        for (size_t i = 0; i < plan.resolve_resources.size(); ++i) {
            update_layout(plan.resolve_resources[i], plan.resolve_final_layouts[i]);
        }
        if (!plan.depth_resources.empty()) {
            update_layout(plan.depth_resources[0], plan.depth_final_layout);
        }
    }
    _swapchain_texture_override.reset();
}

int RenderGraph::pool_index_for_image(const std::string& img_name) const {
    auto it = _image_plans.find(img_name);
    if (it == _image_plans.end()) {
        return -1;
    }
    return it->second.pool_index;
}

rhi::TextureRef RenderGraph::get_texture_handle(const std::string& tex_name) {
    if (!_rhi) {
        return nullptr;
    }
    const uint32_t slot = _rhi->current_frame_index() %
        std::max(1u, _frames_in_flight);
    return get_texture_for_resource(tex_name, slot);
}

rhi::TextureViewRef RenderGraph::get_texture_view_handle(const std::string& tex_name) {
    if (!_rhi) {
        return nullptr;
    }
    const uint32_t slot = _rhi->current_frame_index() %
        std::max(1u, _frames_in_flight);
    return get_or_create_resource_view(tex_name, slot);
}

void RenderGraph::set_swapchain_texture(rhi::TextureRef tex) {
    _swapchain_texture_override = std::move(tex);
}
