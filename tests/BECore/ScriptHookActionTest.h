#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore::Tests {

    /// Runs what the case gives it from the two hooks of a component that no script has
    class HookProbeComponent : public IComponent {
        BE_CLASS(HookProbeComponent)
    public:
        HookProbeComponent() = default;
        ~HookProbeComponent() override = default;

        MoveOnlyFunction<void()> detached;
        MoveOnlyFunction<void()> enabledChanged;

        void OnDetached() override;
        void OnEnabledChanged() override;
    };

}  // namespace BECore::Tests
