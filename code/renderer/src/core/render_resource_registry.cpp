#include <core/render_resource_registry.h>

#include <core/buffer.h>
#include <core/asset_manager.h>
#include <core/descriptor.h>
#include <core/pipeline.h>
#include <core/shadow_data.h>
#include <core/shadow_map.h>
#include <scenegraph/light_manager.h>
#include <scenegraph/components/light.h>
#include <scenegraph/components/material.h>
#include <scenegraph/components/mesh.h>
#include <scenegraph/components/skin.h>
#include <scenegraph/components/texture.h>

#include <algorithm>
#include <cstring>
#include <unordered_map>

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

bool same_sampler_create_info(const rhi::SampleStateCreateInfo& lhs,
                              const rhi::SampleStateCreateInfo& rhs) {
    return lhs.min_filter_type == rhs.min_filter_type &&
           lhs.mag_filter_type == rhs.mag_filter_type &&
           lhs.mipmap_mode == rhs.mipmap_mode &&
           lhs.address_u == rhs.address_u &&
           lhs.address_v == rhs.address_v &&
           lhs.address_w == rhs.address_w &&
           lhs.mip_bias == rhs.mip_bias &&
           lhs.max_anisotropy == rhs.max_anisotropy &&
           lhs.min_mip_level == rhs.min_mip_level &&
           lhs.max_mip_level == rhs.max_mip_level &&
           lhs.border_color == rhs.border_color &&
           lhs.scf == rhs.scf;
}

}  // namespace

struct RenderResourceRegistry::Impl {
    struct DynamicMeshState {
        std::vector<rhi::BufferRef> vertex_buffers;
        rhi::BufferRef index_buffer;
        uint32_t vertex_capacity{0};
        uint32_t index_capacity{0};
        uint32_t vertex_size{0};
        uint32_t index_count{0};
        rhi::IndexFormat index_format{rhi::IndexFormat::UINT16};
        bool uploaded{false};
    };

    struct MeshState {
        std::vector<rhi::BufferRef> vertex_buffers;
        rhi::BufferRef index_buffer;
        uint32_t vertex_capacity{0};
        uint32_t index_capacity{0};
        uint32_t vertex_size{0};
        uint32_t index_count{0};
        rhi::IndexFormat index_format{rhi::IndexFormat::UINT16};
        uint32_t source_version{0};
        bool has_source_version{false};
        bool uploaded{false};
        bool is_dynamic{false};
        std::vector<std::vector<VertexAttribute>> vtx_attrs;
        std::vector<DynamicMeshState> dynamic_slots;
    };

    struct TextureState {
        rhi::TextureRef texture;
        rhi::SampleStateRef sampler;
        rhi::TextureCreateInfo create_info;
        rhi::SampleStateCreateInfo sampler_ci;
        uint32_t version{0};
        uint32_t active_idx{0};
        bool has_create_info{false};
        bool has_sampler_ci{false};
        bool initialized{false};
        bool external{false};
    };

    struct NodeState {
        std::shared_ptr<UniformBuffer> ubo;
        std::vector<std::shared_ptr<UniformBuffer>> shadow_ubos;
        // Keyed by pipeline and a per-pass variant id (0 = main pass, 1..N =
        // shadow cascades) so each cascade can bind its own UBO safely.
        std::unordered_map<Pipeline*,
            std::unordered_map<uint32_t, std::shared_ptr<DescriptorSet>>> descriptor_sets;
        glm::mat4 pre_world_mat{1.0f};
        bool has_pre_world_mat{false};
    };

    struct MaterialState {
        std::shared_ptr<UniformBuffer> pbr;
        std::shared_ptr<UniformBuffer> fragment;
        std::shared_ptr<UniformBuffer> custom;
        uint32_t custom_block_size{0};
    };

    struct SkinState {
        std::shared_ptr<UniformBuffer> palette;
        std::vector<glm::mat4> previous;
        bool has_previous{false};
    };

    struct LightState {
        std::vector<std::shared_ptr<UniformBuffer>> directional;
        std::shared_ptr<UniformBuffer> spot;
        std::shared_ptr<UniformBuffer> point;
        std::shared_ptr<UniformBuffer> vertex_info;
        std::shared_ptr<UniformBuffer> sh;
        std::shared_ptr<UniformBuffer> shadow_globals;
    };

    explicit Impl(rhi::RHI& rhi_in) : rhi(rhi_in) {}

    rhi::RHI& rhi;
    AssetManager* asset_manager{nullptr};
    std::unordered_map<uint64_t, MeshState> meshes;
    std::unordered_map<uint64_t, TextureState> textures;
    std::unordered_map<uint64_t, NodeState> nodes;
    std::unordered_map<uint64_t, MaterialState> materials;
    std::unordered_map<uint64_t, SkinState> skins;
    LightState lights;

    void ensure_light_buffers() {
        if (lights.directional.empty()) {
            for (uint32_t i = 0; i < MAX_DIRECTIOANL_LIGHT_NUM; i++) {
                lights.directional.emplace_back(std::make_shared<UniformBuffer>(
                    rhi, 0, sizeof(DirectionalLight::DirectionalLightInfo)));
            }
        }
        if (!lights.spot) {
            lights.spot = std::make_shared<UniformBuffer>(
                rhi, 0, sizeof(SpotLight::SpotLightInfo) * MAX_SPOT_LIGHT_NUM);
        }
        if (!lights.point) {
            lights.point = std::make_shared<UniformBuffer>(
                rhi, 0, sizeof(PointLight::PointLightInfo) * MAX_POINT_LIGHT_NUM);
        }
        if (!lights.vertex_info) {
            const uint32_t count = MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM + 1;
            lights.vertex_info = std::make_shared<UniformBuffer>(
                rhi, 0, count * sizeof(glm::vec4));
        }
    }

    void ensure_sh_buffer() {
        if (!lights.sh) {
            lights.sh = std::make_shared<UniformBuffer>(rhi, 0, 9 * sizeof(glm::vec4));
        }
    }

    void ensure_shadow_globals() {
        if (!lights.shadow_globals) {
            lights.shadow_globals = std::make_shared<UniformBuffer>(
                rhi, 0, sizeof(ShadowGlobalsData));
        }
    }

    void prune(const RenderWorld& world) {
        for (auto it = nodes.begin(); it != nodes.end();) {
            it = world.active_node_ids.count(it->first) ? std::next(it) : nodes.erase(it);
        }
        for (auto it = meshes.begin(); it != meshes.end();) {
            it = world.active_mesh_ids.count(it->first) ? std::next(it) : meshes.erase(it);
        }
        for (auto it = materials.begin(); it != materials.end();) {
            it = world.active_material_ids.count(it->first) ? std::next(it) : materials.erase(it);
        }
        for (auto it = skins.begin(); it != skins.end();) {
            it = world.active_skin_ids.count(it->first) ? std::next(it) : skins.erase(it);
        }
        for (auto it = textures.begin(); it != textures.end();) {
            if (it->second.external || world.active_texture_ids.count(it->first)) {
                ++it;
            } else {
                it = textures.erase(it);
            }
        }
    }

    void update_static_mesh(const StaticMesh& mesh, MeshState& state,
                            const MeshSnapshot& snapshot) {
        state.is_dynamic = false;
        state.vtx_attrs = mesh.get_vtx_attrs();
        state.index_count = mesh.get_indice_count();
        state.index_format = mesh.get_index_format();

        if (state.uploaded && state.has_source_version &&
            state.source_version == snapshot.version) {
            return;
        }

        state.index_buffer.reset();
        state.vertex_buffers.clear();
        state.uploaded = false;
        state.source_version = snapshot.version;
        state.has_source_version = true;

        const auto& index_buffer = mesh.get_indice_mesh_buffer();
        if (index_buffer.ptr && index_buffer.len > 0) {
            rhi::BufferCreateInfo ci;
            ci.size = index_buffer.len;
            ci.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::IndexBuffer) |
                       static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::Static);
            state.index_buffer = rhi.create_buffer(ci);
            rhi.queue_update_buffer(state.index_buffer,
                index_buffer.ptr, index_buffer.len, 0);
        }

        for (const auto& mesh_buffer : mesh.get_vtx_mesh_buffers()) {
            if (!mesh_buffer.ptr || mesh_buffer.len == 0) {
                state.vertex_buffers.emplace_back(nullptr);
                continue;
            }
            rhi::BufferCreateInfo ci;
            ci.size = mesh_buffer.len;
            ci.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::VertexBuffer) |
                       static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::Static);
            auto vertex_buffer = rhi.create_buffer(ci);
            rhi.queue_update_buffer(vertex_buffer,
                mesh_buffer.ptr, mesh_buffer.len, 0);
            state.vertex_buffers.emplace_back(vertex_buffer);
        }

        state.uploaded = true;
    }

    void update_dynamic_mesh(const DynamicMesh& mesh, DynamicMeshState& state) {
        const auto& triangles = mesh.get_triangles();
        const auto& vertices = mesh.get_vertices();
        state.index_format = rhi::IndexFormat::UINT16;
        if (triangles.empty() || vertices.empty() || vertices[0].get_size() <= 0) {
            state.index_count = 0;
            return;
        }

        const uint32_t triangle_count = static_cast<uint32_t>(triangles.size());
        const uint32_t vertex_size = static_cast<uint32_t>(vertices[0].get_size());
        uint32_t capacity = std::max<uint32_t>(mesh.get_tri_size(), triangle_count);
        if (state.uploaded && state.vertex_capacity > capacity) {
            capacity = state.vertex_capacity;
        }
        if (capacity < 2) {
            capacity = 2;
        }

        const bool recreate = !state.uploaded ||
            state.vertex_capacity != capacity ||
            state.index_capacity != capacity ||
            state.vertex_size != vertex_size;
        if (recreate) {
            rhi::BufferCreateInfo index_ci;
            index_ci.size = static_cast<uint32_t>(sizeof(DynamicMesh::Triangle)) * capacity;
            index_ci.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::IndexBuffer) |
                             static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::Dynamic);
            state.index_buffer = rhi.create_buffer(index_ci);

            rhi::BufferCreateInfo vertex_ci;
            vertex_ci.size = vertex_size * capacity * 3;
            vertex_ci.usage = static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::VertexBuffer) |
                              static_cast<rhi::BufferUsageFlags>(rhi::BufferUsageFlagBit::Dynamic);
            state.vertex_buffers.clear();
            state.vertex_buffers.emplace_back(rhi.create_buffer(vertex_ci));
            state.vertex_capacity = capacity;
            state.index_capacity = capacity;
            state.vertex_size = vertex_size;
        }

        if (state.index_buffer) {
            const uint32_t index_size =
                static_cast<uint32_t>(sizeof(DynamicMesh::Triangle)) * triangle_count;
            rhi.queue_update_buffer(state.index_buffer,
                triangles.data(), index_size, 0);
        }

        if (!state.vertex_buffers.empty() && state.vertex_buffers[0]) {
            std::vector<uint8_t> staging(static_cast<size_t>(vertex_size) * vertices.size());
            for (size_t i = 0; i < vertices.size(); i++) {
                std::memcpy(staging.data() + i * vertex_size,
                            vertices[i].get_data(), vertex_size);
            }
            rhi.queue_update_buffer(state.vertex_buffers[0], staging.data(),
                static_cast<uint32_t>(staging.size()), 0);
        }

        state.index_count = triangle_count * 3;
        state.uploaded = true;
    }

    void update_mesh(const MeshSnapshot& snapshot) {
        if (!snapshot.mesh) {
            return;
        }
        auto& state = meshes[snapshot.id];
        state.vtx_attrs = snapshot.mesh->get_vtx_attrs();
        if (auto* static_mesh = dynamic_cast<const StaticMesh*>(snapshot.mesh.get())) {
            update_static_mesh(*static_mesh, state, snapshot);
        } else if (auto* dynamic_mesh = dynamic_cast<const DynamicMesh*>(snapshot.mesh.get())) {
            state.is_dynamic = true;
            const uint32_t frames = std::max(1u, rhi.frames_in_flight());
            if (state.dynamic_slots.size() < frames) {
                state.dynamic_slots.resize(frames);
            }
            const uint32_t slot = rhi.current_frame_index() % frames;
            auto& dynamic_state = state.dynamic_slots[slot];
            update_dynamic_mesh(*dynamic_mesh, dynamic_state);
            state.index_count = dynamic_state.index_count;
            state.index_format = dynamic_state.index_format;
        }
    }

    rhi::RenderPrimitive build_primitive(const std::vector<std::vector<VertexAttribute>>& attrs,
                                         const std::vector<rhi::BufferRef>& vertex_buffers,
                                         const rhi::BufferRef& index_buffer,
                                         rhi::IndexFormat index_format) const {
        rhi::RenderPrimitive primitive;
        if (vertex_buffers.empty() || !index_buffer) {
            return primitive;
        }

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
        primitive.index_format = index_format;
        return primitive;
    }

    void update_material(const MaterialSnapshot& snapshot) {
        auto& state = materials[snapshot.id];
        if (snapshot.has_custom_buffer) {
            state.custom_block_size = snapshot.shader_desc.param_block_size;
        } else {
            state.custom_block_size = 0;
        }
        if (!state.pbr) {
            state.pbr = std::make_shared<UniformBuffer>(
                rhi, 0, sizeof(Material::PbrParams));
        }
        state.pbr->update(reinterpret_cast<const uint8_t*>(&snapshot.pbr_params),
                          sizeof(snapshot.pbr_params), 0);

        if (!state.fragment) {
            state.fragment = std::make_shared<UniformBuffer>(
                rhi, 0, sizeof(Material::FragmentUniformBufferObject));
        }
        state.fragment->update(reinterpret_cast<const uint8_t*>(&snapshot.fragment_data),
                               sizeof(snapshot.fragment_data), 0);

        if (snapshot.has_custom_buffer) {
            if (!state.custom) {
                state.custom = std::make_shared<UniformBuffer>(
                    rhi, 0, snapshot.shader_desc.param_block_size);
            }
            if (!snapshot.custom_param_data.empty()) {
                state.custom->update(snapshot.custom_param_data.data(),
                                     static_cast<uint32_t>(snapshot.custom_param_data.size()), 0);
            }
        }
    }

    void update_texture_state(uint64_t id, const sg::Texture& texture, bool external) {
        if (asset_manager && texture.asset_id() != 0) {
            asset_manager->ensure_ready(AssetHandle{texture.asset_id()});
        }
        if (!texture.is_valid() || !texture.has_content()) {
            return;
        }
        const auto& contents = texture.contents();
        if (texture.active_index() >= contents.size()) {
            return;
        }

        auto& state = textures[id];
        if (external) {
            state.external = true;
        }
        const auto& content = contents[texture.active_index()];
        if (content.img_data_infos.empty()) {
            return;
        }
        if (state.initialized &&
            state.version == texture.content_version() &&
            state.active_idx == texture.active_index()) {
            return;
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
            state.texture = rhi.create_texture(create_info);
            state.create_info = create_info;
            state.has_create_info = true;
        }

        rhi::SampleStateCreateInfo sampler_ci;
        const auto& sampler_config = texture.sampler_config();
        sampler_ci.min_filter_type = sampler_config.min_filter;
        sampler_ci.mag_filter_type = sampler_config.mag_filter;
        sampler_ci.mipmap_mode = rhi::resolve_sampler_mipmap_mode(
            sampler_config.mipmap_mode, sampler_config.max_mip_level);
        sampler_ci.address_u = sampler_config.wrap_u;
        sampler_ci.address_v = sampler_config.wrap_v;
        sampler_ci.address_w = sampler_config.wrap_w;
        sampler_ci.min_mip_level = sampler_config.min_mip_level;
        sampler_ci.max_mip_level = sampler_config.max_mip_level > 0.0f
            ? sampler_config.max_mip_level : 0.0f;
        if (!state.sampler || !state.has_sampler_ci ||
            !same_sampler_create_info(state.sampler_ci, sampler_ci)) {
            state.sampler = rhi.create_sample_state(sampler_ci);
            state.sampler_ci = sampler_ci;
            state.has_sampler_ci = true;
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
                // Multi-image cube content (e.g. SingleLayerTexture with a
                // vector of 4x3 cross images) stores one explicit mip per
                // image. A single cross image either has one mip or asks the
                // backend to generate the full chain per face.
                const bool explicit_mip =
                    content.img_data_infos.size() > 1 || image.mipmap_level > 0;
                const uint32_t mip_level = explicit_mip
                    ? (content.img_data_infos.size() > 1
                           ? i : image.mipmap_level)
                    : 0;
                const bool generate_mipmap = !explicit_mip &&
                    content.mipmap_level_count > 1;
                const uint32_t face_size =
                    static_cast<uint32_t>(size) * size * image.com;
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
                    // Cube faces are array layers; the mip level is a
                    // separate dimension of the upload record.
                    rhi.queue_update_texture(state.texture, face_buffer.data(),
                        face_size, face, mip_level, generate_mipmap);
                }
            } else if (auto_blit && i == 0) {
                rhi.queue_update_texture(state.texture, image.ptr, image.data_len,
                    image.layer_idx, 0, true);
            } else {
                rhi.queue_update_texture(state.texture, image.ptr, image.data_len,
                    image.layer_idx, image.mipmap_level, auto_blit);
            }
        }

        state.version = texture.content_version();
        state.active_idx = texture.active_index();
        state.initialized = true;
    }

    void update_skin(const SkinSnapshot& snapshot) {
        auto palette = get_skin_palette_buffer_internal(snapshot.id);
        auto& state = skins[snapshot.id];
        const size_t joint_slots = MAX_JOINT_NUM;
        const uint32_t mats_size = static_cast<uint32_t>(sizeof(glm::mat4) * joint_slots);

        if (!state.has_previous) {
            state.previous.assign(joint_slots, glm::mat4());
            const size_t joint_count = std::min<size_t>(snapshot.joint_count,
                                                        snapshot.palette.size());
            for (size_t i = 0; i < joint_count; ++i) {
                state.previous[i] = snapshot.palette[i];
            }
        }

        std::vector<glm::mat4> current = snapshot.palette;
        if (current.size() < joint_slots) {
            current.resize(joint_slots);
        }
        palette->update(reinterpret_cast<const uint8_t*>(current.data()), mats_size, 0);
        if (state.previous.size() < joint_slots) {
            state.previous.resize(joint_slots);
        }
        palette->update(reinterpret_cast<const uint8_t*>(state.previous.data()),
                        mats_size, mats_size);
        if (state.has_previous) {
            state.previous = current;
        } else {
            state.has_previous = true;
        }
    }

    std::shared_ptr<UniformBuffer> get_skin_palette_buffer_internal(uint64_t skin_id) {
        auto& state = skins[skin_id];
        if (!state.palette) {
            state.palette = std::make_shared<UniformBuffer>(
                rhi, 0, 2 * MAX_JOINT_NUM * sizeof(glm::mat4));
        }
        return state.palette;
    }

    void update_lights(const RenderWorld& world) {
        ensure_light_buffers();
        const auto& light_snapshot = world.lights;

        for (uint32_t i = 0; i < MAX_DIRECTIOANL_LIGHT_NUM; i++) {
            DirectionalLight::DirectionalLightInfo info{};
            if (i < light_snapshot.directional.size()) {
                info = light_snapshot.directional[i].info;
            }
            lights.directional[i]->update(
                reinterpret_cast<const uint8_t*>(&info), sizeof(info), 0);
        }

        if (!light_snapshot.point.empty()) {
            std::vector<PointLight::PointLightInfo> infos;
            infos.reserve(std::min<size_t>(light_snapshot.point.size(), MAX_POINT_LIGHT_NUM));
            for (size_t i = 0; i < light_snapshot.point.size() && i < MAX_POINT_LIGHT_NUM; i++) {
                infos.emplace_back(light_snapshot.point[i].info);
            }
            if (!infos.empty()) {
                lights.point->update(reinterpret_cast<const uint8_t*>(infos.data()),
                    static_cast<uint32_t>(sizeof(PointLight::PointLightInfo) * infos.size()), 0);
            }
        }

        if (!light_snapshot.spot.empty()) {
            std::vector<SpotLight::SpotLightInfo> infos;
            infos.reserve(std::min<size_t>(light_snapshot.spot.size(), MAX_SPOT_LIGHT_NUM));
            for (size_t i = 0; i < light_snapshot.spot.size() && i < MAX_SPOT_LIGHT_NUM; i++) {
                infos.emplace_back(light_snapshot.spot[i].info);
            }
            if (!infos.empty()) {
                lights.spot->update(reinterpret_cast<const uint8_t*>(infos.data()),
                    static_cast<uint32_t>(sizeof(SpotLight::SpotLightInfo) * infos.size()), 0);
            }
        }

        if (world.camera.valid) {
            const int count = MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM + 1;
            std::vector<glm::vec4> data(count, glm::vec4(0.0f));
            const glm::mat4& view = world.camera.view_mat;
            for (size_t i = 0; i < light_snapshot.point.size() && i < MAX_POINT_LIGHT_NUM; i++) {
                const glm::vec4 p = view * light_snapshot.point[i].world_position;
                data[i].x = p.x;
                data[i].y = p.y;
                data[i].z = p.z;
            }
            for (size_t i = 0; i < light_snapshot.spot.size() && i < MAX_SPOT_LIGHT_NUM; i++) {
                const glm::vec4 p = view * light_snapshot.spot[i].world_position;
                data[i + MAX_POINT_LIGHT_NUM].x = p.x;
                data[i + MAX_POINT_LIGHT_NUM].y = p.y;
                data[i + MAX_POINT_LIGHT_NUM].z = p.z;
            }
            const glm::vec3& camera_pos = world.camera.position;
            data[MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM].x = camera_pos.x;
            data[MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM].y = camera_pos.y;
            data[MAX_POINT_LIGHT_NUM + MAX_SPOT_LIGHT_NUM].z = camera_pos.z;
            lights.vertex_info->update(reinterpret_cast<const uint8_t*>(data.data()),
                static_cast<uint32_t>(count * sizeof(glm::vec4)), 0);
        }

        if (light_snapshot.environment.valid) {
            ensure_sh_buffer();
            const auto& sh = light_snapshot.environment.sh_params;
            if (sh.size() >= 9) {
                lights.sh->update(reinterpret_cast<const uint8_t*>(sh.data()),
                    9 * sizeof(glm::vec4), 0);
            }
        }

        ensure_shadow_globals();
        const ShadowGlobalsData shadow_globals = make_shadow_globals(world);
        lights.shadow_globals->update(
            reinterpret_cast<const uint8_t*>(&shadow_globals),
            sizeof(shadow_globals), 0);
    }
};

RenderResourceRegistry::RenderResourceRegistry(rhi::RHI& rhi)
    : _impl(std::make_unique<Impl>(rhi)) {}

RenderResourceRegistry::~RenderResourceRegistry() {
    reset();
}

void RenderResourceRegistry::set_asset_manager(AssetManager* asset_manager) {
    if (_impl) {
        _impl->asset_manager = asset_manager;
    }
}

void RenderResourceRegistry::reset() {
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

void RenderResourceRegistry::prepare(const RenderWorld& world) {
    if (!_impl) {
        return;
    }
    if (_impl->asset_manager) {
        _impl->asset_manager->pump_uploads(_impl->rhi);
    }
    _impl->prune(world);
    for (const auto& snapshot : world.meshes) {
        _impl->update_mesh(snapshot);
    }
    for (const auto& snapshot : world.materials) {
        _impl->update_material(snapshot);
    }
    for (const auto& snapshot : world.textures) {
        if (snapshot.texture) {
            _impl->update_texture_state(snapshot.id, *snapshot.texture, false);
        }
    }
    for (const auto& snapshot : world.skins) {
        _impl->update_skin(snapshot);
    }
    _impl->update_lights(world);
}

void RenderResourceRegistry::commit_frame(const RenderWorld& world) {
    if (!_impl) {
        return;
    }
    for (const auto& item : world.draw_items) {
        set_node_pre_world_mat(item.node_id, item.world_mat);
    }
}

RenderResourceRegistry::MeshDrawInfo RenderResourceRegistry::get_mesh_draw_info(uint64_t mesh_id) {
    MeshDrawInfo info;
    if (!_impl) {
        return info;
    }
    auto it = _impl->meshes.find(mesh_id);
    if (it == _impl->meshes.end()) {
        return info;
    }
    auto& state = it->second;
    if (state.is_dynamic) {
        const uint32_t frames = std::max(1u, _impl->rhi.frames_in_flight());
        if (state.dynamic_slots.size() < frames) {
            state.dynamic_slots.resize(frames);
        }
        const uint32_t slot = _impl->rhi.current_frame_index() % frames;
        auto& dynamic_state = state.dynamic_slots[slot];
        info.index_count = dynamic_state.index_count;
        info.primitive = _impl->build_primitive(state.vtx_attrs,
            dynamic_state.vertex_buffers, dynamic_state.index_buffer,
            dynamic_state.index_format);
        return info;
    }
    info.index_count = state.index_count;
    info.primitive = _impl->build_primitive(state.vtx_attrs,
        state.vertex_buffers, state.index_buffer, state.index_format);
    return info;
}

uint32_t RenderResourceRegistry::get_mesh_index_count(uint64_t mesh_id) const {
    if (!_impl) {
        return 0;
    }
    auto it = _impl->meshes.find(mesh_id);
    if (it == _impl->meshes.end()) {
        return 0;
    }
    return it->second.index_count;
}

rhi::IndexFormat RenderResourceRegistry::get_mesh_index_format(uint64_t mesh_id) const {
    if (!_impl) {
        return rhi::IndexFormat::UINT16;
    }
    auto it = _impl->meshes.find(mesh_id);
    if (it == _impl->meshes.end()) {
        return rhi::IndexFormat::UINT16;
    }
    return it->second.index_format;
}

std::shared_ptr<DescriptorSet> RenderResourceRegistry::get_descriptor_set(
        uint64_t node_id, Pipeline& pipeline, uint32_t variant) {
    if (!_impl) {
        return nullptr;
    }
    auto& state = _impl->nodes[node_id];
    auto& by_variant = state.descriptor_sets[&pipeline];
    auto it = by_variant.find(variant);
    if (it == by_variant.end()) {
        auto descriptor_set = pipeline.get_available_desc_set();
        by_variant.emplace(variant, descriptor_set);
        return descriptor_set;
    }
    return it->second;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_node_uniform_buffer(uint64_t node_id) {
    if (!_impl) {
        return nullptr;
    }
    auto& state = _impl->nodes[node_id];
    if (!state.ubo) {
        state.ubo = std::make_shared<UniformBuffer>(
            _impl->rhi, 0, sizeof(UniformBufferObject));
    }
    return state.ubo;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_node_shadow_uniform_buffer(
        uint64_t node_id, uint32_t shadow_slot) {
    if (!_impl) {
        return nullptr;
    }
    auto& state = _impl->nodes[node_id];
    if (state.shadow_ubos.size() < kMaxShadowUboSlots) {
        state.shadow_ubos.resize(kMaxShadowUboSlots);
    }
    const uint32_t index = std::min(shadow_slot, kMaxShadowUboSlots - 1);
    if (!state.shadow_ubos[index]) {
        state.shadow_ubos[index] = std::make_shared<UniformBuffer>(
            _impl->rhi, 0, sizeof(ShadowUniformBufferObject));
    }
    return state.shadow_ubos[index];
}

glm::mat4 RenderResourceRegistry::get_node_pre_world_mat(uint64_t node_id,
                                                         const glm::mat4& fallback) const {
    if (!_impl) {
        return fallback;
    }
    auto it = _impl->nodes.find(node_id);
    if (it == _impl->nodes.end() || !it->second.has_pre_world_mat) {
        return fallback;
    }
    return it->second.pre_world_mat;
}

void RenderResourceRegistry::set_node_pre_world_mat(uint64_t node_id, const glm::mat4& mat) {
    if (!_impl) {
        return;
    }
    auto& state = _impl->nodes[node_id];
    state.pre_world_mat = mat;
    state.has_pre_world_mat = true;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_material_pbr_buffer(uint64_t material_id) {
    if (!_impl) {
        return nullptr;
    }
    auto& state = _impl->materials[material_id];
    if (!state.pbr) {
        state.pbr = std::make_shared<UniformBuffer>(
            _impl->rhi, 0, sizeof(Material::PbrParams));
    }
    return state.pbr;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_material_fragment_buffer(
        uint64_t material_id) {
    if (!_impl) {
        return nullptr;
    }
    auto& state = _impl->materials[material_id];
    if (!state.fragment) {
        state.fragment = std::make_shared<UniformBuffer>(
            _impl->rhi, 0, sizeof(Material::FragmentUniformBufferObject));
    }
    return state.fragment;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_material_custom_buffer(
        uint64_t material_id) {
    if (!_impl) {
        return nullptr;
    }
    auto it = _impl->materials.find(material_id);
    if (it == _impl->materials.end()) {
        return nullptr;
    }
    auto& state = it->second;
    if (!state.custom && state.custom_block_size > 0) {
        state.custom = std::make_shared<UniformBuffer>(
            _impl->rhi, 0, state.custom_block_size);
    }
    return state.custom;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_skin_palette_buffer(uint64_t skin_id) {
    if (!_impl) {
        return nullptr;
    }
    return _impl->get_skin_palette_buffer_internal(skin_id);
}

RenderResourceRegistry::TextureResource RenderResourceRegistry::get_texture(uint64_t texture_id) const {
    if (!_impl) {
        return {};
    }
    auto it = _impl->textures.find(texture_id);
    if (it == _impl->textures.end()) {
        return {};
    }
    const auto& state = it->second;
    if (!state.initialized) {
        return {};
    }
    return {state.texture, state.sampler};
}

RenderResourceRegistry::TextureResource RenderResourceRegistry::upload_texture(
        const sg::Texture& texture) {
    if (!_impl) {
        return {};
    }
    _impl->update_texture_state(texture.object_id(), texture, true);
    auto it = _impl->textures.find(texture.object_id());
    if (it == _impl->textures.end() || !it->second.initialized) {
        return {};
    }
    return {it->second.texture, it->second.sampler};
}

std::vector<std::shared_ptr<UniformBuffer>>
RenderResourceRegistry::get_directional_light_buffers() {
    if (!_impl) {
        return {};
    }
    _impl->ensure_light_buffers();
    return _impl->lights.directional;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_point_light_buffer() {
    if (!_impl) {
        return nullptr;
    }
    _impl->ensure_light_buffers();
    return _impl->lights.point;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_spot_light_buffer() {
    if (!_impl) {
        return nullptr;
    }
    _impl->ensure_light_buffers();
    return _impl->lights.spot;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_light_vertex_buffer() {
    if (!_impl) {
        return nullptr;
    }
    _impl->ensure_light_buffers();
    return _impl->lights.vertex_info;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_sh_buffer() {
    if (!_impl) {
        return nullptr;
    }
    return _impl->lights.sh;
}

std::shared_ptr<UniformBuffer> RenderResourceRegistry::get_shadow_globals_buffer() {
    if (!_impl) {
        return nullptr;
    }
    _impl->ensure_shadow_globals();
    return _impl->lights.shadow_globals;
}

size_t RenderResourceRegistry::node_count() const {
    return _impl ? _impl->nodes.size() : 0;
}

size_t RenderResourceRegistry::material_count() const {
    return _impl ? _impl->materials.size() : 0;
}

size_t RenderResourceRegistry::mesh_count() const {
    return _impl ? _impl->meshes.size() : 0;
}

size_t RenderResourceRegistry::skin_count() const {
    return _impl ? _impl->skins.size() : 0;
}

size_t RenderResourceRegistry::texture_count() const {
    return _impl ? _impl->textures.size() : 0;
}

bool RenderResourceRegistry::has_mesh(uint64_t mesh_id) const {
    return _impl && _impl->meshes.find(mesh_id) != _impl->meshes.end();
}

bool RenderResourceRegistry::has_material(uint64_t material_id) const {
    return _impl && _impl->materials.find(material_id) != _impl->materials.end();
}

bool RenderResourceRegistry::has_skin(uint64_t skin_id) const {
    return _impl && _impl->skins.find(skin_id) != _impl->skins.end();
}

bool RenderResourceRegistry::has_texture(uint64_t texture_id) const {
    return _impl && _impl->textures.find(texture_id) != _impl->textures.end();
}

}  // namespace core
}  // namespace zr
