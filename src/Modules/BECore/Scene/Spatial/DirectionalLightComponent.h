#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/Render3D/Lighting.h>
#include <BECore/Scene/IComponent.h>
#include <cstdint>

namespace BECore {

    class SceneSpatialSystem;

    /// The directional light and the ambient light of the 3D pass of a scene, turned by its node (`Scene/Spatial/CLAUDE.md`)
    class DirectionalLightComponent : public IComponent {
        BE_CLASS(DirectionalLightComponent, ICON = sun, CATEGORY = render)
    public:
        DirectionalLightComponent() = default;
        ~DirectionalLightComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        bool IsSpatial() const override {
            return true;
        }
        void OnAttached() override;
        void OnDetached() override;

        /// Travels along the node's -Z; the fixed shadow box is centered on the node's place in the world. Needs a node
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] DirectionalLight MakeLight() const;
        BE_CPP_ONLY("engine: SceneSpatialSystem") [[nodiscard]] Ambient MakeAmbient() const;

        BE_REFLECT_FIELD Color _color{255, 255, 255, 255};
        BE_REFLECT_FIELD float _intensity = 1.0f;
        BE_REFLECT_FIELD Color _ambientColor{255, 255, 255, 255};
        BE_REFLECT_FIELD float _ambientIntensity = Ambient{}.intensity;
        BE_REFLECT_FIELD bool _castShadow = false;
        BE_REFLECT_FIELD float _shadowRadius = DirectionalShadow::kDefaultRadius;             ///< DirectionalShadow::radius
        BE_REFLECT_FIELD uint32_t _shadowResolution = DirectionalShadow::kDefaultResolution;  ///< DirectionalShadow::resolution
        BE_REFLECT_FIELD float _shadowBias = DirectionalShadow::kDefaultBias;                 ///< DirectionalShadow::bias
        BE_REFLECT_FIELD uint32_t _shadowCascades = 0;                                        ///< DirectionalShadow::cascades
        BE_REFLECT_FIELD float _shadowDistance = DirectionalShadow::kDefaultDistance;         ///< DirectionalShadow::distance

    private:
        SceneSpatialSystem* _system = nullptr;  // set while registered
    };

}  // namespace BECore
