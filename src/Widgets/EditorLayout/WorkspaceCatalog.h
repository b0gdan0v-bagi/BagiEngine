#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The engine's workspaces; a name is the end of the command `workspace.<name>` and what `panels.json` keeps as the last applied
    CORE_ENUM(EditorWorkspace, uint8_t, Scene, UI, Animation, Profiling, Agents, Chat)

    /// A workspace by its name: one of the engine's or one an app declares
    struct WorkspaceId {
        WorkspaceId() = default;
        WorkspaceId(EditorWorkspace workspace) : name(EnumUtils<EditorWorkspace>::ToPoolString(workspace)) {}
        explicit WorkspaceId(PoolString workspaceName) : name(workspaceName) {}

        friend bool operator==(const WorkspaceId&, const WorkspaceId&) = default;

        PoolString name;
    };

    /// Where a ready layout puts a panel: the column on the left or on the right, the middle (the viewport's alone), under the viewport or a window of its own.
    /// `LeftBottom` and `RightBottom` are no places: the catalogue reads them as another one
    CORE_ENUM(WorkspaceSlot, uint8_t, Left, LeftBottom, Center, CenterBottom, Right, RightBottom, Window)

    /// An engine panel that a ready layout opens or closes
    struct WorkspacePanel {
        PoolString id;      // as registered in EditorPanelRegistry
        StringView window;  // the ImGui name its window is docked by
    };

    /// A panel a ready layout opens, and where
    struct WorkspaceDock {
        PoolString panel;
        WorkspaceSlot slot = WorkspaceSlot::Center;
        bool open = true;
        bool front = false;  // asks for the tab in front of those that share its place
    };

    /// The ready definition of a workspace. The `*Width` / `*Height` shares are applied for a declared one alone: the engine's leave the sizes of the dock the person's
    struct ReadyWorkspace {
        float rightWidth = 0.0f;
        float leftWidth = 0.0f;
        float leftBottomHeight = 0.0f;
        float centerBottomHeight = 0.0f;
        float rightBottomHeight = 0.0f;
        Span<const WorkspaceDock> docks;        // every panel it places; the others are closed
        Optional<bool> chat;                    // whether the chat column is shown; nothing: as the person has it
        Optional<Span<const PoolString>> pins;  // the tabs the rail keeps, all of them and in order; nothing: pins stay
    };

    /// Which panels are open, by id
    using WorkspacePanelStates = HashMap<PoolString, bool>;

    /// What a workspace puts on screen
    struct WorkspaceState {
        WorkspacePanelStates open;  // a panel it does not list stays as it is
    };

    /// The default shares of the dock space (the chat column, the left column, the part under the viewport)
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

        BE_REFLECT_FIELD PoolString panel;     // as EditorPanelRegistry knows it
        BE_REFLECT_FIELD String slot;          // a WorkspaceSlot name; text, so that a bad one drops its panel
        BE_REFLECT_FIELD Optional<bool> open;  // nothing: open, unless another panel takes its column
        BE_REFLECT_FIELD Optional<bool> front;
    };

    /// A pinned tab of a workspace in `EditorWorkspaces.xml`
    struct EditorWorkspacePinEntry {
        BE_CLASS(EditorWorkspacePinEntry)

        BE_REFLECT_FIELD PoolString panel;
    };

    /// A workspace in `EditorWorkspaces.xml`. What it does not say stays as the person has it
    struct EditorWorkspaceEntry {
        BE_CLASS(EditorWorkspaceEntry)

        BE_REFLECT_FIELD String name;  // a letter, then letters, digits and `_`
        BE_REFLECT_FIELD Optional<bool> chat;
        BE_REFLECT_FIELD Optional<float> rightWidth;
        BE_REFLECT_FIELD Optional<float> leftWidth;
        BE_REFLECT_FIELD Optional<float> leftBottomHeight;  // not read, only answered with a warning that names centerBottomHeight
        BE_REFLECT_FIELD Optional<float> centerBottomHeight;
        BE_REFLECT_FIELD Optional<float> rightBottomHeight;
        BE_REFLECT_FIELD Vector<EditorWorkspacePanelEntry> panels;
        BE_REFLECT_FIELD Optional<Vector<EditorWorkspacePinEntry>> pins;  // an empty list pins nothing, no list leaves the pins
    };

    /// `config/EditorWorkspaces.xml`, the workspaces an app adds to the engine's. The engine ships none
    struct EditorWorkspacesFile {
        BE_CLASS(EditorWorkspacesFile)

        BE_REFLECT_FIELD Vector<EditorWorkspaceEntry> workspaces;
    };

    /// Every engine panel a ready layout controls
    [[nodiscard]] Span<const WorkspacePanel> GetWorkspacePanels();

    /// The window name of an engine panel, always a zero-terminated text for ImGui: `""`, never a null view, for an id no panel has
    [[nodiscard]] StringView WorkspaceWindowName(PoolString panelId);

    [[nodiscard]] const ReadyWorkspace& GetReadyWorkspace(EditorWorkspace workspace);

    /// The panels the ready definition of an engine workspace opens and closes, every engine panel listed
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
         * A panel or pin with no id or listed before and a panel with a bad slot are left out and a size out of bounds is clamped, each with a warning. A slot that
         * means another is resolved, and of the panels of one column all but one are closed, so that every reader of the definition agrees.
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

        /// The ready definition; that of Scene for a workspace the catalog lacks. A size a declared one does not say is 0. `docks` and `pins` are valid until the next Add
        [[nodiscard]] ReadyWorkspace GetReady(WorkspaceId id) const;

        /// The panels the ready definition opens and closes
        [[nodiscard]] WorkspaceState MakeReadyState(WorkspaceId id) const;

    private:
        struct Declared {
            ReadyWorkspace ready;  // `docks` and `pins` stay empty: GetReady points them at the vectors, which a copy of the catalog keeps right
            Vector<WorkspaceDock> docks;
            Optional<Vector<PoolString>> pins;
        };

        Vector<WorkspaceId> _ids;
        Vector<Declared> _declared;       // the ids after the engine's, in the same order
        Vector<PoolString> _namedPanels;  // the panels the declared workspaces dock that are no engine panels
        Vector<PoolString> _documentPanels;
    };

    /// The engine's workspaces and those of the app's `EditorWorkspaces.xml` through the config layers; a product without the file gets the engine's alone
    [[nodiscard]] WorkspaceCatalog ReadWorkspaceCatalog();

}  // namespace BECore
