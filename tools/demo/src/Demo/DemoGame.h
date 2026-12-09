#pragma once

#include <Demo/DemoGameControl.h>
#include <Events/SubscriptionHolder.h>
#include <Games/IGame.h>

namespace BECore::InputEvents {
    struct ActionEvent;
}  // namespace BECore::InputEvents

namespace BECore::Demo {

    /**
     * @brief The IGame of BagiDemo: no rules and no state, only which scene shows: at the start the demo's own, with DemoBoardNames::flag the board's or
     * with DemoPhysicsNames::flag the physics one, then the one its dropdown or the control API asks for. Everything else the demo does is a component of
     * a scene, so what a person edits in the editor is what runs.
     */
    class DemoGame : public IGame, public SubscriptionHolder {
        BE_CLASS(DemoGame)
    public:
        DemoGame() = default;
        ~DemoGame() override = default;

        PoolString GetName() const override;
        PoolString GetSceneName() const override;
        void Start() override;
        void Stop() override;
        IControllableGame* AsControllable() override {
            return &_control;
        }

        /// Shows the loaded scene @p name; the one that shows already changes nothing. A stress scene that is left lets go of what runs outside it
        /// (Stress::ReleaseStressScene); a call of SceneManager::SetActiveScene past this function does not
        void SwitchScene(PoolString name);

    private:
        void OnAction(const InputEvents::ActionEvent& e);

        DemoGameControl _control{*this};
    };

}  // namespace BECore::Demo
