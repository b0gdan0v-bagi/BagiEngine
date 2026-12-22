#include "SceneCamera2DSystem.h"

#include <BECore/Scene/Components/Camera2DComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>

namespace BECore {

    void SceneCamera2DSystem::AddCamera(const Camera2DComponent& camera, PassKey<Camera2DComponent>) {
        _cameras.push_back(&camera);
    }

    void SceneCamera2DSystem::RemoveCamera(const Camera2DComponent& camera, PassKey<Camera2DComponent>) {
        _cameras.erase(std::remove(_cameras.begin(), _cameras.end(), &camera), _cameras.end());
    }

    ViewTransform SceneCamera2DSystem::FindViewTransform(Vec2 viewSize) const {
        if (viewSize.x <= 0.0f || viewSize.y <= 0.0f) {
            return {};
        }
        for (const Camera2DComponent* const camera : _cameras) {
            if (!SceneSpatialSystem::IsShown(*camera)) {
                continue;
            }
            if (const Optional<ViewTransform> transform = camera->MakeViewTransform(viewSize)) {
                return *transform;
            }
        }
        return {};
    }

}  // namespace BECore
