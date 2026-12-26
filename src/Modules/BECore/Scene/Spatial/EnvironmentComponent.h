#pragma once

#include <BECore/Math/Angles.h>
#include <BECore/Math/Color.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/Environment3D.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    class SceneSpatialSystem;

    /// The sky, the light from it and the fog of the 3D pass of a scene (`Scene/Spatial/CLAUDE.md`, "The pass"). It is not placed: it takes nothing
    /// from its node but whether it is shown
    class EnvironmentComponent : public IComponent {
        BE_CLASS(EnvironmentComponent, ICON = cloud, CATEGORY = render)
    public:
        [[deprecated("use kDegreesToRadians")]] static constexpr float kRadiansPerDegree = kDegreesToRadians;
        /// A fog that is seen at tens of world units
        static constexpr float kDefaultFogDensity = 0.02f;

        EnvironmentComponent() = default;
        ~EnvironmentComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;

        /// The images that are not cooked, two skies that cannot be blended and the numbers that are no light or no fog
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// The fog of the fields; a density of 0 (no fog) unless `_fogEnabled`
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] Fog3D MakeFog() const;

        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] float GetYawRadians() const {
            return _yawDegrees * kDegreesToRadians;
        }

        /// The virtual path of the source image, a `.hdr` or a `.skybox.xml`; the loader reads the `.env` the cook (`BagiTextureCook`) made of it. Empty:
        /// no environment, and the fog still works
        BE_REFLECT_FIELD PoolString _environment;
        /// A second sky to blend with `environment`, named the same way. Empty: one sky. Both have one yaw, one intensity and the same sky switches
        BE_REFLECT_FIELD PoolString _blendEnvironment;
        /// The share of the second sky in the picture and its light: 0 is `environment`, 1 `blendEnvironment` (`EnvironmentBlend3D::weight`)
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _blendWeight = 0.0f;
        /// A factor of the light the environment gives, 0 or more (`Environment3D::intensity`)
        BE_REFLECT_FIELD float _intensity = 1.0f;
        /// Degrees about +Y, positive turns the sky's +X toward -Z (`Environment3D::yawRadians`)
        BE_REFLECT_FIELD float _yawDegrees = 0.0f;
        /// Whether the sky is the background of the pass
        BE_REFLECT_FIELD bool _showSky = true;
        /// A factor of the sky's linear light, above 0 (`Environment3D::skyIntensity`)
        BE_REFLECT_FIELD float _skyIntensity = 1.0f;

        BE_REFLECT_FIELD bool _fogEnabled = false;
        BE_REFLECT_FIELD Color _fogColor{255, 255, 255, 255};     ///< `Fog3D::color`
        BE_REFLECT_FIELD float _fogDensity = kDefaultFogDensity;  ///< `Fog3D::density`
        BE_REFLECT_FIELD float _fogHeightFalloff = 0.0f;          ///< `Fog3D::heightFalloff`
        BE_REFLECT_FIELD float _fogBaseHeight = 0.0f;             ///< `Fog3D::baseHeight`
        BE_REFLECT_FIELD float _fogStartDistance = 0.0f;          ///< `Fog3D::startDistance`

    private:
        SceneSpatialSystem* _system = nullptr;  // set while registered
    };

}  // namespace BECore
