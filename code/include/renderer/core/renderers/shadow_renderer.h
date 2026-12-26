#pragma once

#include <string>
#include <vector>

#include <core/renderers/render_pass_module.h>
#include <core/shadow_data.h>

namespace zr {
namespace core {

/// Light type handled by a ShadowRenderer pass instance.
enum class ShadowLightType {
    Directional,
    Spot,
    Point,
};

/// Depth-only shadow map pass. A pass instance writes one subresource of a
/// fixed-capacity shadow map image:
///  - Directional: one cascade layer of a 4-layer D32 Texture2DArray.
///  - Spot: one spot light layer of a 3-layer D32 Texture2DArray.
///  - Point: one cube face of a 3-cube (18-layer) D32 TextureCubeArray.
/// Each image is cleared to 1.0. When no light casts shadows or the slot is
/// unused the pass draws nothing.
class ShadowRenderer : public RenderPassModule {
public:
    static constexpr const char* kShadowMapResource = "shadow_pass_depth_output";
    static constexpr const char* kShadowMapImage = "shadow_pass_depth_output_img";
    static constexpr const char* kSpotShadowMapResource =
        "shadow_spot_pass_depth_output";
    static constexpr const char* kSpotShadowMapImage =
        "shadow_spot_pass_depth_output_img";
    static constexpr const char* kPointShadowMapResource =
        "shadow_point_pass_depth_output";
    static constexpr const char* kPointShadowMapImage =
        "shadow_point_pass_depth_output_img";

    static std::string cascade_resource_name(uint32_t cascade) {
        return std::string(kShadowMapResource) + "_" + std::to_string(cascade);
    }
    static std::string spot_resource_name(uint32_t slot) {
        return std::string(kSpotShadowMapResource) + "_" +
               std::to_string(slot);
    }
    static std::string point_face_resource_name(uint32_t cube_slot,
                                                uint32_t face) {
        return std::string(kPointShadowMapResource) + "_" +
               std::to_string(cube_slot) + "_" + std::to_string(face);
    }

    ShadowRenderer() = default;

    void set_shadow_type(ShadowLightType type) { _type = type; }
    ShadowLightType shadow_type() const { return _type; }

    void set_shadow_map_size(uint32_t size) {
        _shadow_map_size = normalize_shadow_map_resolution(size);
    }
    uint32_t shadow_map_size() const { return _shadow_map_size; }

    void set_cascade_index(uint32_t cascade) { _cascade_index = cascade; }
    uint32_t cascade_index() const { return _cascade_index; }

    void set_spot_slot(uint32_t slot) { _spot_slot = slot; }
    uint32_t spot_slot() const { return _spot_slot; }

    void set_point_slot(uint32_t slot, uint32_t face) {
        _point_slot = slot;
        _point_face = face;
    }
    uint32_t point_slot() const { return _point_slot; }
    uint32_t point_face() const { return _point_face; }

    void declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) override;
    void prepare(const RenderFrameContext& ctx, FgRenderPass& renderpass,
                 const PassResources& res) override;
    void execute(const RenderFrameContext& ctx, FgRenderPass& renderpass,
                 const PassResources& res) override;

private:
    std::shared_ptr<Pipeline> get_pipeline(const RenderFrameContext& ctx,
                                           const DrawItem& item,
                                           const MaterialSnapshot& material,
                                           const PassResources& res,
                                           bool cube_face);

    /// Draw shadow casters for one pass. When caster_indices is non-null it
    /// addresses RenderWorld::shadow_casters (directional per-cascade culling);
    /// otherwise the shared caster list is used (spot/point).
    void draw_casters(const RenderFrameContext& ctx, FgRenderPass& renderpass,
                      const PassResources& res, const glm::mat4& light_view_proj,
                      uint32_t shadow_ubo_slot, bool cube_face,
                      const std::vector<uint32_t>* caster_indices = nullptr);

    ShadowLightType _type{ShadowLightType::Directional};
    uint32_t _shadow_map_size{2048};
    uint32_t _cascade_index{0};
    uint32_t _spot_slot{0};
    uint32_t _point_slot{0};
    uint32_t _point_face{0};
    rhi::TextureRef _fallback_texture;
    rhi::SampleStateRef _fallback_sampler;
};

}  // namespace core
}  // namespace zr
