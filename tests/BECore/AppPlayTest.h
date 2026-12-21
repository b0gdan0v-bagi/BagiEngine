#pragma once

#include <BECore/Scene/IComponent.h>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}  // namespace BECore::SceneEvents

namespace BECore::Tests {

    /**
     * @brief A component of a game that writes a field the scene file holds, and only while its game is active, as the engine asks of one that
     * reads a game's shared model: it hides the element `Panel` of the canvas of its node while the fake controllable game runs.
     */
    class PublishingTestComponent : public IComponent {
        BE_CLASS(PublishingTestComponent)
    public:
        void OnAttached() override;

        /// What a handler of any event does, one that arrives while the scenes are edited too
        void Publish();

        int32_t updates = 0;  // scene updates this object saw
        int32_t writes = 0;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
    };

}  // namespace BECore::Tests
