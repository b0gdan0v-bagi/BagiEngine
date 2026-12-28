#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec4.h>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace BECore {

    // References of the shaders for the tests: the engine calls nothing of this header

    /// What the metallic-roughness model reads of a surface; the lit Slang shaders (`config/shaders/Pbr.slangh`) must compute the same.
    /// Every colour is linear.
    struct PbrSurface {
        Vec3 albedo{1.0f, 1.0f, 1.0f};  ///< the texel times the tint
        float metallic = 0.0f;          ///< 0 a dielectric, 1 a metal
        float roughness = 1.0f;         ///< 0 a mirror, 1 fully rough
        Vec3 emissive;                  ///< what the surface gives off by itself; may exceed 1, so the bloom takes it
    };

    /// The floor of the roughness: below it the GGX peak of a point light is a single pixel of enormous value, which no output keeps
    constexpr float kMinRoughness = 0.045f;
    /// The floor of dot(normal, toViewer): at 0 the visibility term divides by 0
    constexpr float kMinNormalDotView = 0.0001f;
    /// The reflectance of a dielectric at normal incidence (glTF's 4 percent)
    constexpr float kDielectricF0 = 0.04f;
    /// The largest colour a pass writes or takes from the HDR picture, under the largest half float
    constexpr float kLargestHdrColor = 64000.0f;

    namespace PbrDetails {
        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr float kHalf = 0.5f;

        // The analytic split-sum fit of Karis ("Physically Based Shading on Mobile"): `c0 * roughness + c1`, then the bias and the scale of the
        // exp2 fall-off over the view angle.
        constexpr Vec4 kFitC0{-1.0f, -0.0275f, -0.572f, 0.022f};
        constexpr Vec4 kFitC1{1.0f, 0.0425f, 1.04f, -0.04f};
        constexpr float kFitViewDecay = -9.28f;
        constexpr float kFitScale = 1.04f;

        [[nodiscard]] constexpr float Saturate(float value) {
            return std::clamp(value, 0.0f, 1.0f);
        }

        [[nodiscard]] constexpr float ClampRoughness(float roughness) {
            return std::clamp(roughness, kMinRoughness, 1.0f);
        }
    }  // namespace PbrDetails

    /// The part of the albedo that scatters: a metal has none
    [[nodiscard]] constexpr Vec3 PbrDiffuseColor(const PbrSurface& surface) {
        return surface.albedo * (1.0f - PbrDetails::Saturate(surface.metallic));
    }

    /// The reflectance at normal incidence: a dielectric's is grey, a metal's is its albedo
    [[nodiscard]] constexpr Vec3 PbrSpecularF0(const PbrSurface& surface) {
        const float metallic = PbrDetails::Saturate(surface.metallic);
        return Vec3{kDielectricF0, kDielectricF0, kDielectricF0} * (1.0f - metallic) + surface.albedo * metallic;
    }

    /// The specular lobe of one light for the factor `NL`: `pi * D * Vis * F * NL` per colour channel, GGX with the height-correlated Smith
    /// visibility and Schlick's Fresnel. All vectors are unit and in one space; 0 for a light behind the surface.
    ///
    /// The engine's light units have no division by pi: a light of intensity 1 gives a surface facing it `albedo`, not `albedo / pi`. A
    /// physical BRDF would divide the diffuse by pi, so the specular, written for physical units, is multiplied by pi to stay beside it.
    [[nodiscard]] inline Vec3 PbrSpecularResponse(const PbrSurface& surface, const Vec3& normal, const Vec3& toViewer, const Vec3& toLight) {
        const float normalDotLight = Dot(normal, toLight);
        if (normalDotLight <= 0.0f) {
            return {};
        }
        const float normalDotView = std::max(Dot(normal, toViewer), kMinNormalDotView);
        const Vec3 half = (toLight + toViewer).Normalized();
        const float normalDotHalf = PbrDetails::Saturate(Dot(normal, half));
        const float viewDotHalf = PbrDetails::Saturate(Dot(toViewer, half));

        const float alpha = PbrDetails::ClampRoughness(surface.roughness) * PbrDetails::ClampRoughness(surface.roughness);
        const float alphaSquared = alpha * alpha;

        const float denominator = normalDotHalf * normalDotHalf * (alphaSquared - 1.0f) + 1.0f;
        const float distribution = alphaSquared / (PbrDetails::kPi * denominator * denominator);

        const float viewTerm = normalDotLight * std::sqrt(normalDotView * normalDotView * (1.0f - alphaSquared) + alphaSquared);
        const float lightTerm = normalDotView * std::sqrt(normalDotLight * normalDotLight * (1.0f - alphaSquared) + alphaSquared);
        const float visibility = PbrDetails::kHalf / (viewTerm + lightTerm);

        const float oneMinusVh = 1.0f - viewDotHalf;
        const float schlick = oneMinusVh * oneMinusVh * oneMinusVh * oneMinusVh * oneMinusVh;
        const Vec3 f0 = PbrSpecularF0(surface);
        const Vec3 fresnel = f0 + (Vec3{1.0f, 1.0f, 1.0f} - f0) * schlick;

        return fresnel * (PbrDetails::kPi * distribution * visibility * normalDotLight);
    }

    /// What one light of radiance 1 gives, per colour channel: `(diffuseColor + pi * D * Vis * F) * NL`. Multiply it by the light's colour times
    /// its intensity (for a local light also the falloff and the cone, for the sun the share the shadow lets through).
    [[nodiscard]] inline Vec3 PbrLightResponse(const PbrSurface& surface, const Vec3& normal, const Vec3& toViewer, const Vec3& toLight) {
        const float normalDotLight = std::max(0.0f, Dot(normal, toLight));
        return PbrDiffuseColor(surface) * normalDotLight + PbrSpecularResponse(surface, normal, toViewer, toLight);
    }

    /// What passes through a translucent surface from one light of radiance 1 on its far side, per channel: `translucency * diffuseColor *
    /// max(0, dot(-normal, toLight))`, `normal` being the one turned to the viewer. 0 for a light on the viewer's side. The sun's alone: multiply it
    /// by its colour, intensity and shadow share.
    [[nodiscard]] inline Vec3 PbrTransmissionResponse(const PbrSurface& surface, const Vec3& normal, const Vec3& toLight, float translucency) {
        return PbrDiffuseColor(surface) * (translucency * std::max(0.0f, -Dot(normal, toLight)));
    }

    /// The split-sum fit of the environment BRDF: x scales the reflectance at normal incidence, y is added to it
    [[nodiscard]] inline Vec2 PbrEnvBrdf(float roughness, float normalDotView) {
        const float clampedNormalDotView = std::max(normalDotView, kMinNormalDotView);
        const float rough = PbrDetails::ClampRoughness(roughness);
        const Vec4 r = PbrDetails::kFitC0 * rough + PbrDetails::kFitC1;
        const float bias = std::min(r.x * r.x, std::exp2(PbrDetails::kFitViewDecay * clampedNormalDotView)) * r.x + r.y;
        return {-PbrDetails::kFitScale * bias + r.z, PbrDetails::kFitScale * bias + r.w};
    }

    /// The specular part of the ambient response: the light every direction brings, reflected
    [[nodiscard]] inline Vec3 PbrAmbientSpecularResponse(const PbrSurface& surface, const Vec3& normal, const Vec3& toViewer) {
        const Vec2 fit = PbrEnvBrdf(surface.roughness, Dot(normal, toViewer));
        const Vec3 f0 = PbrSpecularF0(surface);
        return f0 * fit.x + Vec3{fit.y, fit.y, fit.y};
    }

    /// What the ambient light of radiance 1 gives, per colour channel: `diffuseColor + F0 * A + B`. No shadow and no `NL`: the ambient comes
    /// from every side. The emission is a plain add of `surface.emissive` by the caller.
    [[nodiscard]] inline Vec3 PbrAmbientResponse(const PbrSurface& surface, const Vec3& normal, const Vec3& toViewer) {
        return PbrDiffuseColor(surface) + PbrAmbientSpecularResponse(surface, normal, toViewer);
    }

    /// The metallic and the roughness a surface takes from its factors and a texel of the metallic-roughness map (a data texture): the green
    /// channel multiplies the roughness, the blue one the metallic, red is not read. A white texel (no map) leaves the factors.
    [[nodiscard]] constexpr Vec2 PbrMetallicRoughness(float metallicFactor, float roughnessFactor, const Vec3& texel) {
        return {metallicFactor * texel.z, roughnessFactor * texel.y};
    }

    /// The share of the ambient light an occlusion map lets through: `1 + strength * (texel - 1)`, the red channel of the texel. Strength 0 or a
    /// white texel is 1. It multiplies the ambient response alone, never the sun, the local lights or the emission.
    [[nodiscard]] constexpr float PbrOcclusion(float strength, float texelRed) {
        return 1.0f + strength * (texelRed - 1.0f);
    }

    /// What a surface gives off by itself with an emissive map: the factor times the texel (sRGB decoded to linear by the sampler), per channel
    [[nodiscard]] constexpr Vec3 PbrEmission(const PbrSurface& surface, const Vec3& texel) {
        return {surface.emissive.x * texel.x, surface.emissive.y * texel.y, surface.emissive.z * texel.z};
    }

    /// A colour that a float target keeps finite (`config/shaders/Finite.slangh`)
    [[nodiscard]] constexpr Vec3 HoldHdr(const Vec3& color) {
        return {std::min(color.x, kLargestHdrColor), std::min(color.y, kLargestHdrColor), std::min(color.z, kLargestHdrColor)};
    }

}  // namespace BECore
