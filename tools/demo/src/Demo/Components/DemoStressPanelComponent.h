#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>

namespace BECore::Demo {

    /**
     * @brief The game side of the object count of a stress scene (nodes/StressPanel): the number the label shows and the range of the slider.
     *
     * Publishes `demoStressCount`, the count of the StressState of its own scene, at every update of the scene that shows, and sets the slider's
     * range to 1..the scene's cap (DemoStressNames), so one screen document serves every stress scene. The slider's action is answered by
     * DemoGame::SetStressCount, which the control API's `set_count` shares, so the screen cannot disagree with the game. Hides the plate in a scene whose
     * row is not `counted` (`style.visible` of an element of the screen document, so a Save writes nothing). Does nothing in a scene that has
     * no row in DemoStressNames or no StressStateComponent.
     */
    class DemoStressPanelComponent : public IComponent {
        BE_CLASS(DemoStressPanelComponent, ICON = sliders - horizontal)
    public:
        DemoStressPanelComponent() = default;
        ~DemoStressPanelComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);
    };

}  // namespace BECore::Demo
