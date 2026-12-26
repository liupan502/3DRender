#pragma once

#include <cstdint>

namespace rhi{
    enum SamplerFilterType
    {
        SF_NEAREST,
        SF_LINEAR,
        SF_ANISOTROPIC_NEAREST,
        SF_ANISOTROPIC_LINEAR
    };

    enum SamplerMipmapMode
    {
        SMM_NEAREST = 0,
        SMM_LINEAR = 1
    };

    enum SamplerAddressMode
    {
        SAM_REPEAT,
        SAM_MIRROR_REPEAT,
        SAM_CLAMP_EDGE,
        SAM_CLAMP_BORDER
    };

    enum SamplerCompareFunction
    {
        SCF_NEVER = 0,
        SCF_LESS = 1,
        SCF_EQUAL = 2,
        SCF_LESS_OR_EQUAL = 3,
        SCF_GREATER = 4,
        SCF_NOT_EQUAL = 5,
        SCF_GREATER_OR_EQUAL = 6,
        SCF_ALWAYS = 7
    };

    /// Logical border color modes supported by the RHI sampler abstraction.
    /// Legacy callers only used 0 (transparent black) and non-zero (integer
    /// opaque white); the additional float modes keep comparison samplers
    /// validation-clean while remaining backward compatible.
    enum SamplerBorderColor : uint32_t
    {
        SBC_FLOAT_TRANSPARENT_BLACK = 0,
        SBC_INT_OPAQUE_WHITE = 1,
        SBC_FLOAT_OPAQUE_WHITE = 2,
        SBC_FLOAT_OPAQUE_BLACK = 3
    };

    enum ShaderModuleType {
        SMT_NONE,
        SMT_VERTEX,
        SMT_FRAGMENT
    };

    enum PrimitiveTopology
    {
        PT_POINT_LIST,
        PT_LINE_LIST,
        PT_LINE_STRIP,
        PT_TRIANGLE_LIST,
        PT_TRIANGLE_STRIP,
        PT_TRIANGLE_FAN,
    };

    enum PolygonMode
    {
        PM_FILL,
        PM_LINE,
        PM_POINT,
    };

    enum CullMode
    {
        CM_NONE,
        CM_FRONT,
        CM_BACK,
        CM_FRONT_AND_BACK,
    };

    enum FrontFace
    {
        FF_COUNTER_CLOCKWISE,
        FF_CLOCKWISE,
    };

    enum CompareOp
    {
        CO_NEVER,
        CO_LESS,
        CO_EQUAL,
        CO_LESS_OR_EQUAL,
        CO_GREATER,
        CO_NOT_EQUAL,
        CO_GREATER_OR_EQUAL,
        CO_ALWAYS,
    };

    enum BlendFactor
    {
        BF_ZERO,
        BF_ONE,
        BF_SRC_ALPHA,
        BF_ONE_MINUS_SRC_ALPHA,
        BF_DST_ALPHA,
        BF_ONE_MINUS_DST_ALPHA,
        BF_SRC_COLOR,
        BF_ONE_MINUS_SRC_COLOR,
        BF_DST_COLOR,
        BF_ONE_MINUS_DST_COLOR,
    };

    enum BlendOp
    {
        BO_ADD,
        BO_SUBTRACT,
        BO_REVERSE_SUBTRACT,
        BO_MIN,
        BO_MAX,
    };

    enum SampleCount
    {
        SC_COUNT_1 = 1,
        SC_COUNT_2 = 2,
        SC_COUNT_4 = 4,
        SC_COUNT_8 = 8,
    };

    enum VertexInputRate
    {
        VIR_VERTEX,
        VIR_INSTANCE,
    };

    enum AttachmentLoadOp {
        ALO_LOAD = 0,
        ALO_CLEAR = 1,
        ALO_DONT_CARE = 2
    };

    enum AttachmentStoreOp {
        ASO_STORE = 0,
        ASO_DONT_CARE = 1
    };

    enum AttachmentType{
        ATTACHMENT_TYPE_COLOR = 0,
        ATTACHMENT_TYPE_DEPTH = 1,
        ATTACHMENT_TYPE_RESLOVE = 2,
        ATTACHMENT_TYPE_INPUT = 3,
        ATTACHMENT_TYPE_PRESERVE = 4
    };

    enum class DescriptorType : uint8_t {
        DT_NONE,
        DT_SAMPLER_2D,
        DT_UNIFORM_BUFFER,        
        DT_SHADER_STORAGE_BUFFER,
        DT_INPUT_ATTACHMENT
    };

    enum class ShaderStageType : uint8_t {
        SST_NONE        =    0,
        SST_VERTEX      =    0x1,
        SST_FRAGMENT    =    0x2,
        SST_COMPUTE     =    0x4,
    };

    inline bool sampler_compare_enable(SamplerCompareFunction scf) noexcept {
        return scf != SamplerCompareFunction::SCF_NEVER;
    }

    /// Resolve the effective mipmap filtering mode for a sampler request.
    /// A maximum LOD of zero (or less) disables mip selection entirely, so
    /// the inter-level filter falls back to nearest while level 0 is sampled.
    inline SamplerMipmapMode resolve_sampler_mipmap_mode(
            SamplerMipmapMode mode, float max_lod) noexcept {
        if (max_lod <= 0.0f) {
            return SamplerMipmapMode::SMM_NEAREST;
        }
        return mode;
    }

    inline CompareOp sampler_compare_function_to_compare_op(
            SamplerCompareFunction scf) noexcept {
        switch (scf) {
            case SamplerCompareFunction::SCF_NEVER:            return CompareOp::CO_NEVER;
            case SamplerCompareFunction::SCF_LESS:             return CompareOp::CO_LESS;
            case SamplerCompareFunction::SCF_EQUAL:            return CompareOp::CO_EQUAL;
            case SamplerCompareFunction::SCF_LESS_OR_EQUAL:    return CompareOp::CO_LESS_OR_EQUAL;
            case SamplerCompareFunction::SCF_GREATER:          return CompareOp::CO_GREATER;
            case SamplerCompareFunction::SCF_NOT_EQUAL:        return CompareOp::CO_NOT_EQUAL;
            case SamplerCompareFunction::SCF_GREATER_OR_EQUAL: return CompareOp::CO_GREATER_OR_EQUAL;
            case SamplerCompareFunction::SCF_ALWAYS:           return CompareOp::CO_ALWAYS;
            default:                                           return CompareOp::CO_NEVER;
        }
    }

    /// Resolve the effective border color. Comparison samplers must use a
    /// float opaque border color in Vulkan, so any legacy value (including
    /// transparent black) is promoted to float opaque white unless opaque
    /// black was explicitly requested.
    inline SamplerBorderColor resolve_sampler_border_color(
            uint32_t border_color, bool compare_enable) noexcept {
        if (compare_enable) {
            return border_color == static_cast<uint32_t>(
                       SamplerBorderColor::SBC_FLOAT_OPAQUE_BLACK)
                ? SamplerBorderColor::SBC_FLOAT_OPAQUE_BLACK
                : SamplerBorderColor::SBC_FLOAT_OPAQUE_WHITE;
        }
        switch (border_color) {
            case SBC_FLOAT_TRANSPARENT_BLACK:
                return SBC_FLOAT_TRANSPARENT_BLACK;
            case SBC_FLOAT_OPAQUE_WHITE:
                return SBC_FLOAT_OPAQUE_WHITE;
            case SBC_FLOAT_OPAQUE_BLACK:
                return SBC_FLOAT_OPAQUE_BLACK;
            case SBC_INT_OPAQUE_WHITE:
            default:
                return SBC_INT_OPAQUE_WHITE;
        }
    }

};