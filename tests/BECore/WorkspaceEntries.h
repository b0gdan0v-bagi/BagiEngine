#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <initializer_list>

namespace BECore::Tests {

    struct EntryPanel {
        StringView panel;
        StringView slot;
    };

    /// A workspace as `EditorWorkspaces.xml` declares one, with every size left at its default
    inline EditorWorkspaceEntry MakeWorkspaceEntry(StringView name, std::initializer_list<EntryPanel> panels) {
        EditorWorkspaceEntry entry;
        entry.name = String(name);
        for (const EntryPanel& panel : panels) {
            EditorWorkspacePanelEntry docked;
            docked.panel = PoolString::Intern(panel.panel);
            docked.slot = String(panel.slot);
            entry.panels.push_back(std::move(docked));
        }
        return entry;
    }

}  // namespace BECore::Tests
