#include "StressGame.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Games/GameManager.h>
#include <Generated/StressGame.gen.hpp>
#include <Stress/RampController.h>
#include <Stress/StressNames.h>
#include <Stress/StressPage.h>

namespace BECore::Stress {

    namespace {

        /// The settings of the command line and of a page's address; a bad flag is logged once and the defaults stand
        StressSettings LoadSettings() {
            auto settings = ParseStressSettings(WithPageArguments(CoreManager::GetCommandLine()));
            if (!settings) {
                LOG_WARNING("Stress: {}; starting with the defaults", settings.error());
                // A phone shows no console, and a typo in the address would leave a scene that never measures
                ShowOnPage(settings.error());
                return StressSettings{};
            }
            if (settings->ramp) {
                settings->count = kRampStart;  // the ramp starts at its own count, so a big --stress-count is never built first
            }
            return *settings;
        }

    }  // namespace

    StressGame::StressGame() : _context(LoadSettings()), _control(_context.GetState(), [this] { ShowActiveScene(); }) {}

    IControllableGame* StressGame::AsControllable() {
        return &_control;
    }

    PoolString StressGame::GetName() const {
        return StressNames::game;
    }

    PoolString StressGame::GetSceneName() const {
        return SceneNameOf(GetState().GetScene());
    }

    void StressGame::SetObjectCount(uint32_t count) {
        _context.GetState().SetCount(count);
        SyncStateVersion();
    }

    void StressGame::ReloadRmlUiDocuments() {
        _context.ReloadRmlUiDocuments();
    }

    String StressGame::Describe() const {
        return Format("scene={} count={} language={}", ToFlagValue(GetState().GetScene()), GetState().GetCount(), ToFlagValue(GetState().GetLanguage()));
    }

    void StressGame::SyncStateVersion() {
        _stateVersion = GetState().Version();
    }

    void StressGame::ShowActiveScene() {
        // No scene manager before the start-up and in a test that has none: the scene is shown at the next start then
        if (SceneManager* manager = CoreManager::FindSceneManager()) {
            manager->SetActiveScene(GetSceneName());
        }
    }

    StressGame* StressGame::GetActive() {
        IGame* game = GameManager::GetInstance().GetActive();
        return game != nullptr ? game->Cast<StressGame>() : nullptr;
    }

}  // namespace BECore::Stress
