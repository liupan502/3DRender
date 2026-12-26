#pragma once

#include <core/renderers/quad_renderer.h>

namespace zr {
namespace core {

/// Debug-only overlay pass that previews the cascade shadow map array as a
/// 2x2 grid of depth-visualized layers. Added to the pipeline profile only when
/// ShadowDebugMode::AtlasPreview is enabled.
class ShadowDebugRenderer : public QuadRenderer {
public:
    static constexpr const char* kShadowDebugColorResource =
        "shadow_debug_pass_color_output";

    ShadowDebugRenderer() = default;

    void declare_pass(FgRenderPass& renderpass, const PassDeclareContext& ctx) override;

protected:
    void prepare_desc(const RenderFrameContext& ctx, FgRenderPass& renderpass,
                      const PassResources& res) override;
};

}  // namespace core
}  // namespace zr
