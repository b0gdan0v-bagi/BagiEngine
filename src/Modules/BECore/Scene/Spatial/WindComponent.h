#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/Wind3D.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    class SceneSpatialSystem;

    /// The wind of the 3D pass of a scene (`Scene/Spatial/CLAUDE.md`, "The pass"). It is not placed: it takes nothing from its node but whether
    /// it is shown
    class WindComponent : public IComponent {
        BE_CLASS(WindComponent, ICON = wind, CATEGORY = render)
    public:
        WindComponent() = default;
        ~WindComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;

        /// The numbers that are no wind
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// The wind of the fields at @p time, in seconds
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] Wind3D MakeWind(double time) const;

        /// Degrees about +Y: 0 blows toward +X, positive turns toward -Z (`Wind3D::yawRadians`)
        BE_REFLECT_FIELD float _yawDegrees = 0.0f;
        BE_REFLECT_FIELD float _strength = 1.0f;                           ///< `Wind3D::strength`
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float _gusts = 0.5f;  ///< `Wind3D::gusts`
        BE_REFLECT_FIELD float _gustSize = 10.0f;                          ///< `Wind3D::gustSize`
        BE_REFLECT_FIELD float _gustSpeed = 4.0f;                          ///< `Wind3D::gustSpeed`
        BE_REFLECT_FIELD float _swayFrequency = 0.8f;                      ///< `Wind3D::swayFrequency`

    private:
        SceneSpatialSystem* _system = nullptr;  // set while registered
    };

}  // namespace BECore
