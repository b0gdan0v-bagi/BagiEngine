#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <initializer_list>

namespace BECore::Tests {

    struct EntryPanel {
        StringView panel;
        StringView slot;
        Optional<bool> open;
        Optional<bool> front;
    };

    /// A workspace as `EditorWorkspaces.xml` declares one, saying no size, no chat and no pins
    inline EditorWorkspaceEntry MakeWorkspaceEntry(StringView name, std::initializer_list<EntryPanel> panels) {
        EditorWorkspaceEntry entry;
        entry.name = String(name);
        for (const EntryPanel& panel : panels) {
            EditorWorkspacePanelEntry docked;
            docked.panel = PoolString::Intern(panel.panel);
            docked.slot = String(panel.slot);
            docked.open = panel.open;
            docked.front = panel.front;
            entry.panels.push_back(std::move(docked));
        }
        return entry;
    }

}  // namespace BECore::Tests
