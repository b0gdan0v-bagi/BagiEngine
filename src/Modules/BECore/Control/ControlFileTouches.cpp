#include "ControlFileTouches.h"

#include <EASTL/algorithm.h>

namespace BECore {

    void ControlFileTouches::Record(PassKey<ControlService>, ControlClient& client, StringView path) {
        auto* found = eastl::find_if(_touches.begin(), _touches.end(), [path](const ControlFileTouch& touch) { return StringView(touch.path) == path; });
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
    }

}  // namespace BECore
