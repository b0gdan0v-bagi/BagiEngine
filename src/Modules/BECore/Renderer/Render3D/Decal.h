#pragma once

#include <BECore/Math/Angles.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Renderer/Render3D/Material.h>
#include <cstdint>

namespace BECore {

    /// Between the surface normal and the box's +Y: up to here a decal is whole
    inline constexpr float kDefaultDecalAngleFadeStart = 60.0f * kDegreesToRadians;
    /// From here on it is gone, so it does not smear down the sides of what it is projected onto
    inline constexpr float kDefaultDecalAngleFadeEnd = 80.0f * kDegreesToRadians;
    /// The stretch before Decal::drawDistance over which a decal goes, so that it does not pop
    inline constexpr float kDefaultDecalFadeRange = 2.0f;

    /**
     * @brief A box that projects a material onto the surfaces that lie inside it, lit as they are.
     *
     * The picture is laid on the box's local XZ plane as `MeshShape::Plane` has it (u along +X, v along +Z) and seen along -Y, so a box with no
     * turn marks a floor. Of the material are read `texture`, `tint`, `normalMap`, `normalScale`, `metallicRoughnessMap`, `metallic`,
     * `roughness`, `alphaCutoff`, the wraps of those maps and `uvRect`: not its emission, occlusion, translucency, sides or content of its own
     * (`asset`). Surfaces take decals by MeshInstance::receiveDecals and InstanceSet::receiveDecals.
     */
    struct Decal {
        Mat4 model;  ///< the box of side 1 about the origin to the world, size included; one of no volume is not drawn
        Material material;
        /// `Alpha` is lit and laid over the surface; `Add` and `Multiply` take no light, so the surface keeps its own shading
        BlendMode blend = BlendMode::Alpha;
        int32_t order = 0;  ///< a decal of a higher one lies on top
        /// Radians between the surface normal and the box's +Y: whole up to the start, gone from the end on
        float angleFadeStart = kDefaultDecalAngleFadeStart;
        float angleFadeEnd = kDefaultDecalAngleFadeEnd;
        float drawDistance = 0.0f;                 ///< from the camera, beyond which it is not drawn; 0 or less: no limit
        float fadeRange = kDefaultDecalFadeRange;  ///< the stretch before `drawDistance` over which it goes; 0 or less: at once
    };

}  // namespace BECore
