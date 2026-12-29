#include "EngineScenarioHost.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/File/Path.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Profiler/FrameStats/FrameStatsCollector.h>
#include <BECore/Renderer/Shader/ShaderWorkFolder.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/Time.h>

namespace BECore {

    double EngineScenarioHost::GetFrameSeconds() const {
        return static_cast<double>(CoreManager::GetTime().GetDeltaTime());
    }

    Optional<double> EngineScenarioHost::GetLastGameFrameMs() const {
        const FrameStats* const frame = CoreManager::GetFrameStats().GetLast();
        if (frame == nullptr || frame->paused) {
            return std::nullopt;
        }
        // Not frameMs: that is end to end, the time outside the frame's own work included
        return frame->cpuMs;
    }

    String EngineScenarioHost::GetPictureFolder() const {
        const Path temp = SystemTempFolder();
        return temp.Empty() ? String() : String((temp / "bagi-scenario-pictures").View());
    }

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
