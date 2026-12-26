#include "ControlFileTouches.h"

#include <EASTL/algorithm.h>

namespace BECore {

    void ControlFileTouches::Record(PassKey<ControlService>, ControlClient& client, StringView path, ControlFileChange change) {
        auto* found = eastl::find_if(_touches.begin(), _touches.end(), [path](const ControlFileTouch& touch) { return StringView(touch.path) == path; });
        const bool waits = found != _touches.end() && !found->settled;
        // A later report of a file the person has not decided on leaves it one that was made
        const bool wasPastUndo = waits && found->pastUndo;
        // And a save over a change that waits leaves the wait that change's
        const bool savedOnly = change == ControlFileChange::Saved && (!waits || found->savedOnly);
        if (found == _touches.end() && _touches.size() == kCapacity) {
            found = _touches.begin();
        }
        if (found == _touches.end()) {
            _touches.emplace_back();
        } else {
            eastl::rotate(found, found + 1, _touches.end());
        }
        ControlFileTouch& touch = _touches.back();
        touch.sequence = _nextSequence++;
        touch.path.assign(path.data(), path.size());
        touch.client = &client;
        touch.pastUndo = wasPastUndo || change == ControlFileChange::PastUndo;
        touch.settled = false;
        touch.savedOnly = savedOnly;
        ++_version;
    }

    bool ControlFileTouches::Settle(uint64_t sequence) {
        auto* const found = eastl::find_if(_touches.begin(), _touches.end(), [sequence](const ControlFileTouch& touch) { return touch.sequence == sequence; });
        if (found == _touches.end()) {
            return false;
        }
        found->settled = true;
        ++_version;
        return true;
    }

}  // namespace BECore
