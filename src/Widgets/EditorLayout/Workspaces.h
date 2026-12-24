#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>

namespace BECore {

    /// Name of the user file in the editor folder (EditorUserDirectory())
    inline constexpr StringView kWorkspacesFileName = "workspaces.json";

    /**
     * @brief The active workspace and what the user left in each, stored per user in `workspaces.json`. No ImGui
     *
     * A call that changes what the screen must show (SwitchTo, Reset, LoadLayout, Restore) leaves the model **pending** until MarkApplied: the screen still
     * shows the old state then, so nothing it reports is stored.
     *
     * The file follows the rules of the other per-user files (EditorSettings): atomic writes, unknown keys kept and written back, a value of a wrong type gives
     * the default with a warning, a file that does not parse gives the defaults with one warning and is moved to `.bad` by the first Save, Load never writes.
     * The first Save of an instance that changes the file keeps the text it replaces in `workspaces.json.bak`, once: the copy is the file as the editor
     * found it, which a copy at each of the many saves would lose within seconds.
     * Without a folder (an empty path) the model works in memory.
     */
    class Workspaces {
    public:
        explicit Workspaces(Path userDirectory, WorkspaceCatalog catalog = {});

        [[nodiscard]] const WorkspaceCatalog& GetCatalog() const {
            return _catalog;
        }

        /// Reads the file; a missing one, or one with no `active`, gives @p firstStart with nothing stored. A workspace the catalog lacks is Scene
        void Load(WorkspaceId firstStart = EditorWorkspace::Scene);

        /// False when nothing was written: no folder, or a failed write (logged)
        bool Save();

        [[nodiscard]] WorkspaceId GetActive() const {
            return _active;
        }

        [[nodiscard]] bool IsPending() const {
            return _pending;
        }

        /// What the user left in @p workspace, or null
        [[nodiscard]] const WorkspaceState* FindStored(WorkspaceId workspace) const;

        /**
         * @brief Makes @p target active and answers what to put on screen: its stored state, else the ready one
         *
         * @p shown, what is on screen now, is stored into the workspace left unless it is null or the model is pending (then only the target changes).
         * Nothing for the active workspace or one the catalog lacks. A stored layout with no dock tree is a warning and the ready state.
         */
        [[nodiscard]] Optional<WorkspaceState> SwitchTo(WorkspaceId target, const WorkspaceState* shown);

        /// Forgets what is stored of the active workspace and answers its ready state
        [[nodiscard]] WorkspaceState Reset();

        /// A saved layout becomes the active workspace's; the caller puts it on screen
        void LoadLayout(StringView text);

        /// What to put on screen for the active workspace, as SwitchTo answers it: for a start that has no dock tree
        [[nodiscard]] WorkspaceState Restore();

        /// The last answer is on screen
        void MarkApplied() {
            _pending = false;
        }

        /// Stores the screen's layout text as the active workspace's; nothing while pending
        void StoreLayout(StringView text);

        /**
         * @brief Notes whether @p panel is open on screen; true when that differs from what the active workspace had
         *
         * A panel noted for the first time is no change. Nothing while pending. Allocates only for a panel the workspace did not list.
         */
        [[nodiscard]] bool NoteOpen(PoolString panel, bool open);

    private:
        struct Record {
            Optional<WorkspaceState> state;
            JsonMemberMap extra;  // members of the workspace's object that this build does not read
        };

        /// The record of the active workspace, which is always one of the catalog
        [[nodiscard]] Record& ActiveRecord();
        /// The stored state of the active workspace, made empty when there is none
        [[nodiscard]] WorkspaceState& ActiveState();
        [[nodiscard]] WorkspaceState Answer(WorkspaceId workspace) const;
        /// Lists in @p state as open the documents' panels an engine workspace has nothing stored for; does nothing for an app's workspace
        void OpenUnlistedDocumentPanels(WorkspaceId workspace, WorkspaceState& state) const;

        Path _directory;
        WorkspaceCatalog _catalog;
        Vector<Record> _records;         // one per workspace of the catalog, in its order
        JsonMemberMap _extra;            // unknown members of the root
        JsonMemberMap _extraWorkspaces;  // workspaces this build does not know
        WorkspaceId _active = EditorWorkspace::Scene;
        bool _pending = false;
        bool _unreadable = false;
        bool _copyDue = true;  // no Save has changed the file yet, so what is there is what this instance found
    };

}  // namespace BECore
