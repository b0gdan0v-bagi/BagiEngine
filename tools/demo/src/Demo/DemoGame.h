#pragma once

#include <Demo/DemoGameControl.h>
#include <Events/SubscriptionHolder.h>
#include <Games/IGame.h>

namespace BECore::InputEvents {
    struct ActionEvent;
}  // namespace BECore::InputEvents

namespace BECore::Demo {

    /**
     * @brief The IGame of BagiDemo: no rules, only which scene shows (and the object count of a stress scene, which is the scene's own state): at the start the demo's own, with DemoBoardNames::flag
     * the board's or with DemoPhysicsNames::flag or DemoPhysics3DNames::flag a physics one, then the one its dropdown or the control API asks for. Everything else the demo does is a component of a
     * scene, so what a person edits in the editor is what runs.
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

#if BE_WITH_EDITOR
        /// The demo is a content showcase: a chat in its editor is told the task is the open content
        [[nodiscard]] bool AgentsEditContent() const override {
            return true;
        }
#endif

        /// Shows the loaded scene @p name; the one that shows already changes nothing, and so does a scene this build does not offer
        /// (DemoStressNames::IsOffered). A stress scene that is left lets go of what runs outside it
        /// (Stress::ReleaseStressScene); a call of SceneManager::SetActiveScene past this function does not
        void SwitchScene(PoolString name);

        /// The object count of the stress scene that shows, null while another scene shows and in one that has no count (a row of DemoStressNames that is not `counted`)
        [[nodiscard]] Optional<uint32_t> GetStressCount() const;

        /// Sets the count of the stress scene that shows to @p count, which is the row's cap (DemoStressNames) at most. False, and nothing changed, while no
        /// stress scene with a count shows. The count moves the state version of the control API when it differs from the one shown. The slider and `set_count` both come here
        bool SetStressCount(uint32_t count);

    private:
        void OnAction(const InputEvents::ActionEvent& e);

        DemoGameControl _control{*this};
    };

}  // namespace BECore::Demo
