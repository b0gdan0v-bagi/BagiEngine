#pragma once

#include <BECore/PointerTargetComponentTest.h>
#include <BECore/Scene/Spatial/PointerTarget3DComponent.h>

namespace BECore::Tests {

    /// A PointerTarget3DComponent that logs its callbacks to its script, as PointerTargetTestComponent does in 2D
    class PointerTarget3DTestComponent : public PointerTarget3DComponent {
        BE_CLASS(PointerTarget3DTestComponent)
    public:
        PointerTarget3DTestComponent() = default;
        ~PointerTarget3DTestComponent() override = default;

        TargetScript* script = nullptr;

    protected:
        bool OnPointerPress(const PointerEvent& event) override;
        void OnPointerRelease(const PointerEvent& event) override;
        void OnPointerEnter(const PointerEvent& event) override;
        void OnPointerExit(const PointerEvent& event) override;
        void OnPointerDrag(const PointerEvent& event) override;

    private:
        /// Logs the call and runs the hook, which may destroy the component: nothing of it is read afterwards
        static void Note(TargetScript* script, TargetCall call, const PointerEvent& event);
    };

}  // namespace BECore::Tests
