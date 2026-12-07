#include "Camera3DComponent.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <Generated/Camera3DComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr Vec3 kViewAxis{0.0f, 0.0f, -1.0f};
        constexpr Vec3 kUpAxis{0.0f, 1.0f, 0.0f};

    }  // namespace

    void Camera3DComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddCamera(*this, {});
        }
    }

    void Camera3DComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveCamera(*this, {});
            _system = nullptr;
        }
    }

    Camera3D Camera3DComponent::MakeCamera() const {
        const Mat4 world = GetSpatialWorld(GetNode());
        Camera3D camera;
        camera.position = world.TransformPoint({});
        camera.target = camera.position + GetSpatialDirection(world, kViewAxis);
        camera.up = GetSpatialDirection(world, kUpAxis);
        camera.fovYRadians = _fovYDegrees * kRadiansPerDegree;
        camera.nearPlane = _nearPlane;
        camera.farPlane = _farPlane;
        return camera;
    }

}  // namespace BECore
