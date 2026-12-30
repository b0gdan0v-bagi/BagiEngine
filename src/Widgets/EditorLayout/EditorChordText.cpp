#include "EditorChordText.h"

#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/EditorLayout/KeyChord.h>
#include <Widgets/EditorLayout/PanelShell/PanelList.h>

namespace BECore {

    EditorChordText::EditorChordText() {
        PanelChordTextRegistry::GetInstance().Install(this);
    }

    EditorChordText::~EditorChordText() {
        // Without the guard a destructor at shutdown could create the registry anew
        if (PanelChordTextRegistry::IsInstanceCreated()) {
            PanelChordTextRegistry::GetInstance().Uninstall(this);
        }
    }

    bool EditorChordText::IsPanelOpen(StringView command) {
        IEditorLayoutHost* host = EditorLayoutHostRegistry::GetInstance().Get();
        if (host == nullptr) {
            return false;
        }
        // The chat column is no panel of the list
        if (command == EditorCommandIds::kViewAgent.View()) {
            return host->HasChatColumn() && host->IsChatColumnShown();
        }
        for (const PanelListRow& row : host->GetPanelPlaces()) {
            if (StringView(row.command) == command) {
                return row.open;
            }
        }
        return false;
    }

    StringView EditorChordText::ChordOf(StringView command) {
        IEditorLayoutHost* host = EditorLayoutHostRegistry::GetInstance().Get();
        const EditorSettings* settings = host != nullptr ? host->GetSettings() : nullptr;
        if (settings == nullptr) {
            return {};
        }
        const HotkeyMap& hotkeys = settings->GetHotkeys();
        if (_map != &hotkeys || _revision != hotkeys.Revision()) {
            _entries.clear();
            _map = &hotkeys;
            _revision = hotkeys.Revision();
        }
        for (const Entry& entry : _entries) {
            if (entry.command == command) {
                return entry.text;
            }
        }
        Entry& added = _entries.emplace_back();
        added.command = String(command);
        if (const EditorCommand* known = FindEditorCommand(command)) {
            if (const Optional<KeyChord> chord = hotkeys.GetChord(known->id)) {
                added.text = ToString(*chord);
            }
        }
        return added.text;
    }

}  // namespace BECore
