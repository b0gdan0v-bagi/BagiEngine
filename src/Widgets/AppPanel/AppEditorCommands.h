#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <cstdint>

namespace BECore {

    class AppDocuments;
    class AppEditorTools;
    struct AppToolPanelEntry;

    /// What the id of the row that shows an app's workspace starts with; the workspace's name follows
    inline constexpr StringView kAppWorkspaceCommandPrefix = "workspace.app.";

    /// The id of the row that shows the app's workspace @p name. It interns, so it is for a click or a list, not for every frame
    [[nodiscard]] PoolString MakeAppWorkspaceCommandId(PoolString name);

    /// The id of the palette row of the debug panel @p panelId of the app whose methods start with @p prefix
    [[nodiscard]] String MakeAppPanelViewCommand(StringView prefix, StringView panelId);

    /// The panel of @p tools that the palette row @p id (`<prefix>.view.<panel>`) shows and hides, or null. No command has such a method: a command name
    /// holds no dot
    [[nodiscard]] IntrusivePtr<AppToolPanelEntry> FindPanelOfViewCommand(const AppEditorTools& tools, StringView id);

    /**
     * @brief The commands the palette lists: the editor's static table, then a row per workspace the app declares, a row per command of an app's document
     * kind (`AppDocuments`) and a row per command and per panel of the active app (`AppEditorTools`).
     *
     * A workspace's row is `Workspace: <name>` (MakeAppWorkspaceCommandId), in the category View. A document command's row is `<Title>: <command>`. A command's row is `<App>: <title>` with the
     * control method as its id; a panel's is `<App>: Panel <title>` (FindPanelOfViewCommand). Neither has a chord or is rebindable. An id that reads like an engine command, or an app's like a
     * document's, gets no row, so one EditorCommandEvent never means two things. No ImGui. Main thread only.
     */
    class AppEditorCommands {
    public:
        AppEditorCommands() = default;
        // The titles of the rows are views into this object
        AppEditorCommands(const AppEditorCommands&) = delete;
        AppEditorCommands& operator=(const AppEditorCommands&) = delete;

        /// The workspaces the app declares. The rows show them from the next Sync
        void SetWorkspaces(Span<const WorkspaceId> workspaces);

        /// Makes the rows again when the registry is another one or its version moved, the documents' commands changed or the workspaces were set; null: there is no registry
        void Sync(const AppEditorTools* tools);

        /// GetEditorCommands() itself while no app adds a row; valid until the next Sync that moves GetVersion()
        [[nodiscard]] Span<const EditorCommand> GetCommands() const;

        /// Grows whenever the rows were made again: a holder of pointers into GetCommands() drops them then
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        const AppEditorTools* _tools = nullptr;
        uint64_t _toolsVersion = 0;
        const AppDocuments* _documents = nullptr;  // null while it never had a command
        uint64_t _documentsVersion = 0;
        uint64_t _version = 0;
        Vector<PoolString> _workspaces;
        bool _workspacesChanged = false;
        Vector<String> _titles;
        Vector<EditorCommand> _rows;  // empty while no app adds a row
    };

}  // namespace BECore
