#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Renderer/ViewTransform.h>
#include <BECore/Scene/SceneSystem.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>

namespace BECore {

    class Camera2DComponent;
    class Scene;

    /// The 2D cameras of a scene, in the order they were attached
    class SceneCamera2DSystem : public SceneSystem {
    public:
        explicit SceneCamera2DSystem(Scene& /*scene*/) {}

        /// Keeps no positions: a camera reads its node when the view is made
        void OnOriginShift(const OriginShift& /*shift*/) override {}

        void AddCamera(const Camera2DComponent& camera, PassKey<Camera2DComponent>);
        void RemoveCamera(const Camera2DComponent& camera, PassKey<Camera2DComponent>);

        /**
         * @brief The map from scene units to view units of the first camera that takes part (SceneSpatialSystem::IsShown()) and has a place;
         *        the identity without one, and for a view of no size
         */
        [[nodiscard]] ViewTransform FindViewTransform(Vec2 viewSize) const;

    private:
        Vector<const Camera2DComponent*> _cameras;
    };

}  // namespace BECore
