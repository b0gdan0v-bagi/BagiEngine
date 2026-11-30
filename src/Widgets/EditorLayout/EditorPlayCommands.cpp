#include "EditorPlayCommands.h"

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/GamePause.h>
#include <BECore/Time/Time.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore {

    EditorPlayModel ReadEditorPlayModel() {
        EditorPlayModel model;
        model.Sync(CoreManager::GetPlaySession().IsEditing(), CoreManager::GetPause().IsPaused(), CoreManager::GetTime().GetTimeScale());
        return model;
    }

    bool RunEditorPlayCommand(PoolString id, StringView argument) {
        using namespace EditorCommandIds;
        const EditorPlayModel model = ReadEditorPlayModel();
        GamePause& pause = CoreManager::GetPause();
        if (id == kGamePlay) {
            PlaySession& session = CoreManager::GetPlaySession();
            if (session.IsEditing()) {
                session.RequestPlay();
            } else {
                session.RequestStop();
            }
        } else if (id == kGamePause) {
            const bool resume = model.GetState() == EditorPlayState::Paused;
            // A manual clock is a pause that only `step` advances
            if (model.CanPause() && !(resume && CoreManager::GetControlService().IsManualClock())) {
                pause.SetPaused(!resume);
            }
        } else if (id == kGameStep) {
            if (model.CanStep()) {
                pause.RequestSteps(1, kDefaultStepSeconds);
            }
        } else if (id == kGameTimeScale) {
            const Optional<double> scale = StringUtils::ParseNumber<double>(argument);
            if (model.CanSetSpeed() && scale && *scale >= Time::kMinTimeScale && *scale <= Time::kMaxTimeScale) {
                CoreManager::GetTime().SetTimeScale(*scale);
            }
        } else {
            return false;
        }
        return true;
    }

}  // namespace BECore
