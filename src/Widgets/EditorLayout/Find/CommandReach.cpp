#include "CommandReach.h"

#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/PanelAssets/PanelControl.h>

namespace BECore {

    namespace {

        constexpr StringView kAssetBrowserPanel = "AssetBrowserPanel";
        constexpr StringView kConsolePanel = "ConsolePanel";

        bool NeedsArgument(const EditorCommand& command) {
            // `project.open` needs one from an agent only: a person's run opens the dialog of the projects
            if (command.id == EditorCommandIds::kProjectOpen) {
                return false;
            }
            // Denied to an agent, so it has no row of arguments, yet the palette has nothing to hand it
            if (command.id == EditorCommandIds::kProjectListsOpenLocal || command.id == EditorCommandIds::kProjectListsOpenBuild) {
                return true;
            }
            const EditorCommandArgument* const argument = FindCommandArgument(command.id.ToStringView());
            return argument != nullptr && argument->required;
        }

        bool IsChatWindowCommand(PoolString id) {
            const Span<const PoolString> rows = GetChatWindowCommands();
            return eastl::find(rows.begin(), rows.end(), id) != rows.end();
        }

        bool IsButtonOfAClosedPanel(PoolString id) {
            for (const CodeButtonCommand& row : GetCodeButtonCommands()) {
                if (row.command == id) {
                    const IPanelControl* const panel = PanelControlRegistry::GetInstance().Find(row.panel);
                    return panel == nullptr || !panel->IsPanelOpen();
                }
            }
            return false;
        }

        bool IsOpenCommandOfAPanel(StringView commandId) {
            const Span<const PanelControlRegistry::Entry> entries = PanelControlRegistry::GetInstance().GetEntries();
            return eastl::any_of(entries.begin(), entries.end(), [commandId](const PanelControlRegistry::Entry& entry) { return StringView(entry.panel->GetOpenCommand()) == commandId; });
        }

    }  // namespace

    Span<const PoolString> GetChatWindowCommands() {
        using namespace EditorCommandIds;
        static const Array<PoolString, 10> rows = {kTerminalBegin,      kTerminalCloseConfirm, kTerminalCloseCancel,   kTerminalShowCalls, kTerminalRevertTab,
                                                   kTerminalInsertNode, kTerminalInsertAsset,  kTerminalInsertContext, kTerminalFileTodo,  kTerminalDetach};
        return {rows.data(), rows.size()};
    }

    Span<const CodeButtonCommand> GetCodeButtonCommands() {
        using namespace EditorCommandIds;
        static const Array<CodeButtonCommand, 4> rows = {CodeButtonCommand{kAssetBrowserCollapseAll, kAssetBrowserPanel}, CodeButtonCommand{kAssetBrowserToggleGrid, kAssetBrowserPanel},
                                                         CodeButtonCommand{kAssetBrowserCloseFile, kAssetBrowserPanel}, CodeButtonCommand{kConsoleClearOutput, kConsolePanel}};
        return {rows.data(), rows.size()};
    }

    bool CommandReach::CanRun(const EditorCommand& command) {
        const StringView id = command.id.ToStringView();
        if (command.id == EditorCommandIds::kViewCommandPalette || !IsEditorCommandAvailable(id) || NeedsArgument(command) || IsChatWindowCommand(command.id) || IsButtonOfAClosedPanel(command.id)) {
            return false;
        }
        // The Documents model runs a command of a kind, whatever panel has a button of it; `<kind>.new` and `<kind>.open` have no work of their own and need no document
        if (const AppDocumentCommandEntry* const entry = AppDocuments::FindExistingCommand(id)) {
            return !entry->run || AppDocuments::GetInstance().GetActive() == entry->document;
        }
        return IsOpenCommandOfAPanel(id) || IsPressable(id);
    }

    bool CommandReach::IsPressable(StringView commandId) {
        const Vector<IPanelControl*> owners = PanelControlRegistry::GetInstance().FindOwners(commandId);
        // A row no asset names has no button that could be off
        if (owners.empty()) {
            return true;
        }
        return eastl::any_of(owners.begin(), owners.end(), [this, commandId](const IPanelControl* panel) {
            const PanelAsset* const asset = panel->IsPanelOpen() ? panel->GetPanelAsset() : nullptr;
            return asset != nullptr && _surface.CanPress(*asset, panel->GetPanelSources(), commandId);
        });
    }

}  // namespace BECore
