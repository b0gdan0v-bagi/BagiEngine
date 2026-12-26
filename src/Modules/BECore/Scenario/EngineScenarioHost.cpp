#include "EngineScenarioHost.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scene/SceneManager.h>

namespace BECore {

    bool EngineScenarioHost::IsEditorRunMode() const {
        return _runMode() == RunMode::Editor;
    }

    bool EngineScenarioHost::IsPlayRunning() const {
        return !CoreManager::GetPlaySession().IsEditing();
    }

    void EngineScenarioHost::ClearTestValues() {
        CoreManager::GetScriptStore().Clear(ScriptStoreSide::Test);
    }

    String EngineScenarioHost::GetOpenScene() const {
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        const Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        if (scene == nullptr) {
            return {};
        }
        const StringView name = scene->GetName().ToStringView();
        return String(name.begin(), name.end());
    }

    bool EngineScenarioHost::OpenScene(StringView name) {
        SceneManager* const scenes = CoreManager::FindSceneManager();
        // A name of a file is never interned: a scene that is loaded has its name in the pool already
        const Optional<PoolString> known = PoolString::Find(name);
        if (scenes == nullptr || !known || scenes->GetSceneByName(*known) == nullptr) {
            return false;
        }
        scenes->SetActiveScene(*known);
        return true;
    }

}  // namespace BECore
