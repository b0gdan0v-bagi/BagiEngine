#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace BECore {

    /// ConstantsSlot::Frame of the lit pipeline: what the whole 3D pass shares. The bytes go to the device as they are; the Slang shader declares the same fields in the same order.
    struct FrameConstants {
        Mat4 viewProjection;  ///< projection * view of the camera
        Vec4 lightDirection;  ///< unit, world space, pointing TO the light (the opposite of the way it travels); w = 0
        Vec4 lightColor;      ///< linear rgb times the intensity; w = 1
        Vec4 ambientColor;    ///< linear rgb times the intensity; w = 1
    };

    /// ConstantsSlot::Draw of the lit pipeline: what one instance owns
    struct DrawConstants {
        Mat4 model;  ///< model to world
        Vec4 tint;   ///< linear rgb and the alpha as 0 to 1
    };

    /// ConstantsSlot::Frame of the depth-only pipeline that draws a shadow map; its Draw block is DrawConstants, of which the shader reads the model
    struct ShadowPassConstants {
        Mat4 lightViewProjection;  ///< projection * view of the light
    };

    /// ConstantsSlot::Frame of the shadowed lit pipeline (the shader `Lit3DShadowed`); its Draw block is DrawConstants
    struct ShadowedFrameConstants {
        FrameConstants lit;
        Mat4 lightViewProjection;  ///< the one the shadow map was drawn with
        Vec4 shadowParams;         ///< x: one texel of the map in UV; y: the depth bias in map depth units, which the shader grows with the slope; z, w: not read
    };

    /// One element of the instance buffer of the instanced pipelines: what DrawConstants gives a single draw, the part of the texture the
    /// instance shows and what the surface shaders (`Lit3DSurfaceInstanced`, `Lit3DSurfaceShadowedInstanced`) read besides; the others leave
    /// `params` alone, and its x the skinned shaders (`Lit3DSkinned`, `Lit3DSkinnedShadowed`, `ShadowDepth3DSkinned`) alone. The defaults
    /// change nothing of the mesh.
    struct InstanceData {
        Mat4 model;                           ///< model to world
        Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};    ///< linear rgb and the alpha as 0 to 1
        Vec4 uvRect{0.0f, 0.0f, 1.0f, 1.0f};  ///< in UV: xy where the part of the texture starts, zw its size
        /// x: the first joint matrix of the instance in the storage block, a whole number; y: the scale of the normal map; z: the alpha below
        /// which a pixel is dropped, 0 for none; w: not read
        Vec4 params{};
    };

    constexpr uint32_t kInstanceModelLocation = 3;  ///< the first of four, a column of `model` each
    constexpr uint32_t kInstanceTintLocation = 7;
    constexpr uint32_t kInstanceUvRectLocation = 8;
    constexpr uint32_t kInstanceParamsLocation = 9;

    /// PipelineDesc::storageStride of the skinned shaders: an element of the storage block is one column of a joint matrix, so the block is an
    /// array of Mat4 as it is. A joint matrix takes a vertex from the mesh at rest to the model in its pose, before InstanceData::model
    constexpr uint32_t kJointStorageStride = sizeof(Vec4);
    static_assert(sizeof(Mat4) == Mat4::kDimension * kJointStorageStride, "a joint matrix is its columns and nothing else");

    static_assert(std::is_standard_layout_v<InstanceData> && std::is_trivially_copyable_v<InstanceData> && sizeof(InstanceData) == 112, "InstanceData goes to the GPU as it is");

    /// The instance buffer layout of InstanceData
    [[nodiscard]] inline VertexLayout MakeInstanceDataLayout() {
        VertexLayout layout;
        layout.stride = sizeof(InstanceData);
        for (uint32_t column = 0; column < Mat4::kDimension; ++column) {
            layout.AddAttribute(kInstanceModelLocation + column, VertexFormat::Float4, static_cast<uint32_t>(offsetof(InstanceData, model) + column * sizeof(Vec4)));
        }
        layout.AddAttribute(kInstanceTintLocation, VertexFormat::Float4, offsetof(InstanceData, tint));
        layout.AddAttribute(kInstanceUvRectLocation, VertexFormat::Float4, offsetof(InstanceData, uvRect));
        layout.AddAttribute(kInstanceParamsLocation, VertexFormat::Float4, offsetof(InstanceData, params));
        return layout;
    }

    static_assert(sizeof(ShadowPassConstants) == 64 && sizeof(ShadowedFrameConstants) == 192, "the layout of the shadow shaders' constants");
    static_assert(sizeof(ShadowPassConstants) % kConstantsAlignment == 0 && sizeof(ShadowedFrameConstants) % kConstantsAlignment == 0, "a constant block is a multiple of kConstantsAlignment");
    static_assert(sizeof(ShadowPassConstants) <= kMaxFrameConstantsBytes && sizeof(ShadowedFrameConstants) <= kMaxFrameConstantsBytes, "a Frame block fits its slot");
    static_assert(std::is_trivially_copyable_v<ShadowPassConstants> && std::is_trivially_copyable_v<ShadowedFrameConstants>, "the bytes are copied to the device");
    static_assert(sizeof(FrameConstants) == 112 && sizeof(DrawConstants) == 80, "the layout of the lit shader's constants");
    static_assert(sizeof(FrameConstants) % kConstantsAlignment == 0 && sizeof(DrawConstants) % kConstantsAlignment == 0, "a constant block is a multiple of kConstantsAlignment");
    static_assert(sizeof(FrameConstants) <= kMaxFrameConstantsBytes && sizeof(DrawConstants) <= kMaxDrawConstantsBytes, "a constant block fits its slot");
    static_assert(std::is_trivially_copyable_v<FrameConstants> && std::is_trivially_copyable_v<DrawConstants>, "the bytes are copied to the device");

    namespace Details {
        constexpr float kSrgbLinearCutoff = 0.04045f;
        constexpr float kSrgbLinearDivisor = 12.92f;
        constexpr float kSrgbOffset = 0.055f;
        constexpr float kSrgbScale = 1.055f;
        constexpr float kSrgbGamma = 2.4f;
        constexpr float kByteMax = 255.0f;
        constexpr float kClipToUv = 0.5f;  // clip space is two units wide, UV one
    }  // namespace Details

    /// An sRGB value (0 to 1) as a linear one: the exact piecewise curve of the sRGB standard
    [[nodiscard]] inline float SrgbUnitToLinear(float encoded) {
        return encoded <= Details::kSrgbLinearCutoff ? encoded / Details::kSrgbLinearDivisor : std::pow((encoded + Details::kSrgbOffset) / Details::kSrgbScale, Details::kSrgbGamma);
    }

    /// An sRGB byte (0 to 255) as a linear float (0 to 1)
    [[nodiscard]] inline float SrgbToLinear(uint8_t value) {
        return SrgbUnitToLinear(static_cast<float>(value) / Details::kByteMax);
    }

    /// The inverse of SrgbToLinear(): a linear value (0 to 1) as the nearest sRGB byte
    [[nodiscard]] inline uint8_t LinearToSrgb(float linear) {
        const float encoded = linear <= Details::kSrgbLinearCutoff / Details::kSrgbLinearDivisor ? linear * Details::kSrgbLinearDivisor
                                                                                                 : Details::kSrgbScale * std::pow(linear, 1.0f / Details::kSrgbGamma) - Details::kSrgbOffset;
        return static_cast<uint8_t>(std::clamp(encoded, 0.0f, 1.0f) * Details::kByteMax + 0.5f);
    }

    /// The linear rgb of @p color (sRGB bytes) and its alpha as 0 to 1 (alpha is not a color, it is not converted)
    [[nodiscard]] inline Vec4 ColorToLinear(const Color& color) {
        return {SrgbToLinear(color.r), SrgbToLinear(color.g), SrgbToLinear(color.b), static_cast<float>(color.a) / Details::kByteMax};
    }

    /// The share of a directional light a surface gets: `max(0, dot(normal, toLight))`, both unit and in the same space. The lit Slang shader
    /// must compute the same.
    [[nodiscard]] constexpr float LambertTerm(const Vec3& normal, const Vec3& toLight) {
        return std::max(0.0f, Dot(normal, toLight));
    }

    /// Where a point of the light's clip space (after the divide by w) lies in the shadow map: u to the right, v from the top row down, since
    /// clip Y points up. The same on every backend; the shadowed lit Slang shader must compute the same.
    [[nodiscard]] constexpr Vec2 ShadowMapUv(const Vec3& ndc) {
        return {Details::kClipToUv + ndc.x * Details::kClipToUv, Details::kClipToUv - ndc.y * Details::kClipToUv};
    }

}  // namespace BECore
