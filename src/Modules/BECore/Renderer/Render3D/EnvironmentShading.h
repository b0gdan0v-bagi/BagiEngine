#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/Render3D/PbrShading.h>
#include <BECore/Types/Containers.h>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace BECore {

    /// The light the environment gives and the fog it takes away, in linear light. The lit Slang shaders (`config/shaders/Environment.slangh`)
    /// must compute the same, by the same names; the cook and the bake (`Renderer/Environment/`) write the maps these functions read.
    /// Of the functions the engine calls EquirectUv(), EquirectDirection() and ShBasis() alone; the others are references for the tests.

    /// The number of spherical-harmonic coefficients of the irradiance: bands 0 to 2
    constexpr size_t kShCoefficients = 9;

    namespace EnvironmentDetails {
        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr float kTwoPi = 2.0f * kPi;
        constexpr float kHalf = 0.5f;

        // The real spherical-harmonic basis of Ramamoorthi and Hanrahan ("An Efficient Representation for Irradiance Environment Maps"), the
        // constants of the nine terms in the order of `ShBasis`.
        constexpr float kBand0 = 0.282095f;
        constexpr float kBand1 = 0.488603f;
        constexpr float kBand2Cross = 1.092548f;
        constexpr float kBand2Axial = 0.315392f;
        constexpr float kBand2Difference = 0.546274f;
        constexpr float kAxialThree = 3.0f;

        /// Below this the fog's `(1 - exp(-x)) / x` is its series: the direct form loses its digits to the subtraction
        constexpr float kSeriesLimit = 0.01f;
        constexpr float kSeriesSecond = 1.0f / 6.0f;
    }  // namespace EnvironmentDetails

    /// The point of the equirectangular image that a unit direction looks at, `u` and `v` in 0..1 with row 0 up: the image centre is -Z (where a
    /// `Camera3DComponent` looks), +X is at `u` 0.75, +Y at `v` 0. The direction straight up or down has no `u` of its own (any `u` is right).
    [[nodiscard]] inline Vec2 EquirectUv(const Vec3& direction) {
        const float u = EnvironmentDetails::kHalf + std::atan2(direction.x, -direction.z) / EnvironmentDetails::kTwoPi;
        const float v = EnvironmentDetails::kHalf - std::asin(std::clamp(direction.y, -1.0f, 1.0f)) / EnvironmentDetails::kPi;
        return {u, v};
    }

    /// Where `uv` of one sky lies in a pair texture, which holds two skies one above the other: the first (@p second false) in its upper half.
    /// `v` is first kept half a texel of the coarser level @p lod blends inside its own sky, so that no filtering reaches the other one.
    /// @p skyHeight is the height of level 0 of one sky, above 0.
    [[nodiscard]] inline Vec2 EnvironmentPairUv(const Vec2& uv, bool second, float lod, float skyHeight) {
        using namespace EnvironmentDetails;
        const float levelHeight = std::max(skyHeight / std::exp2(std::ceil(lod)), 1.0f);
        const float margin = kHalf / levelHeight;
        return {uv.x, (std::clamp(uv.y, margin, 1.0f - margin) + (second ? 1.0f : 0.0f)) * kHalf};
    }

    /// The unit direction of a point of the equirectangular image: the inverse of `EquirectUv`
    [[nodiscard]] inline Vec3 EquirectDirection(const Vec2& uv) {
        const float azimuth = (uv.x - EnvironmentDetails::kHalf) * EnvironmentDetails::kTwoPi;
        const float elevation = (EnvironmentDetails::kHalf - uv.y) * EnvironmentDetails::kPi;
        const float flat = std::cos(elevation);
        return {flat * std::sin(azimuth), std::sin(elevation), -flat * std::cos(azimuth)};
    }

    /// The unit direction that a pixel of the picture looks along, where @p clipX and @p clipY (-1 to 1, Y up) are its place in clip space. The
    /// three vectors are the camera's: @p forward unit, and @p right and @p up (perpendicular to it) already scaled by the half height of the view
    /// at distance 1, `up` by `tan(fovY / 2)` and `right` by that times the aspect (`SkyConstants`). The sky shader computes the same.
    [[nodiscard]] inline Vec3 SkyDirection(float clipX, float clipY, const Vec3& right, const Vec3& up, const Vec3& forward) {
        return (forward + right * clipX + up * clipY).Normalized();
    }

    /// The vector turned about +Y by the angle whose cosine and sine are given: the right-handed turn, +X goes toward -Z. The environment's yaw
    /// is turned about Y in the frame block as a cosine and a sine; the caller names which way it turns the lookup.
    [[nodiscard]] constexpr Vec3 RotateAboutY(const Vec3& v, float cosine, float sine) {
        return {cosine * v.x + sine * v.z, v.y, -sine * v.x + cosine * v.z};
    }

    /// The nine real spherical-harmonic basis values at a unit direction. The order is the one of the coefficients: the constant, then y, z, x,
    /// then xy, yz, 3z^2 - 1, xz and x^2 - y^2.
    [[nodiscard]] constexpr Array<float, kShCoefficients> ShBasis(const Vec3& direction) {
        using namespace EnvironmentDetails;
        return {kBand0,
                kBand1 * direction.y,
                kBand1 * direction.z,
                kBand1 * direction.x,
                kBand2Cross * direction.x * direction.y,
                kBand2Cross * direction.y * direction.z,
                kBand2Axial * (kAxialThree * direction.z * direction.z - 1.0f),
                kBand2Cross * direction.x * direction.z,
                kBand2Difference * (direction.x * direction.x - direction.y * direction.y)};
    }

    /// What a matte surface of albedo 1 facing `normal` gets from the environment, in the engine's light units (no division by pi: a sky of
    /// constant radiance `c` gives `c` in every direction). The coefficients are the radiance's projection on `ShBasis` with each band already
    /// times its cosine-lobe factor (pi, 2 pi / 3, pi / 4) and the whole divided by pi, so this is their plain dot with the basis. A bright sun
    /// makes the fit ring negative: each channel is clamped at 0.
    [[nodiscard]] constexpr Vec3 EnvironmentIrradiance(Span<const Vec3, kShCoefficients> coefficients, const Vec3& normal) {
        const Array<float, kShCoefficients> basis = ShBasis(normal);
        Vec3 sum;
        for (size_t i = 0; i < kShCoefficients; ++i) {
            sum = sum + coefficients[i] * basis[i];
        }
        return {std::max(sum.x, 0.0f), std::max(sum.y, 0.0f), std::max(sum.z, 0.0f)};
    }

    /// The level of the specular texture for a roughness: level `k` holds the lobe of roughness `k / topLevel` (level 0 is the sky itself), so
    /// the level is `roughness * topLevel` and the sampler's linear filter blends the two neighbours. `topLevel` is the level count less one.
    [[nodiscard]] constexpr float EnvironmentLod(float roughness, float topLevel) {
        return std::clamp(roughness * topLevel, 0.0f, topLevel);
    }

    /// The mirror direction of the view about the normal, both unit and pointing away from the surface: where the specular looks
    [[nodiscard]] constexpr Vec3 ReflectionVector(const Vec3& normal, const Vec3& toViewer) {
        return normal * (2.0f * Dot(normal, toViewer)) - toViewer;
    }

    /// What the environment gives a surface, per colour channel: `(diffuseColor * irradiance + (F0 * A + B) * prefiltered) * occlusion`.
    /// `irradiance` is `EnvironmentIrradiance` of the normal, `prefiltered` the level `EnvironmentLod` names read in `ReflectionVector`'s
    /// direction (both turned by the yaw first). Multiply by the environment's intensity; the emission is a plain add by the caller. With
    /// both radiances the flat ambient colour and the occlusion 1 it is `PbrAmbientResponse` times that colour.
    [[nodiscard]] inline Vec3 PbrEnvironmentResponse(const PbrSurface& surface, const Vec3& normal, const Vec3& toViewer, const Vec3& irradiance, const Vec3& prefiltered, float occlusion) {
        const Vec3 diffuse = PbrDiffuseColor(surface);
        const Vec3 specular = PbrAmbientSpecularResponse(surface, normal, toViewer);
        return {(diffuse.x * irradiance.x + specular.x * prefiltered.x) * occlusion, (diffuse.y * irradiance.y + specular.y * prefiltered.y) * occlusion,
                (diffuse.z * irradiance.z + specular.z * prefiltered.z) * occlusion};
    }

    /// The optical depth of the exponential fog along the view ray from the camera to a point, from `startDistance` to the point: the integral
    /// of the density `density * exp(-heightFalloff * (h - baseHeight))` over the ray, whose height `h` is linear in the distance. Exact, not
    /// stepped; a falloff of 0 is the plain `density * length`. `distance` is the length of the whole ray from the camera. 0 for a density at
    /// or below 0 and for a point nearer than the start. A very deep fog saturates to infinity, which `FogApply` takes as an opaque fog.
    [[nodiscard]] inline float FogOpticalDepth(float density, float heightFalloff, float baseHeight, float cameraHeight, float pointHeight, float distance, float startDistance) {
        using namespace EnvironmentDetails;
        const float length = distance - startDistance;
        if (density <= 0.0f || length <= 0.0f) {
            return 0.0f;
        }
        const float slope = (pointHeight - cameraHeight) / distance;
        const float heightAtStart = cameraHeight + slope * startDistance;
        // The density along the ray is `densityAtStart * exp(-x * t / length)`, `x` the falloff times the rise over the counted length; its
        // integral is `densityAtStart * length * (1 - exp(-x)) / x`, whose limit at x = 0 is 1.
        const float exponent = heightFalloff * slope * length;
        if (std::abs(exponent) < kSeriesLimit) {
            const float densityAtStart = density * std::exp(-heightFalloff * (heightAtStart - baseHeight));
            return densityAtStart * length * (1.0f - kHalf * exponent + kSeriesSecond * exponent * exponent);
        }
        if (exponent > 0.0f) {
            const float densityAtStart = density * std::exp(-heightFalloff * (heightAtStart - baseHeight));
            return densityAtStart * length * ((1.0f - std::exp(-exponent)) / exponent);
        }
        // Descending, the shape overflows where the density at the start underflows: the same integral from the denser end is `densityAtPoint *
        // length * (1 - exp(x)) / -x`, whose factors are never 0 times infinity
        const float densityAtPoint = density * std::exp(-heightFalloff * (pointHeight - baseHeight));
        return densityAtPoint * length * ((1.0f - std::exp(exponent)) / -exponent);
    }

    /// The colour seen through the fog: `fogColour + (colour - fogColour) * exp(-opticalDepth)`; depth 0 leaves the colour, a large one the fog's
    [[nodiscard]] inline Vec3 FogApply(const Vec3& colour, const Vec3& fogColour, float opticalDepth) {
        return fogColour + (colour - fogColour) * std::exp(-opticalDepth);
    }

}  // namespace BECore
