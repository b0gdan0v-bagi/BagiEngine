#include "EditorPlayCommands.h"

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    EditorPlayModel ReadEditorPlayModel() {
        EditorPlayModel model;
        model.Sync(CoreManager::GetPlaySession().IsEditing(), CoreManager::GetPause().IsPaused(), CoreManager::GetTime().GetTimeScale());
        return model;
    }

    namespace {

        /// A command is emitted inside the request that asked for it: a client's plays and clears its own values, never the person's
        bool IsAskedByClient() {
            return CoreManager::GetControlService().GetCurrentClient() != nullptr;
        }

    }  // namespace

    void PlayOnTestValuesBeforeClientModeSwitch() {
        PlaySession& session = CoreManager::GetPlaySession();
        if (IsAskedByClient() && session.IsEditing()) {
            session.RequestPlay(ScriptStoreSide::Test);
        }
    }

    bool RunEditorPlayCommand(PoolString id, StringView argument) {
        using namespace EditorCommandIds;
        const EditorPlayModel model = ReadEditorPlayModel();
        PlayPause& pause = CoreManager::GetPause();
        if (id == kPlayPlay) {
            PlaySession& session = CoreManager::GetPlaySession();
            if (session.IsEditing()) {
                session.RequestPlay(IsAskedByClient() ? ScriptStoreSide::Test : ScriptStoreSide::Person);
            } else {
                session.RequestStop();
            }
        } else if (id == kPlayPause) {
            const bool resume = model.GetState() == EditorPlayState::Paused;
            // A manual clock is a pause that only `step` advances
            if (model.CanPause() && !(resume && CoreManager::GetControlService().IsManualClock())) {
                pause.SetPaused(!resume);
            }
        } else if (id == kPlayStep) {
            if (model.CanStep()) {
                pause.RequestSteps(1, kDefaultStepSeconds);
            }
        } else if (id == kPlayTimeScale) {
            const Optional<double> scale = StringUtils::ParseNumber<double>(argument);
            if (model.CanSetSpeed() && scale && *scale >= Time::kMinTimeScale && *scale <= Time::kMaxTimeScale) {
                CoreManager::GetTime().SetTimeScale(*scale);
            }
        } else if (id == kPlayClearSaves) {
            ScriptStore& store = CoreManager::GetScriptStore();
            store.Clear(IsAskedByClient() ? ScriptStoreSide::Test : store.GetSide());
        } else {
            return false;
        }
        return true;
    }

}  // namespace BECore
