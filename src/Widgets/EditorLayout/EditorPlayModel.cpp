#include "EditorPlayModel.h"

namespace BECore {

    void EditorPlayModel::Sync(bool editing, bool paused, double timeScale) {
        if (editing) {
            _state = EditorPlayState::Stopped;
        } else {
            _state = paused ? EditorPlayState::Paused : EditorPlayState::Playing;
        }
        _timeScale = timeScale;
    }

}  // namespace BECore
