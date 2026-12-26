#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <cstdint>

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
    struct SceneFixedUpdateEvent;
}  // namespace BECore::SceneEvents

namespace BECore::Tests {

    /**
     * @brief Moves its node on the fixed steps and counts the updates in a reflected field, which it writes to the UI variable `updates`; every few of
     * them it makes a child node where the node stands then.
     */
    class DumpWalkerTestComponent : public IComponent {
        BE_CLASS(DumpWalkerTestComponent)
    public:
        DumpWalkerTestComponent() = default;
        ~DumpWalkerTestComponent() override = default;

        BE_REFLECT_FIELD int32_t updates = 0;

        void OnAttached() override;

    private:
        void OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event);
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
    };

}  // namespace BECore::Tests
