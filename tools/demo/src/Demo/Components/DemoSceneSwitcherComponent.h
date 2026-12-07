#pragma once

#include <BECore/Scene/IComponent.h>

namespace BECore::Demo {

    /**
     * @brief The game side of the scene dropdown on its node's canvas: an option per loaded scene, the one of its own scene chosen (DemoSwitcherNames).
     *
     * The options are made at a scene update, since the scene manager is not complete while it loads, so before the first one (the editor
     * before a Play) the dropdown shows its placeholder and has none. The component only shows: the choice is answered by DemoGame.
     */
    class DemoSceneSwitcherComponent : public IComponent {
        BE_CLASS(DemoSceneSwitcherComponent, ICON = list)
    public:
        DemoSceneSwitcherComponent() = default;
        ~DemoSceneSwitcherComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& e);
    };

}  // namespace BECore::Demo
