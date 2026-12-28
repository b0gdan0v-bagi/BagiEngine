#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/Render3D/EnvironmentShading.h>
#include <BECore/Types/Containers.h>
#include <cstdint>

namespace BECore {

    /// The second sky of a blend. Light is linear in radiance, so the sky, what mirrors it and the diffuse light are the linear mix of the two
    struct EnvironmentBlend3D {
        /// The diffuse light of the second sky, as `Environment3D::irradiance`
        Array<Vec3, kShCoefficients> irradiance{};
        /// 0 gives the first sky, 1 the second; clamped to that range. A value that is not finite drops the environment
        float weight = 0.0f;
    };

    /// The sky as the light of the lit instanced shaders (`Renderer/Environment/CLAUDE.md` says what the maps hold): what a surface gets from
    /// every direction in place of the flat `Ambient`, which a scene with an environment does not use
    struct Environment3D {
        /// The prefiltered radiance, the result of `IRenderer::CreateHdrTexture()` on `EnvironmentData::AsHdrImage()`; its own levels are the
        /// roughness levels. Null: no environment. With `blend` it is the pair texture, two skies of one size one above the other
        /// (`MakeEnvironmentPair()`, `LoadEnvironmentPairTexture()`)
        IntrusivePtr<ITexture> specular;
        /// The diffuse light as nine spherical-harmonic coefficients, `EnvironmentData::irradiance`
        Array<Vec3, kShCoefficients> irradiance{};
        /// How many levels of `specular` are the roughness levels, at least 1 and at most the texture's own
        uint32_t levelCount = 1;
        /// A factor of everything the environment gives, 0 or more
        float intensity = 1.0f;
        /// The turn of the sky about +Y in radians, positive turns the sky's +X toward -Z; any finite value
        float yawRadians = 0.0f;
        /// Whether the lit pass draws the environment as its background (level 0 of `specular`, the sky itself) before every instance. The
        /// sky does not depend on `intensity`: an environment of intensity 0 gives no light and may still show it. It is never fogged, and a
        /// scene with nothing to draw has no pass, so its sky is the clear colour
        bool showSky = true;
        /// A factor of the sky's linear light, above 0 and finite for the sky to be drawn; it lights nothing
        float skyIntensity = 1.0f;
        /// Set: `specular` holds two skies and the picture is their mix. `irradiance` is the first's, `levelCount` that of each
        Optional<EnvironmentBlend3D> blend;
    };

    /// Exponential fog along the view ray (`FogOpticalDepth` of `EnvironmentShading.h`), applied to the lit instanced shaders' colour last. The
    /// default is no fog
    struct Fog3D {
        Color color{255, 255, 255, 255};  ///< sRGB bytes, the colour of the air; the alpha is not used
        float density = 0.0f;             ///< per world unit at the base height; 0 and below: no fog
        float heightFalloff = 0.0f;       ///< per world unit of height: the density drops as e^(-falloff * (h - base)); 0 for the same at any height
        float baseHeight = 0.0f;          ///< world Y where the density is `density`
        float startDistance = 0.0f;       ///< world units from the camera before which there is no fog
    };

}  // namespace BECore
