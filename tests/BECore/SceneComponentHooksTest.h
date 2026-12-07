#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore::SceneEvents {
    struct SceneFixedUpdateEvent;
    struct SceneSimulationEvent;
}  // namespace BECore::SceneEvents

namespace BECore::Tests {

    /// Logs the fixed and simulation passes it runs in and its leaving of the tree, each under the name of its node
    class HookProbe : public IComponent {
        BE_CLASS(HookProbe)
    public:
        HookProbe() = default;
        ~HookProbe() override = default;

        MoveOnlyFunction<void()> onFixed;

        void OnAttached() override;
        void OnDetached() override;

    private:
        void OnFixed(const SceneEvents::SceneFixedUpdateEvent& event);
        void OnSimulation(const SceneEvents::SceneSimulationEvent& event);
    };

    /// Reports one warning that says what it finds above its node
    class PlacingProbe : public IComponent {
        BE_CLASS(PlacingProbe)
    public:
        PlacingProbe() = default;
        ~PlacingProbe() override = default;

        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
    };

}  // namespace BECore::Tests
