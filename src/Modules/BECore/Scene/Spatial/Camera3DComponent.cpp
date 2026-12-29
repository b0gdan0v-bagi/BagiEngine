#include "Camera3DComponent.h"

#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <Generated/Camera3DComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr Vec3 kViewAxis{0.0f, 0.0f, -1.0f};
        constexpr Vec3 kUpAxis{0.0f, 1.0f, 0.0f};

    }  // namespace

    void Camera3DComponent::OnAttached() {
        _registration.Attach(GetNode().TryGetScene(), [this](SceneSpatialSystem& system) { system.AddCamera(*this, {}); });
    }

    void Camera3DComponent::OnDetached() {
        _registration.Detach([this](SceneSpatialSystem& system) { system.RemoveCamera(*this, {}); });
    }

    Camera3D Camera3DComponent::MakeCamera() const {
        const Mat4 world = GetSpatialWorld(GetNode());
        Camera3D camera;
        camera.position = world.TransformPoint({});
        camera.target = camera.position + GetSpatialDirection(world, kViewAxis);
        camera.up = GetSpatialDirection(world, kUpAxis);
        camera.fovYRadians = _fovYDegrees * kDegreesToRadians;
        camera.nearPlane = _nearPlane;
        camera.farPlane = _farPlane;
        return camera;
    }

}  // namespace BECore
