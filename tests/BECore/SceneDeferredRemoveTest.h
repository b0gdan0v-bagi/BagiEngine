#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneUpdateList.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    namespace SceneEvents {
        struct SceneUpdateEvent;
        struct SceneFixedUpdateEvent;
        struct SceneSimulationEvent;
    }  // namespace SceneEvents

}  // namespace BECore

namespace BECore::Tests {

    /// Joins the three update lists of its scene; @c action runs in every handler and @c detached in OnDetached()
    class RemovalProbe : public IComponent {
        BE_CLASS(RemovalProbe)
    public:
        RemovalProbe() = default;
        ~RemovalProbe() override = default;

        MoveOnlyFunction<void(SceneUpdateKind)> action;
        MoveOnlyFunction<void()> detached;

        void OnAttached() override;
        void OnDetached() override;
        /// So that one node holds a list of them for a removal to walk
        bool AllowsSeveral() const override {
            return true;
        }

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void OnFixedUpdate(const SceneEvents::SceneFixedUpdateEvent& event);
        void OnSimulation(const SceneEvents::SceneSimulationEvent& event);
        void Call(SceneUpdateKind kind);
    };

}  // namespace BECore::Tests
