#include "EditorPanelRegistry.h"

namespace BECore {

    EditorPanelHandle EditorPanelRegistry::Register(PoolString id, IEditorPanel& panel) {
        const uint64_t token = _nextToken++;
        _entries.push_back(Entry{id, &panel, token});
        return EditorPanelHandle(token);
    }

    IEditorPanel* EditorPanelRegistry::Find(PoolString id) const {
        for (const Entry& entry : _entries) {
            if (entry.id == id) {
                return entry.panel;
            }
        }
        return nullptr;
    }

    void EditorPanelRegistry::Unregister(uint64_t token) {
        _entries.erase(eastl::remove_if(_entries.begin(), _entries.end(), [token](const Entry& entry) { return entry.token == token; }), _entries.end());
    }

}  // namespace BECore
