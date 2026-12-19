#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore::Tests {

    /// Counts how often it was attached and runs what a test gives it there, to change the tree in the middle of the wiring
    class AttachProbe : public IComponent {
        BE_CLASS(AttachProbe)
    public:
        AttachProbe() = default;
        ~AttachProbe() override = default;

        int attaches = 0;
        MoveOnlyFunction<void()> onAttach;

        void OnAttached() override;
    };

}  // namespace BECore::Tests
