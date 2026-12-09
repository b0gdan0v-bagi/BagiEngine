#include "DemoGame.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Bindings/BindingData.h>
#include <BECore/Cook/ContentCooker.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Demo/DemoNames.h>
#include <Events/InputEvents.h>
#include <Generated/DemoGame.gen.hpp>
#include <Stress/StressContext.h>

namespace BECore::Demo {

    namespace {

        // Strict values, as ReadBindings reads: a release reads the cooked file
        const CookableConfig<BindingsDocument> kBindingsCooker{DemoNames::bindingsConfig, true};
        const CookableConfig<BindingsDocument> kBoardBindingsCooker{DemoBoardNames::bindingsConfig, true};

    }  // namespace

    PoolString DemoGame::GetName() const {
        return DemoNames::game;
    }

    PoolString DemoGame::GetSceneName() const {
        const auto& commandLine = CoreManager::GetCommandLine();
        if (commandLine.HasFlag(DemoBoardNames::flag)) {
            return DemoBoardNames::scene;
        }
        if (commandLine.HasFlag(DemoPhysicsNames::flag)) {
            return DemoPhysicsNames::scene;
        }
        return DemoNames::scene;
    }

    void DemoGame::Start() {
        _control.NoteChange();
        Subscribe<InputEvents::ActionEvent, &DemoGame::OnAction>(this);
    }

    void DemoGame::Stop() {
        UnsubscribeAll();
    }

    void DemoGame::SwitchScene(PoolString name) {
        SceneManager& scenes = CoreManager::GetSceneManager();
        Scene* const shown = scenes.GetActiveScene();
        scenes.SetActiveScene(name);
        if (scenes.GetActiveScene() != shown) {
            if (shown) {
                Stress::ReleaseStressScene(*shown);
            }
            _control.NoteChange();
        }
    }

    void DemoGame::OnAction(const InputEvents::ActionEvent& e) {
        if (e.action == DemoSwitcherNames::action) {
            SwitchScene(e.value);
        }
    }

}  // namespace BECore::Demo
