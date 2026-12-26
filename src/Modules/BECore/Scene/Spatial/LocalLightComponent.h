#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/Lighting.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    class SceneSpatialSystem;

    /// What the point and spot light components share: a lamp at its node's place, which the 3D pass of the scene takes while it is shown
    /// (`Scene/Spatial/CLAUDE.md`)
    class LocalLightComponent : public IComponent {
        BE_CLASS(LocalLightComponent, CATEGORY = render)
    public:
        /// A lamp that keeps it shows on surfaces a few world units away
        static constexpr float kDefaultIntensity = 4.0f;

        LocalLightComponent() = default;
        ~LocalLightComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// At the node's place in the world. Needs a node
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] virtual LocalLight MakeLight() const = 0;

        BE_REFLECT_FIELD Color _color{255, 255, 255, 255};
        BE_REFLECT_FIELD float _intensity = kDefaultIntensity;      ///< LocalLight::intensity
        BE_REFLECT_FIELD float _range = LocalLight::kDefaultRange;  ///< world units, whatever the node's scale

    protected:
        /// The light to every side that the shared fields make at @p world
        [[nodiscard]] LocalLight MakePointLight(const Mat4& world) const;

    private:
        SceneSpatialSystem* _system = nullptr;  // set while registered
    };

}  // namespace BECore
