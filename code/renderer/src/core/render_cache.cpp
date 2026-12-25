#include <core/render_cache.h>

#include <core/buffer.h>
#include <core/descriptor.h>
#include <core/pipeline.h>
#include <scenegraph/scene.h>
#include <scenegraph/node.h>
#include <scenegraph/light_manager.h>
#include <scenegraph/components/light.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <scenegraph/components/skin.h>
#include <scenegraph/components/texture.h>
#include <scenegraph/components/transform.h>

#include <algorithm>
#include <cassert>
#include <cstring>
#include <iterator>
#include <unordered_set>

using namespace zr::sg;

namespace zr {
namespace core {

namespace {

void get_cube_face_offset(uint16_t size, uint8_t face, uint16_t& row_num, uint16_t& col_num) {
    row_num = 0;
    col_num = 0;
    switch (face) {
    case 0:  // x+
        row_num = size;
        col_num = size * 2;
        break;
    case 1:  // x-
        row_num = size;
        col_num = 0;
        break;
    case 2:  // y+
        row_num = 0;
        col_num = size;
        break;
    case 3:  // y-
        row_num = size * 2;
        col_num = size;
        break;
    case 5:  // z+
        row_num = size;
        col_num = size * 3;
        break;
    case 4:  // z-
        row_num = size;
        col_num = size;
        break;
    default:
        break;
    }
}

bool same_texture_create_info(const rhi::TextureCreateInfo& lhs,
                              const rhi::TextureCreateInfo& rhs) {
    return lhs.width == rhs.width &&
           lhs.height == rhs.height &&
           lhs.depth == rhs.depth &&
           lhs.mip_num == rhs.mip_num &&
           lhs.layer_num == rhs.layer_num &&
           lhs.type == rhs.type &&
           lhs.format == rhs.format &&
           lhs.flags == rhs.flags;
}

}  // namespace

struct RenderCache::Impl {
    struct DynamicMeshState {
        std::vector<rhi::BufferRef> vertex_buffers;
        rhi::BufferRef index_buffer;
        uint32_t vertex_capacity{0};
        uint32_t index_capacity{0};
        uint32_t vertex_size{0};
        bool uploaded{false};
    };

    struct MeshState {
        std::vector<rhi::BufferRef> vertex_buffers;
        rhi::BufferRef index_buffer;
        uint32_t vertex_capacity{0};
        uint32_t index_capacity{0};
        uint32_t vertex_size{0};
        bool uploaded{false};
        std::vector<DynamicMeshState> dynamic_slots;
    };

    struct TextureState {
        rhi::TextureRef texture;
        rhi::SampleStateRef sampler;
        rhi::TextureCreateInfo create_info;
        uint64_t object_id{0};
        uint32_t version{0};
        uint32_t active_idx{0};
        bool has_create_info{false};
        bool initialized{false};
    };

    struct NodeState {
        uint64_t node_id{0};
        std::shared_ptr<UniformBuffer> ubo;
        std::unordered_map<Pipeline*, std::shared_ptr<DescriptorSet>> descriptor_sets;
    };

    struct MaterialState {
        std::shared_ptr<UniformBuffer> pbr;
        std::shared_ptr<UniformBuffer> fragment;
        std::shared_ptr<UniformBuffer> custom;
    };

    struct SkinState {
        std::shared_ptr<UniformBuffer> palette;
    };

    struct LightState {
        std::vector<std::shared_ptr<UniformBuffer>> directional;
        std::shared_ptr<UniformBuffer> spot;
        std::shared_ptr<UniformBuffer> point;
        std::shared_ptr<UniformBuffer> vertex_info;
        std::shared_ptr<UniformBuffer> sh;
    };

    explicit Impl(rhi::RHI& rhi_in) : rhi(rhi_in) {}

    rhi::RHI& rhi;
    std::unordered_map<const sg::Mesh*, MeshState> meshes;
    std::unordered_map<const sg::Texture*, TextureState> textures;
    std::unordered_map<const sg::Node*, NodeState> nodes;
    std::unordered_map<const sg::Material*, MaterialState> materials;
    std::unordered_map<const sg::Skin*, SkinState> skins;
    LightState lights;

    void ensure_light_buffers() {
        if (lights.directional.empty()) {
            for (uint32_t i = 0; i < MAX_DIRECTIOANL_LIGHT_NUM; i++) {
                lights.directional.emplace_back(std::make_shared<UniformBuffer>(
                    rhi, 13, sizeof(DirectionalLight::DirectionalLightInfo)));
            }
        }
        if (!lights.spot) {
            lights.spot = std::make_shared<UniformBuffer>(
                rhi, 12, sizeof(SpotLight::SpotLightInfo) * MAX_SPOT_LIGHT_NUM);
        }
        if (!lights.point) {
            lights.point = std::make_shared<UniformBuffer>(
                rhi, 11, sizeof(PointLight::PointLightInfo) * MAX_POINT_LIGHT_NUM);
        }
        if (!lights.vertex_info) {
            const uint32_t count = MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM + 1;
            lights.vertex_info = std::make_shared<UniformBuffer>(
                rhi, 1, count * sizeof(glm::vec4));
        }
    }

    void ensure_sh_buffer() {
        if (!lights.sh) {
            lights.sh = std::make_shared<UniformBuffer>(rhi, 17, 9 * sizeof(glm::vec4));
        }
    }

    void update_static_mesh(sg::StaticMesh& mesh, MeshState& state) {
        if (state.uploaded) {
            return;
        }

        const auto& index_buffer = mesh.get_indice_mesh_buffer();
        if (index_buffer.ptr && index_buffer.len > 0) {
            rhi::BufferCreateInfo ci;
            ci.size = index_buffer.len;
            ci.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::IndexBuffer);
            state.index_buffer = rhi.create_buffer(ci);
            rhi.update_buffer(state.index_buffer,
                const_cast<char*>(index_buffer.ptr), index_buffer.len, 0);
        }

        state.vertex_buffers.clear();
        for (const auto& mesh_buffer : mesh.get_vtx_mesh_buffers()) {
            if (!mesh_buffer.ptr || mesh_buffer.len == 0) {
                state.vertex_buffers.emplace_back(nullptr);
                continue;
            }
            rhi::BufferCreateInfo ci;
            ci.size = mesh_buffer.len;
            ci.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::VertexBuffer);
            auto vertex_buffer = rhi.create_buffer(ci);
            rhi.update_buffer(vertex_buffer,
                const_cast<char*>(mesh_buffer.ptr), mesh_buffer.len, 0);
            state.vertex_buffers.emplace_back(vertex_buffer);
        }

        state.uploaded = true;
    }

    void update_dynamic_mesh(sg::DynamicMesh& mesh, DynamicMeshState& state) {
        const auto& triangles = mesh.get_triangles();
        const auto& vertices = mesh.get_vertices();
        if (triangles.empty() || vertices.empty() || vertices[0].get_size() <= 0) {
            mesh.set_indice_count(0);
            return;
        }

        const uint32_t triangle_count = static_cast<uint32_t>(triangles.size());
        const uint32_t vertex_size = static_cast<uint32_t>(vertices[0].get_size());
        uint32_t capacity = std::max<uint32_t>(mesh.get_tri_size(), triangle_count);
        if (capacity < 2) {
            capacity = 2;
        }

        const bool recreate = !state.uploaded ||
            state.vertex_capacity != capacity ||
            state.index_capacity != capacity ||
            state.vertex_size != vertex_size;
        if (recreate) {
            rhi::BufferCreateInfo index_ci;
            index_ci.size = static_cast<uint32_t>(sizeof(sg::DynamicMesh::Triangle)) * capacity;
            index_ci.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::IndexBuffer);
            state.index_buffer = rhi.create_buffer(index_ci);

            rhi::BufferCreateInfo vertex_ci;
            vertex_ci.size = vertex_size * capacity * 3;
            vertex_ci.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::VertexBuffer);
            state.vertex_buffers.clear();
            state.vertex_buffers.emplace_back(rhi.create_buffer(vertex_ci));
            state.vertex_capacity = capacity;
            state.index_capacity = capacity;
            state.vertex_size = vertex_size;
        }

        if (state.index_buffer) {
            const uint32_t index_size =
                static_cast<uint32_t>(sizeof(sg::DynamicMesh::Triangle)) * triangle_count;
            rhi.update_buffer(state.index_buffer,
                const_cast<sg::DynamicMesh::Triangle*>(triangles.data()), index_size, 0);
        }

        if (!state.vertex_buffers.empty() && state.vertex_buffers[0]) {
            std::vector<uint8_t> staging(static_cast<size_t>(vertex_size) * vertices.size());
            for (size_t i = 0; i < vertices.size(); i++) {
                std::memcpy(staging.data() + i * vertex_size,
                            vertices[i].get_data(), vertex_size);
            }
            rhi.update_buffer(state.vertex_buffers[0], staging.data(),
                static_cast<uint32_t>(staging.size()), 0);
        }

        mesh.set_tri_size(static_cast<uint16_t>(capacity));
        mesh.set_indice_count(triangle_count * 3);
        mesh.set_index_format(rhi::IndexFormat::UINT16);
        mesh.mark_uploaded();
        state.uploaded = true;
    }

    rhi::RenderPrimitive build_primitive(const sg::Mesh& mesh,
                                         const std::vector<rhi::BufferRef>& vertex_buffers,
                                         const rhi::BufferRef& index_buffer) {
        rhi::RenderPrimitive primitive;
        if (vertex_buffers.empty() || !index_buffer) {
            return primitive;
        }

        const auto& attrs = mesh.get_vtx_attrs();
        for (uint32_t i = 0; i < vertex_buffers.size(); i++) {
            const auto& buffer = vertex_buffers[i];
            if (!buffer) {
                continue;
            }
            if (i < attrs.size() && !attrs[i].empty()) {
                for (const auto& attr : attrs[i]) {
                    rhi::VertexBuffer vertex_buffer;
                    vertex_buffer.buffer = buffer;
                    vertex_buffer.attribute = attr.type;
                    vertex_buffer.binding = i;
                    vertex_buffer.location = attr.location;
                    vertex_buffer.offset = attr.offset;
                    vertex_buffer.stride = attr.stride;
                    vertex_buffer.format = rhi::get_vertex_attribute_format(attr.type);
                    primitive.vtx_bufs.emplace_back(vertex_buffer);
                }
            } else {
                rhi::VertexBuffer vertex_buffer;
                vertex_buffer.buffer = buffer;
                vertex_buffer.binding = i;
                primitive.vtx_bufs.emplace_back(vertex_buffer);
            }
        }

        primitive.idx_buf = index_buffer;
        primitive.index_format = mesh.get_index_format();
        return primitive;
    }

    void update_lights(sg::Scene& scene) {
        scene.get_light_info();
        ensure_light_buffers();

        auto light_manager = scene.get_light_manager();
        if (!light_manager) {
            return;
        }

        const auto& directional_nodes = light_manager->get_directional_light_nodes();
        for (uint32_t i = 0; i < MAX_DIRECTIOANL_LIGHT_NUM; i++) {
            DirectionalLight::DirectionalLightInfo info{};
            if (i < directional_nodes.size()) {
                auto light = directional_nodes[i]->get_component<DirectionalLight>();
                auto transform = directional_nodes[i]->get_component<Transform>();
                if (light && transform) {
                    info = light->get_light_info();
                    const glm::vec4 direction =
                        transform->get_world_matrix() * glm::vec4(info.direction, 0.0f);
                    info.direction = glm::vec3(direction.x, direction.y, direction.z);
                }
            }
            lights.directional[i]->update(
                reinterpret_cast<const uint8_t*>(&info), sizeof(info), 0);
        }

        const auto& point_nodes = light_manager->get_point_light_nodes();
        if (!point_nodes.empty()) {
            std::vector<PointLight::PointLightInfo> infos;
            infos.reserve(std::min<size_t>(point_nodes.size(), MAX_POINT_LIGHT_NUM));
            for (size_t i = 0; i < point_nodes.size() && i < MAX_POINT_LIGHT_NUM; i++) {
                auto light = point_nodes[i]->get_component<PointLight>();
                if (light) {
                    infos.emplace_back(light->get_light_info());
                }
            }
            if (!infos.empty()) {
                lights.point->update(reinterpret_cast<const uint8_t*>(infos.data()),
                    static_cast<uint32_t>(sizeof(PointLight::PointLightInfo) * infos.size()), 0);
            }
        }

        const auto& spot_nodes = light_manager->get_spot_light_nodes();
        if (!spot_nodes.empty()) {
            std::vector<SpotLight::SpotLightInfo> infos;
            infos.reserve(std::min<size_t>(spot_nodes.size(), MAX_SPOT_LIGHT_NUM));
            for (size_t i = 0; i < spot_nodes.size() && i < MAX_SPOT_LIGHT_NUM; i++) {
                auto light = spot_nodes[i]->get_component<SpotLight>();
                if (light) {
                    infos.emplace_back(light->get_light_info());
                }
            }
            if (!infos.empty()) {
                lights.spot->update(reinterpret_cast<const uint8_t*>(infos.data()),
                    static_cast<uint32_t>(sizeof(SpotLight::SpotLightInfo) * infos.size()), 0);
            }
        }

        auto camera = scene.get_active_camera();
        if (camera) {
            const int count = MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM + 1;
            std::vector<glm::vec4> data(count, glm::vec4(0.0f));
            const glm::mat4 view = camera->get_view();
            for (size_t i = 0; i < point_nodes.size() && i < MAX_POINT_LIGHT_NUM; i++) {
                auto transform = point_nodes[i]->get_component<Transform>();
                if (!transform) {
                    continue;
                }
                const glm::mat4 mat = view * transform->get_world_matrix();
                data[i].x = mat[3].x;
                data[i].y = mat[3].y;
                data[i].z = mat[3].z;
            }
            for (size_t i = 0; i < spot_nodes.size() && i < MAX_SPOT_LIGHT_NUM; i++) {
                auto transform = spot_nodes[i]->get_component<Transform>();
                if (!transform) {
                    continue;
                }
                const glm::mat4 mat = view * transform->get_world_matrix();
                data[i + MAX_POINT_LIGHT_NUM].x = mat[3].x;
                data[i + MAX_POINT_LIGHT_NUM].y = mat[3].y;
                data[i + MAX_POINT_LIGHT_NUM].z = mat[3].z;
            }
            const glm::vec3 camera_pos = camera->get_pos();
            data[MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM].x = camera_pos.x;
            data[MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM].y = camera_pos.y;
            data[MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM].z = camera_pos.z;
            lights.vertex_info->update(reinterpret_cast<const uint8_t*>(data.data()),
                static_cast<uint32_t>(count * sizeof(glm::vec4)), 0);
        }

        const auto& env_nodes = light_manager->get_environment_light_nodes();
        if (!env_nodes.empty()) {
            auto env = env_nodes[0]->get_component<EnvironmentLight>();
            if (env) {
                const auto& sh = env->get_sh_params();
                if (sh.size() >= 9) {
                    ensure_sh_buffer();
                    lights.sh->update(reinterpret_cast<const uint8_t*>(sh.data()),
                        9 * sizeof(glm::vec4), 0);
                }
            }
        }
    }
};

RenderCache::RenderCache(rhi::RHI& rhi) : _impl(std::make_unique<Impl>(rhi)) {}

RenderCache::~RenderCache() {
    reset();
}

void RenderCache::reset() {
    if (!_impl) {
        return;
    }
    _impl->nodes.clear();
    _impl->materials.clear();
    _impl->skins.clear();
    _impl->lights = Impl::LightState{};
    _impl->meshes.clear();
    _impl->textures.clear();
}

void RenderCache::upload_scene(sg::Scene& scene) {
    scene.get_light_info();

    std::unordered_set<const sg::Node*> active_nodes;
    std::unordered_set<const sg::Mesh*> active_meshes;
    std::unordered_set<const sg::Material*> active_materials;
    std::unordered_set<const sg::Skin*> active_skins;
    for (const auto& node : scene.get_nodes()) {
        if (!node) {
            continue;
        }
        active_nodes.insert(node.get());
        if (auto mesh = node->get_mesh()) {
            active_meshes.insert(mesh.get());
        }
        if (auto material = node->get_component<sg::Material>()) {
            active_materials.insert(material.get());
        }
        if (auto skin = node->get_component<sg::Skin>()) {
            active_skins.insert(skin.get());
        }
    }
    for (auto it = _impl->nodes.begin(); it != _impl->nodes.end();) {
        it = active_nodes.count(it->first) ? std::next(it) : _impl->nodes.erase(it);
    }
    for (auto it = _impl->meshes.begin(); it != _impl->meshes.end();) {
        it = active_meshes.count(it->first) ? std::next(it) : _impl->meshes.erase(it);
    }
    for (auto it = _impl->materials.begin(); it != _impl->materials.end();) {
        it = active_materials.count(it->first) ? std::next(it) : _impl->materials.erase(it);
    }
    for (auto it = _impl->skins.begin(); it != _impl->skins.end();) {
        it = active_skins.count(it->first) ? std::next(it) : _impl->skins.erase(it);
    }

    for (const auto& node : scene.get_nodes()) {
        if (!node) {
            continue;
        }
        if (node->get_mesh()) {
            get_render_primitive(*node);
        }

        auto material = node->get_component<sg::Material>();
        if (material) {
            get_material_pbr_buffer(*material);
            get_material_fragment_buffer(*material);
            if (material->get_shader_desc().is_custom &&
                material->get_shader_desc().param_block_size > 0) {
                get_material_custom_buffer(*material);
            }
            for (const auto& pair : material->get_textures()) {
                get_texture(pair.second.get());
            }
            for (const auto& slot : material->get_custom_textures()) {
                get_texture(slot.texture.get());
            }
        }

        auto skin = node->get_component<sg::Skin>();
        if (skin) {
            get_skin_palette_buffer(*skin);
        }
    }

    auto light_manager = scene.get_light_manager();
    if (light_manager) {
        get_texture(light_manager->get_dfg_tex().get());
        get_texture(light_manager->get_prefiltered_tex().get());
        if (!light_manager->get_environment_light_nodes().empty()) {
            _impl->ensure_sh_buffer();
        }
    }
    _impl->ensure_light_buffers();
}

void RenderCache::update_scene(sg::Scene& scene) {
    scene.get_light_info();

    for (const auto& node : scene.get_nodes()) {
        if (!node) {
            continue;
        }
        auto material = node->get_component<sg::Material>();
        if (material) {
            auto pbr = get_material_pbr_buffer(*material);
            const auto pbr_params = material->get_pbr_params();
            pbr->update(reinterpret_cast<const uint8_t*>(&pbr_params), sizeof(pbr_params), 0);

            auto fragment = get_material_fragment_buffer(*material);
            auto fragment_data = material->get_fragment_uniform_data();
            fragment->update(reinterpret_cast<const uint8_t*>(&fragment_data),
                sizeof(fragment_data), 0);

            if (auto custom = get_material_custom_buffer(*material)) {
                const auto data = material->get_custom_param_data();
                if (!data.empty()) {
                    custom->update(data.data(), data.size(), 0);
                }
            }
        }

        auto skin = node->get_component<sg::Skin>();
        if (skin) {
            auto palette = get_skin_palette_buffer(*skin);
            std::vector<glm::mat4> mats(MAX_JOINT_NUM);
            const size_t joint_count = std::min<size_t>(
                skin->_joint_nodes.size(), std::min(
                    skin->_inverse_bind_mats.size(), static_cast<size_t>(MAX_JOINT_NUM)));
            for (size_t i = 0; i < joint_count; i++) {
                auto transform = skin->_joint_nodes[i]->get_component<Transform>();
                if (!transform) {
                    continue;
                }
                const glm::mat4 mat = transform->get_world_matrix() * skin->_inverse_bind_mats[i];
                mats[i] = mat;
                if (!skin->_has_pre_joints) {
                    skin->_pre_mats[i] = mat;
                }
            }
            const uint32_t mats_size = static_cast<uint32_t>(sizeof(glm::mat4) * mats.size());
            palette->update(reinterpret_cast<const uint8_t*>(mats.data()), mats_size, 0);
            palette->update(reinterpret_cast<const uint8_t*>(skin->_pre_mats.data()),
                mats_size, mats_size);
            if (skin->_has_pre_joints) {
                std::memcpy(skin->_pre_mats.data(), mats.data(),
                    sizeof(glm::mat4) * MAX_JOINT_NUM);
            } else {
                skin->_has_pre_joints = true;
            }
        }
    }

    _impl->update_lights(scene);
}

rhi::RenderPrimitive RenderCache::get_render_primitive(sg::Node& node) {
    auto mesh = node.get_mesh();
    if (!mesh) {
        return {};
    }

    auto& state = _impl->meshes[mesh.get()];
    if (auto* static_mesh = dynamic_cast<sg::StaticMesh*>(mesh.get())) {
        _impl->update_static_mesh(*static_mesh, state);
        return _impl->build_primitive(*mesh, state.vertex_buffers, state.index_buffer);
    }
    if (auto* dynamic_mesh = dynamic_cast<sg::DynamicMesh*>(mesh.get())) {
        const uint32_t frames = std::max(1u, _impl->rhi.frames_in_flight());
        if (state.dynamic_slots.size() < frames) {
            state.dynamic_slots.resize(frames);
        }
        const uint32_t slot = _impl->rhi.current_frame_index() % frames;
        auto& dynamic_state = state.dynamic_slots[slot];
        _impl->update_dynamic_mesh(*dynamic_mesh, dynamic_state);
        return _impl->build_primitive(*mesh, dynamic_state.vertex_buffers,
                                      dynamic_state.index_buffer);
    }
    return {};
}

std::shared_ptr<DescriptorSet> RenderCache::get_descriptor_set(sg::Node& node, Pipeline& pipeline) {
    auto& state = _impl->nodes[&node];
    if (state.node_id != node.id()) {
        state = Impl::NodeState{};
        state.node_id = node.id();
    }
    auto it = state.descriptor_sets.find(&pipeline);
    if (it == state.descriptor_sets.end()) {
        auto descriptor_set = pipeline.get_available_desc_set();
        state.descriptor_sets.emplace(&pipeline, descriptor_set);
        return descriptor_set;
    }
    return it->second;
}

std::shared_ptr<UniformBuffer> RenderCache::get_node_uniform_buffer(sg::Node& node) {
    auto& state = _impl->nodes[&node];
    if (state.node_id != node.id()) {
        state = Impl::NodeState{};
        state.node_id = node.id();
    }
    if (!state.ubo) {
        state.ubo = std::make_shared<UniformBuffer>(
            _impl->rhi, 0, sizeof(UniformBufferObject));
    }
    return state.ubo;
}

std::shared_ptr<UniformBuffer> RenderCache::get_material_pbr_buffer(sg::Material& material) {
    auto& state = _impl->materials[&material];
    if (!state.pbr) {
        state.pbr = std::make_shared<UniformBuffer>(
            _impl->rhi, 14, sizeof(sg::Material::PbrParams));
    }
    return state.pbr;
}

std::shared_ptr<UniformBuffer> RenderCache::get_material_fragment_buffer(sg::Material& material) {
    auto& state = _impl->materials[&material];
    if (!state.fragment) {
        state.fragment = std::make_shared<UniformBuffer>(
            _impl->rhi, 18, sizeof(sg::Material::FragmentUniformBufferObject));
    }
    return state.fragment;
}

std::shared_ptr<UniformBuffer> RenderCache::get_material_custom_buffer(sg::Material& material) {
    const auto& shader_desc = material.get_shader_desc();
    if (!shader_desc.is_custom || shader_desc.param_block_size == 0) {
        return nullptr;
    }
    auto& state = _impl->materials[&material];
    if (!state.custom) {
        state.custom = std::make_shared<UniformBuffer>(
            _impl->rhi, 20, shader_desc.param_block_size);
    }
    return state.custom;
}

std::shared_ptr<UniformBuffer> RenderCache::get_skin_palette_buffer(sg::Skin& skin) {
    auto& state = _impl->skins[&skin];
    if (!state.palette) {
        state.palette = std::make_shared<UniformBuffer>(
            _impl->rhi, 2, 2 * MAX_JOINT_NUM * sizeof(glm::mat4));
    }
    return state.palette;
}

RenderCache::TextureResource RenderCache::upload_texture(sg::Texture& texture) {
    return get_texture(&texture);
}

RenderCache::TextureResource RenderCache::get_texture(sg::Texture* texture) {
    if (!texture || !texture->is_valid() || texture->_tex_contents.empty()) {
        return {};
    }
    if (texture->_active_idx >= texture->_tex_contents.size()) {
        return {};
    }

    auto& state = _impl->textures[texture];
    if (state.object_id != texture->_object_id) {
        state = Impl::TextureState{};
        state.object_id = texture->_object_id;
    }
    auto& content = texture->_tex_contents[texture->_active_idx];
    if (content.img_data_infos.empty()) {
        return {};
    }
    if (state.initialized &&
        state.version == texture->_content_version &&
        state.active_idx == texture->_active_idx) {
        return {state.texture, state.sampler};
    }

    const auto& first = content.img_data_infos[0];
    rhi::TextureCreateInfo create_info;
    create_info.format = first.fmt;
    create_info.type = content.st;
    create_info.flags = rhi::TextureCreateFlagBit::ShaderResource |
                        rhi::TextureCreateFlagBit::CPUWritable;
    create_info.width = static_cast<uint16_t>(first.width);
    create_info.height = static_cast<uint16_t>(first.height);
    create_info.depth = static_cast<uint16_t>(std::max(first.depth, 1));
    create_info.mip_num = static_cast<uint16_t>(content.mipmap_level_count);
    create_info.layer_num = static_cast<uint16_t>(content.layer_count);
    if (content.mipmap_level_count > 1) {
        create_info.flags |= rhi::TextureCreateFlagBit::CpuReadable;
    }

    if (!state.texture || !state.has_create_info ||
        !same_texture_create_info(state.create_info, create_info)) {
        state.texture = _impl->rhi.create_texture(create_info);
        state.create_info = create_info;
        state.has_create_info = true;
    }

    if (!state.sampler) {
        rhi::SampleStateCreateInfo sampler_ci;
        state.sampler = _impl->rhi.create_sample_state(sampler_ci);
    }

    const bool cubemap = content.st == rhi::TextureType::TextureCube ||
                         content.st == rhi::TextureType::TextureCubeArray;
    const bool auto_blit = content.layer_count == 1;

    for (uint32_t i = 0; i < content.img_data_infos.size(); i++) {
        const auto& image = content.img_data_infos[i];
        if (!image.ptr || image.data_len == 0) {
            continue;
        }

        if (cubemap) {
            const uint16_t size = static_cast<uint16_t>(image.width / 4);
            if (size == 0 || image.width / 4 != image.height / 3) {
                continue;
            }
            const uint32_t face_size = static_cast<uint32_t>(size) * size * image.com;
            std::vector<unsigned char> face_buffer(face_size);
            for (uint8_t face = 0; face < 6; face++) {
                uint16_t row = 0;
                uint16_t col = 0;
                get_cube_face_offset(size, face, row, col);
                uint32_t dst_offset = 0;
                for (uint16_t row_idx = 0; row_idx < size; row_idx++) {
                    const uint32_t src_offset =
                        ((row + row_idx) * size * 4 + col) * image.com;
                    std::memcpy(face_buffer.data() + dst_offset,
                        image.ptr + src_offset, size * image.com);
                    dst_offset += size * image.com;
                }
                if (auto_blit && i == 0) {
                    _impl->rhi.update_texture(state.texture, face_buffer.data(), face_size,
                        face, 0, true);
                } else {
                    _impl->rhi.update_texture(state.texture, face_buffer.data(), face_size,
                        static_cast<uint32_t>(i), face, false);
                }
            }
        } else if (auto_blit && i == 0) {
            _impl->rhi.update_texture(state.texture, image.ptr, image.data_len,
                image.layer_idx, 0, true);
        } else {
            _impl->rhi.update_texture(state.texture, image.ptr, image.data_len,
                image.layer_idx, image.mipmap_level, auto_blit);
        }
    }

    state.version = texture->_content_version;
    state.active_idx = texture->_active_idx;
    state.initialized = true;
    return {state.texture, state.sampler};
}

std::vector<std::shared_ptr<UniformBuffer>> RenderCache::get_directional_light_buffers() {
    _impl->ensure_light_buffers();
    return _impl->lights.directional;
}

std::shared_ptr<UniformBuffer> RenderCache::get_point_light_buffer() {
    _impl->ensure_light_buffers();
    return _impl->lights.point;
}

std::shared_ptr<UniformBuffer> RenderCache::get_spot_light_buffer() {
    _impl->ensure_light_buffers();
    return _impl->lights.spot;
}

std::shared_ptr<UniformBuffer> RenderCache::get_light_vertex_buffer() {
    _impl->ensure_light_buffers();
    return _impl->lights.vertex_info;
}

std::shared_ptr<UniformBuffer> RenderCache::get_sh_buffer() {
    return _impl->lights.sh;
}

}  // namespace core
}  // namespace zr
