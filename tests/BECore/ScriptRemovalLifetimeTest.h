#pragma once

#include <BECore/Scene/IComponent.h>
#include <Common/DestroyTally.h>

namespace BECore::InputEvents {
    struct ActionEvent;
}

namespace BECore::Tests {

    /// A native component that hears the actions of its scene and counts its own end, both into what the case gives it
    class LifetimeProbeComponent : public IComponent {
        BE_CLASS(LifetimeProbeComponent)
    public:
        LifetimeProbeComponent() = default;
        ~LifetimeProbeComponent() override = default;

        int* heard = nullptr;
        Optional<DestroyTally> end;

        void OnAttached() override;

    private:
        void OnAction(const InputEvents::ActionEvent& event);
    };

}  // namespace BECore::Tests
