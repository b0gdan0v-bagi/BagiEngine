#include "DirectionalLightComponent.h"

#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <Generated/DirectionalLightComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr Vec3 kLightAxis{0.0f, 0.0f, -1.0f};

    }  // namespace

    void DirectionalLightComponent::OnAttached() {
        _registration.Attach(GetNode().TryGetScene(), [this](SceneSpatialSystem& system) { system.AddLight(*this, {}); });
    }

    void DirectionalLightComponent::OnDetached() {
        _registration.Detach([this](SceneSpatialSystem& system) { system.RemoveLight(*this, {}); });
    }

    DirectionalLight DirectionalLightComponent::MakeLight() const {
        const Mat4 world = GetSpatialWorld(GetNode());
        DirectionalLight light;
        light.direction = GetSpatialDirection(world, kLightAxis);
        light.color = _color;
        light.intensity = _intensity;
        if (_castShadow) {
            light.shadow = DirectionalShadow{world.TransformPoint({}), _shadowRadius, _shadowResolution, _shadowBias, _shadowCascades, _shadowDistance};
        }
        return light;
    }

    Ambient DirectionalLightComponent::MakeAmbient() const {
        return {_ambientColor, _ambientIntensity};
    }

}  // namespace BECore
