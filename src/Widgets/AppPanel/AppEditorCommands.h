#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <cstdint>

namespace BECore {

    class AppEditorTools;
    struct AppToolPanelEntry;

    /// The panel of @p tools that the palette row @p id (`<prefix>.view.<panel>`) shows and hides, or null. No command has such a method: a command name
    /// holds no dot
    [[nodiscard]] IntrusivePtr<AppToolPanelEntry> FindPanelOfViewCommand(const AppEditorTools& tools, StringView id);

    /**
     * @brief The commands the palette lists: the editor's static table, then a row per command and per panel of the active game (`AppEditorTools`).
     *
     * A command's row is `<Game>: <title>` with the control method as its id; a panel's is `<Game>: Panel <title>` (FindPanelOfViewCommand). Neither has a
     * chord or is rebindable. An id that reads like an engine command gets no row, so one EditorCommandEvent never means both. No ImGui. Main thread only.
     */
    class AppEditorCommands {
    public:
        AppEditorCommands() = default;
        // The titles of the rows are views into this object
        AppEditorCommands(const AppEditorCommands&) = delete;
        AppEditorCommands& operator=(const AppEditorCommands&) = delete;

        /// Makes the rows again when the registry is another one or its version moved; null: there is no registry
        void Sync(const AppEditorTools* tools);

        /// GetEditorCommands() itself while the game adds no row; valid until the next Sync that moves GetVersion()
        [[nodiscard]] Span<const EditorCommand> GetCommands() const;

        /// Grows whenever the rows were made again: a holder of pointers into GetCommands() drops them then
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        const AppEditorTools* _tools = nullptr;
        uint64_t _toolsVersion = 0;
        uint64_t _version = 0;
        Vector<String> _titles;
        Vector<EditorCommand> _rows;  // empty while the game adds no row
    };

}  // namespace BECore
