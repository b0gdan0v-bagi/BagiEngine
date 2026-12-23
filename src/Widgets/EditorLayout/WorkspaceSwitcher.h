#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/Workspaces.h>
#include <imgui.h>

namespace BECore {

    /**
     * @brief Puts the workspaces on screen: the dock layout of ImGui and the open flags of the panels in EditorPanelRegistry
     *
     * The host (EditorLayoutWidget) calls ApplyPending before every ImGui::NewFrame, Update in every frame before its DockSpace(), and Shutdown at its death.
     * SwitchTo, Reset and LoadLayout may come at any time of a frame; the next ApplyPending carries them out, because an ini cannot be loaded in the middle of
     * a frame, and a ready layout is built by the Update after it.
     *
     * The open flags are read in Update and not at the death: the panels made after the host are destroyed before it.
     */
    class WorkspaceSwitcher {
    public:
        /// Reads `workspaces.json` of @p userDirectory; empty keeps everything in memory. @p firstStart is the workspace shown when the file gives none (Workspaces::Load)
        explicit WorkspaceSwitcher(Path userDirectory, WorkspaceId firstStart = EditorWorkspace::Scene, WorkspaceCatalog catalog = {});

        [[nodiscard]] WorkspaceId GetActive() const {
            return _model.GetActive();
        }

        [[nodiscard]] const WorkspaceCatalog& GetCatalog() const {
            return _model.GetCatalog();
        }

        /// `IEditorLayoutHost::FindPlacedPanelOpen` of these workspaces
        [[nodiscard]] Optional<bool> FindPlacedPanelOpen(PoolString panel) const;

        /// Stores what is on screen into the workspace left and shows @p target; nothing for the active one
        void SwitchTo(WorkspaceId target);

        /// Back to the ready layout and panels of the active workspace
        void Reset();

        /// One warning per panel a declared workspace names that is neither a docked panel nor a document's. Call once, after every panel has registered
        void WarnOfUnknownPanels() const;

        /// Shows the layout text @p text, which has a dock tree, and keeps it as the active workspace's
        void LoadLayout(String text);

        /// Before ImGui::NewFrame
        void ApplyPending();

        /**
         * @brief In a frame, before the DockSpace() of @p dockspaceId
         *
         * The first call gives the panels the stored flags and keeps the dock tree ImGui read from its ini; without one it shows the active workspace.
         *
         * In the Chat workspace a chat window (EditorChatWindows) registered after the layout was last built is docked here, so the builder calls are legal:
         * beside a chat window that is docked already, else in a column split off the Viewport when that is the whole dock space, else it is left to float. A
         * window the layout already knew (a start, a build, a loaded text) keeps its place: a user's own arrangement is never rebuilt for it.
         */
        void Update(ImGuiID dockspaceId, ImVec2 size);

        /**
         * @brief Tells that a paged layout is in force (IsPagedLayout: Phone) or is over: it places its windows itself and has no dock space
         *
         * The change comes between frames, before ApplyPending. On the way into a paged layout the layout text and the open flags on screen are stored first, as for a
         * switch of the workspace. While it lasts nothing of the screen is stored (no layout text, no open flag, not at Shutdown) and ImGui gets no file name for
         * `imgui.ini`: the windows leave their dock nodes, which then merge, and neither file may keep that. A run that ends in a paged layout leaves both files as the
         * last Desktop run wrote them.
         *
         * A SwitchTo, Reset or LoadLayout in a paged layout is remembered and shown when it ends. On the way out the stored layout is shown again, the ready one when
         * none is stored; the panels opened or closed meanwhile are not carried back. A start in a paged layout builds no dock tree and ImGui reads no `imgui.ini`: the
         * first Update in Desktop starts the switcher.
         */
        void SetPaged(bool paged);

        /// The layout text stored for the active workspace (empty: none). In a paged layout it is what Desktop left, the one thing a saved layout may hold then;
        /// valid until the next change of the workspace or its layout
        [[nodiscard]] StringView GetStoredLayout() const;

        /// Stores the layout on screen, while the ImGui context is alive; nothing before the first Update, while a change is not on screen yet or in a paged layout
        void Shutdown();

    private:
        void Start(ImGuiID dockspaceId, ImVec2 size);
        void SetPending(WorkspaceState state);
        void NoteOpenFlags();
        /// Forgets the chat windows that are gone. With @p markSeen the new ones are taken in (the layout holds them already); with @p dockNew each is also docked next to a docked chat or into a
        /// column; with neither they stay unseen
        void SyncChatWindows(ImGuiID dockspaceId, bool markSeen, bool dockNew);
        void DockNewChat(ImGuiID dockspaceId, const String& windowId);

        Workspaces _model;
        Optional<WorkspaceState> _pending;  // waits for ApplyPending
        bool _started = false;
        bool _buildReady = false;  // the applied state has no layout text: the next Update builds the ready one
        bool _checkTree = false;   // a loaded text may hold no tree for the dock space
        bool _paged = false;
        Vector<String> _knownChats;          // the registered chat windows the layout has seen
        const char* _iniFilename = nullptr;  // ImGui's own, put back when the paged layout ends
    };

}  // namespace BECore
