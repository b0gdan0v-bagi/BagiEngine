#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The engine's workspaces; the names are the keys of `workspaces.json`
    CORE_ENUM(EditorWorkspace, uint8_t, Scene, UI, Animation, Profiling, Agents, Chat)

    /// A workspace by its name: one of the engine's or one an app declares
    struct WorkspaceId {
        WorkspaceId() = default;
        WorkspaceId(EditorWorkspace workspace) : name(EnumUtils<EditorWorkspace>::ToPoolString(workspace)) {}
        explicit WorkspaceId(PoolString workspaceName) : name(workspaceName) {}

        friend bool operator==(const WorkspaceId&, const WorkspaceId&) = default;

        PoolString name;
    };

    /// Where a ready layout docks a window: the middle of the dock space or a column beside it, each with a part below it
    CORE_ENUM(WorkspaceSlot, uint8_t, Left, LeftBottom, Center, CenterBottom, Right, RightBottom)

    /// An engine panel that a ready layout opens or closes
    struct WorkspacePanel {
        PoolString id;      // as registered in EditorPanelRegistry
        StringView window;  // the ImGui name its window is docked by
    };

    /// A panel a ready layout opens, and where
    struct WorkspaceDock {
        PoolString panel;
        WorkspaceSlot slot = WorkspaceSlot::Center;
    };

    /// The ready definition of a workspace. A column and a lower part exist only when a window is docked in them
    struct ReadyWorkspace {
        float rightWidth = 0.0f;          // of the dock space
        float leftWidth = 0.0f;           // of what the right column leaves (of the dock space without one)
        float leftBottomHeight = 0.0f;    // of the left column
        float centerBottomHeight = 0.0f;  // of the middle
        float rightBottomHeight = 0.0f;   // of the right column
        Span<const WorkspaceDock> docks;  // every panel it opens; the others are closed
        /// Where the chat windows dock, when any exist. They are no engine panels (no row in `docks`): TerminalChatsWidget makes and closes them
        Optional<WorkspaceSlot> chatSlot;
    };

    /// Which panels are open, by id
    using WorkspacePanelStates = HashMap<PoolString, bool>;

    /// What a workspace puts on screen
    struct WorkspaceState {
        String layout;              // ImGui's ini text; empty stands for the ready layout
        WorkspacePanelStates open;  // a panel it does not list stays as it is
    };

    /// The shares of a column or a part that the ready layouts use, and that an app's workspace gets for a size it omits
    inline constexpr float kDockSideWidth = 0.25f;
    inline constexpr float kDockLeftWidth = 0.22f;
    inline constexpr float kDockBottomHeight = 0.3f;
    inline constexpr float kDockRightBottomHeight = 0.4f;
    /// The bounds of a share an app may ask for: beyond them a column or its neighbour is a sliver nobody can use
    inline constexpr float kMinDockShare = 0.1f;
    inline constexpr float kMaxDockShare = 0.9f;

    /// A panel of a workspace in `EditorWorkspaces.xml`
    struct EditorWorkspacePanelEntry {
        BE_CLASS(EditorWorkspacePanelEntry)

        BE_REFLECT_FIELD PoolString panel;  // as EditorPanelRegistry knows it
        BE_REFLECT_FIELD String slot;       // a WorkspaceSlot name; text, so that a bad one drops its panel
    };

    /// A workspace in `EditorWorkspaces.xml`
    struct EditorWorkspaceEntry {
        BE_CLASS(EditorWorkspaceEntry)

        BE_REFLECT_FIELD String name;  // a letter, then letters, digits and `_`
        BE_REFLECT_FIELD float rightWidth = kDockSideWidth;
        BE_REFLECT_FIELD float leftWidth = kDockLeftWidth;
        BE_REFLECT_FIELD float leftBottomHeight = kDockBottomHeight;
        BE_REFLECT_FIELD float centerBottomHeight = kDockBottomHeight;
        BE_REFLECT_FIELD float rightBottomHeight = kDockRightBottomHeight;
        BE_REFLECT_FIELD Vector<EditorWorkspacePanelEntry> panels;
    };

    /// `config/EditorWorkspaces.xml`, the workspaces an app adds to the engine's. The engine ships none
    struct EditorWorkspacesFile {
        BE_CLASS(EditorWorkspacesFile)

        BE_REFLECT_FIELD Vector<EditorWorkspaceEntry> workspaces;
    };

    /// Every engine panel a ready layout controls
    [[nodiscard]] Span<const WorkspacePanel> GetWorkspacePanels();

    [[nodiscard]] const ReadyWorkspace& GetReadyWorkspace(EditorWorkspace workspace);

    /// The ready definition of an engine workspace as a state: no layout text, every engine panel listed
    [[nodiscard]] WorkspaceState MakeReadyState(EditorWorkspace workspace);

    /**
     * @brief Every workspace of this editor: the engine's, then those the app declares. No ImGui
     *
     * The ready state of a workspace lists each engine panel. A panel of the app that some declared workspace names is listed by every ready state, the
     * engine's too, so that a switch closes it where it is not docked. A document's panel (SetDocumentPanels) is listed only by the declared
     * workspaces: one opened in an engine workspace keeps its windows.
     */
    class WorkspaceCatalog {
    public:
        /// The engine's workspaces alone
        WorkspaceCatalog();

        /**
         * @brief Declares a workspace of the app; false, with a warning, for a name that is not one or that another workspace has in any case
         *
         * A panel with no id, a bad slot or listed before is left out and a size out of bounds is clamped, each with a warning.
         */
        bool Add(const EditorWorkspaceEntry& entry);

        /// The panel ids that belong to document kinds
        void SetDocumentPanels(Span<const PoolString> ids);

        [[nodiscard]] bool IsDocumentPanel(PoolString id) const;

        /// The panels the declared workspaces dock that are no engine panels
        [[nodiscard]] Span<const PoolString> GetNamedPanels() const {
            return {_namedPanels.data(), _namedPanels.size()};
        }

        [[nodiscard]] bool HasDeclared() const {
            return !_declared.empty();
        }

        /// The engine's first, then the declared ones in their order
        [[nodiscard]] Span<const WorkspaceId> GetIds() const {
            return {_ids.data(), _ids.size()};
        }

        /// The app's part of GetIds()
        [[nodiscard]] Span<const WorkspaceId> GetDeclared() const {
            return GetIds().subspan(_ids.size() - _declared.size());
        }

        /// Whether @p id is one the app declares, not one of the engine's
        [[nodiscard]] bool IsDeclared(WorkspaceId id) const;

        /// The place of @p id in GetIds(); nothing for a workspace the catalog lacks
        [[nodiscard]] Optional<size_t> FindIndex(WorkspaceId id) const;

        /// The workspace of exactly this name
        [[nodiscard]] Optional<WorkspaceId> Find(StringView name) const;

        /// The ready definition; that of Scene for a workspace the catalog lacks. `docks` is valid until the next Add
        [[nodiscard]] ReadyWorkspace GetReady(WorkspaceId id) const;

        /// The ready definition as a state: no layout text
        [[nodiscard]] WorkspaceState MakeReadyState(WorkspaceId id) const;

    private:
        struct Declared {
            ReadyWorkspace sizes;  // `docks` stays empty: GetReady points it at the vector, which a copy of the catalog keeps right
            Vector<WorkspaceDock> docks;
        };

        Vector<WorkspaceId> _ids;
        Vector<Declared> _declared;       // the ids after the engine's, in the same order
        Vector<PoolString> _namedPanels;  // the panels the declared workspaces dock that are no engine panels
        Vector<PoolString> _documentPanels;
    };

    /// The engine's workspaces and those of the app's `EditorWorkspaces.xml` through the config layers; a product without the file gets the engine's alone
    [[nodiscard]] WorkspaceCatalog ReadWorkspaceCatalog();

}  // namespace BECore
