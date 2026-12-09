#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    /**
     * @brief Turns the node of the cube of the scene `StressCube` with the game clock, tilted so that its top face shows.
     *
     * It writes the whole rotation of the node's transform. Does nothing without a stress context (`FindStressContext`).
     */
    class StressCubeComponent : public IComponent {
        BE_CLASS(StressCubeComponent, CATEGORY = logic)
    public:
        StressCubeComponent() = default;
        ~StressCubeComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
    };

}  // namespace BECore::Stress
