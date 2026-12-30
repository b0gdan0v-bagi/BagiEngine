#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <Widgets/Feedback/AgentChangesView.h>
#include <cstdint>
#include <imgui.h>

namespace BECore {

    class IEditorPanel;

    /// What a dock node is in the skeleton of PanelDock. Outside: floating or another tree; Stale: a node that is gone, or a split of the tree
    CORE_ENUM(PanelNodeRole, uint8_t, Outside, Left, Bottom, Right, Chat, Center, Stale)

    /// Before the Begin of the window @p window, of the size @p size (a side of 0 is unknown): one ImGui has no place for opens in a cascade inside the work
    /// area, so no two lie exactly on each other
    void SetNextPanelWindowPos(const char* window, ImVec2 size);

    /**
     * @brief Puts PanelShellModel on screen: the dock skeleton, the places of the windows and the open flags of the panels
     *
     * The contract is in `PanelShell/CLAUDE.md`. The host calls ApplyPending before every ImGui::NewFrame, Draw in every frame of a layout with a dock space
     * and Shutdown at its death. ApplyPreset, Reset and LoadLayout may come at any time of a frame: the screen follows at the next call.
     */
    class PanelDock {
    public:
        /// Reads `panels.json` of @p userDirectory; empty keeps everything in memory. @p firstStart is the preset shown when nothing is stored; Scene and Chat
        /// give the start layout
        explicit PanelDock(Path userDirectory, WorkspaceCatalog catalog = {}, WorkspaceId firstStart = EditorWorkspace::Scene);

        [[nodiscard]] const PanelShellModel& GetModel() const {
            return _model;
        }

        /// Call every frame, also in a paged layout, which draws no dock: what `panels.json` could not give or take is tried again
        void RetryFile(UserFileRetry::Clock::time_point now) {
            static_cast<void>(_model.Retry(now));
        }

        /// The model with the panels of the catalogue as they are now, for a reader between two Draws or in a paged layout, which has none
        [[nodiscard]] const PanelShellModel& SyncModel() {
            CollectPanels();
            return _model;
        }

        [[nodiscard]] const WorkspaceCatalog& GetCatalog() const {
            return _catalog;
        }

        void ApplyPreset(WorkspaceId preset);

        /// The last workspace applied; the one of a first start where the start layout is shown
        [[nodiscard]] WorkspaceId GetShownWorkspace() const {
            return _model.GetPreset().Empty() ? _start : WorkspaceId(_model.GetPreset());
        }

        /// Back to the screen of a first start: the default places, pins and sizes, then the workspace of the start unless that is Scene or Chat, whose
        /// screen is the start layout
        void Reset();

        /// Shows or hides the chat column; hidden, its windows are not drawn and take no room
        void SetChatShown(bool shown) {
            _model.SetChatShown(shown);
        }

        /// What a press of the tab of @p id does, for a panel with no command of its own to run (a document's): opens or closes it, or brings it to the front
        void Press(PoolString id);

        /// The `view.movePanel*` commands: PanelShellModel::Move, carried out by the next Draw. False for a panel that has no
        /// place, and then nothing changes
        [[nodiscard]] bool Move(PoolString id, PanelPlace place);

        /// `view.pinPanel` and `view.unpinPanel`; false for a panel that takes no pin
        [[nodiscard]] bool SetPinned(PoolString id, bool pinned);

        /// `IEditorLayoutHost::BringCoveredPanelToFront` of this editor; the window comes to the front in the next Draw
        [[nodiscard]] bool BringCoveredToFront(PoolString id);

        /// `IEditorLayoutHost::FindPlacedPanelOpen` of this editor
        [[nodiscard]] Optional<bool> FindPlacedPanelOpen(PoolString panel) const;

        /// `IEditorLayoutHost::FindPanelColumn` of this editor
        [[nodiscard]] Optional<PanelPlace> FindPanelColumn(PoolString panel) const;

        /// Shows the layout text @p text, which has a dock tree; the state of the panels it holds, if any, is taken with it
        void LoadLayout(String text);

        /// Writes `panels.json` as it stands, so the next start is no first one
        void StoreModel() {
            _model.Save();
        }

        /// In a paged layout, what Desktop left, the one thing a saved layout may hold then; empty when nothing was on screen
        [[nodiscard]] StringView GetDesktopLayout() const {
            return StringView(_desktopLayout);
        }

        /// Before ImGui::NewFrame
        void ApplyPending();

        /// In a frame, inside the host window: takes what the screen shows, puts on it what the model says and makes the DockSpace() of @p dockspaceId
        void Draw(ImGuiID dockspaceId, ImVec2 size);

        /**
         * @brief Tells that a paged layout is in force (IsPagedLayout: Phone) or is over: it places its windows itself and has no dock space
         *
         * The change comes between frames. While it lasts the screen is not noted and ImGui gets no file name for `imgui.ini`: the windows leave their dock
         * nodes, which then merge, and neither file may keep that. On the way out the desktop layout and the open flags of before are shown again.
         */
        void SetPaged(bool paged);

        /// One warning per panel a declared workspace names that is neither in PanelCatalog nor a document's. Call once, after every panel has registered
        void WarnOfUnknownPanels() const;

        void Shutdown();

        /// The dock node of a place; 0 for a window of its own and before the first Draw
        [[nodiscard]] ImGuiID GetNodeId(PanelPlace place) const;

        /// The dock node the chats are in, the upper half of the right column; 0 before the first Draw
        [[nodiscard]] ImGuiID GetChatNodeId() const {
            return _nodes.chat;
        }

    private:
        struct Nodes {
            ImGuiID left = 0;
            ImGuiID viewport = 0;
            ImGuiID bottom = 0;
            ImGuiID column = 0;  // the right column, split into the chats and the panels under them
            ImGuiID chat = 0;
            ImGuiID right = 0;
        };

        struct Shown {
            PoolString id;
            String window;
            ImGuiID windowId = 0;
            IEditorPanel* panel = nullptr;
            bool placed = false;  // its window has been put at the model's place
            ImVec2 floatSize;     // of a window of its own, as the catalogue says; a side of 0: the default
        };

        /// Takes the panels of the catalogue again when it moved
        void CollectPanels();
        /// Has the next Draw put the screen at what a preset left in the model
        void FollowPreset(WorkspaceId preset);
        /// Splits the right column again around what it holds when it is one node: ImGui merges the half that is left into it when the last window of the other one
        /// leaves, and a tree saved by an older build has the chats there alone. The windows of the node, closed ones too, keep their places. @p size: of the dock space
        void SplitColumn(ImVec2 size);
        /// Takes the node ids of the skeleton; false when the tree is not the skeleton, and the ids of before stay
        [[nodiscard]] bool ReadSkeleton();
        void RecordSizes();
        /// Makes the skeleton anew and docks what stood in the tree; @p fresh, of a preset or a reset, brings every chat window into the column
        void Build(ImVec2 size, bool fresh);
        /// Docks the chat windows that are new into the node of the chats
        void SyncChats();
        /// The window that holds the place of the chats while there is none: the button that makes one and the cards of what agents changed. After the
        /// DockSpace() of the frame
        void DrawChatPlaceholder();
        /// Re-docks the windows that a command moved, open ones too, and makes the skeleton anew when a window took its node away
        void PlaceMoved(ImVec2 size);
        /// Gives a window that leaves the dock a place of the cascade and a size of its own
        void FloatWindow(const Shown& panel);
        /// Keeps a window that the person cannot be moving, a closed or a new one, at the place of the model
        void PlacePanels();
        void PlaceWindow(const Shown& panel);
        [[nodiscard]] const PanelOrders& NoteScreen();
        void Execute(const PanelOrders& orders);
        void BringToFront(Span<const PoolString> panels);
        /// Keeps panels off the viewport and the chats, and a dragged chat out of the panels under them
        void GuardNodes();
        [[nodiscard]] PanelNodeRole RoleOf(ImGuiID node) const;
        [[nodiscard]] ImGuiID NodeOfRole(PanelNodeRole role) const;
        [[nodiscard]] const Shown* FindShown(PoolString id) const;

        PanelShellModel _model;
        AgentChangesView _changes;  // of the window of the column while it holds no chat
        WorkspaceCatalog _catalog;
        WorkspaceId _start;
        Vector<Shown> _panels;
        Vector<PanelSighting> _sightings;
        Vector<PoolString> _pendingFront;  // pressed while covered, brought to the front by the next Draw
        Vector<PoolString> _moved;         // by a command, re-docked by the next Draw
        Vector<String> _knownChats;        // the registered chat windows the skeleton has seen
        Nodes _nodes;
        ImGuiID _dockspace = 0;
        uint64_t _catalogVersion = 0;
        float _seenLeft = 0.0f;  // the SizeRef of the node at the last frame, 0 when not seen since the skeleton was built
        float _seenBottom = 0.0f;
        float _seenChat = 0.0f;   // of the right column
        float _seenRight = 0.0f;  // of the panels under the chats
        String _desktopLayout;    // of a paged layout
        Optional<String> _pendingLayout;
        Optional<bool> _viewportOpen;  // what a preset asks of the viewport
        Optional<bool> _viewportBeforePaged;
        const char* _iniFilename = nullptr;  // ImGui's own, put back when the paged layout ends
        bool _rebuild = false;
        bool _checkLoaded = false;  // a loaded layout text may hold no skeleton
        bool _adoptSizes = false;   // the sizes of a loaded layout become the model's
        bool _readIni = false;      // the run began in a paged layout, so ImGui has not read its file
        bool _drawn = false;
        bool _paged = false;
        bool _movingChat = false;      // a chat window was being dragged at the last frame
        bool _movingViewport = false;  // the Viewport was being dragged at the last frame
    };

}  // namespace BECore
