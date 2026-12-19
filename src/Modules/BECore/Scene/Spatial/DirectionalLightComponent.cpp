#include "DirectionalLightComponent.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <Generated/DirectionalLightComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr Vec3 kLightAxis{0.0f, 0.0f, -1.0f};

    }  // namespace

    void DirectionalLightComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddLight(*this, {});
        }
    }

    void DirectionalLightComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveLight(*this, {});
            _system = nullptr;
        }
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
