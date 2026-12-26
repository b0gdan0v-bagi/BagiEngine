#include "MainToolbarModel.h"

#include <Generated/MainToolbarModel.gen.hpp>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>

namespace BECore {

    namespace {

        constexpr const char* kPressPlayFirst = "Press Play first";

    }  // namespace

    TypedRef MainToolbarModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void MainToolbarModel::Update() {
        // The view is updated in place: made anew, its longer texts would be allocated on every frame
        const IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
        const IUndoTarget& target = EditorUndoRegistry::GetInstance().GetTarget();
        _view.canUndo = target.TakesSteps() && target.GetHistory().CanUndo();
        _view.undoTooltip = _view.canUndo ? "Undo" : "Nothing to undo";
        const Optional<WorkspaceId> workspace = host != nullptr ? host->GetActiveWorkspace() : Optional<WorkspaceId>{};
        _view.hasWorkspace = workspace.has_value();
        _view.workspace = workspace ? workspace->name : EnumUtils<EditorWorkspace>::ToPoolString(EditorWorkspace::Scene);
        _view.hasAppWorkspaces = host != nullptr && !host->GetAppWorkspaces().empty();
        _view.hasChatColumn = host != nullptr && host->HasChatColumn();
        _view.chatColumnShown = _view.hasChatColumn && host->IsChatColumnShown();
        const EditorPlayModel* const play = host != nullptr ? host->GetPlayModel() : nullptr;
        const EditorPlayModel stoppedGame;
        UpdatePlay(play != nullptr ? *play : stoppedGame);
    }

    void MainToolbarModel::UpdatePlay(const EditorPlayModel& play) {
        const EditorPlayState state = play.GetState();
        _view.stopped = state == EditorPlayState::Stopped;
        _view.playing = state == EditorPlayState::Playing;
        _view.paused = state == EditorPlayState::Paused;
        _view.canPause = play.CanPause();
        _view.canStep = play.CanStep();
        _view.canSetSpeed = play.CanSetSpeed();
        _view.speed = play.GetTimeScale();
        if (_view.speed != _labelledSpeed) {
            _labelledSpeed = _view.speed;
            _view.speedLabel = "{:g}x"_format(_view.speed);
        }
        _view.pauseTooltip = _view.canPause ? "Pause or resume the app" : kPressPlayFirst;
        _view.speedTooltip = _view.canSetSpeed ? "The speed of the running app" : kPressPlayFirst;
        if (_view.canStep) {
            _view.stepTooltip = "Step one frame while paused; hold to repeat";
        } else {
            _view.stepTooltip = _view.stopped ? kPressPlayFirst : "Pause the running app first";
        }
    }

    bool MainToolbarModel::RunCommand(StringView /*id*/, StringView /*argument*/) {
        return false;
    }

}  // namespace BECore
