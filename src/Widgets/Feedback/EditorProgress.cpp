#include "EditorProgress.h"

#include <EASTL/algorithm.h>

namespace BECore {

    EditorProgressHandle EditorProgressRegistry::Register(EditorProgressSource source) {
        const uint64_t token = _nextToken++;
        _entries.push_back({token, std::move(source)});
        return EditorProgressHandle(token);
    }

    EditorProgressSummary EditorProgressRegistry::Collect() {
        EditorProgressSummary summary;
        for (Entry& entry : _entries) {
            const Optional<EditorProgress> progress = entry.source();
            if (!progress) {
                continue;
            }
            if (summary.first) {
                ++summary.others;
            } else {
                summary.first = progress;
            }
        }
        return summary;
    }

    void EditorProgressRegistry::Unregister(uint64_t token) {
        const auto found = eastl::find_if(_entries.begin(), _entries.end(), [token](const Entry& entry) { return entry.token == token; });
        if (found != _entries.end()) {
            _entries.erase(found);
        }
    }

}  // namespace BECore
