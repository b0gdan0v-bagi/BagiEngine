#include "MainToolbarModel.h"

#include <Generated/MainToolbarModel.gen.hpp>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>

namespace BECore {

    TypedRef MainToolbarModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void MainToolbarModel::Update() {
        const IEditorLayoutHost* host = EditorLayoutHostRegistry::GetInstance().Get();
        _view = MainToolbarView{};
        const IUndoTarget& target = EditorUndoRegistry::GetInstance().GetTarget();
        _view.canUndo = target.TakesSteps() && target.GetHistory().CanUndo();
        if (_view.canUndo) {
            _view.undoTooltip = "Undo";
        }
        if (host == nullptr) {
            return;
        }
        const Optional<WorkspaceId> workspace = host->GetActiveWorkspace();
        _view.hasWorkspace = workspace.has_value();
        if (workspace) {
            _view.workspace = workspace->name;
        }
        _view.hasAppWorkspaces = !host->GetAppWorkspaces().empty();
        _view.hasChatColumn = host->HasChatColumn();
        _view.chatColumnShown = _view.hasChatColumn && host->IsChatColumnShown();
        const EditorPlayModel* play = host->GetPlayModel();
        if (play == nullptr) {
            return;
        }
        const EditorPlayState state = play->GetState();
        _view.stopped = state == EditorPlayState::Stopped;
        _view.playing = state == EditorPlayState::Playing;
        _view.paused = state == EditorPlayState::Paused;
        _view.canPause = play->CanPause();
        _view.canStep = play->CanStep();
        _view.canSetSpeed = play->CanSetSpeed();
        _view.speed = play->GetTimeScale();
    }

    bool MainToolbarModel::RunCommand(StringView /*id*/, StringView /*argument*/) {
        return false;
    }

}  // namespace BECore
