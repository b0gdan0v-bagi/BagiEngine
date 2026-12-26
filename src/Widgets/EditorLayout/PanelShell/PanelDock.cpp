#include "PanelDock.h"

#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr float kCascadeStepInFrames = 1.5f;
        /// Of the room a window leaves in the work area: the cascade starts there, clear of the rail at the left edge
        constexpr float kCascadeStartShare = 0.25f;
        /// Places of the cascade looked at before a window takes one that another window holds
        constexpr int kCascadeSlots = 32;
        /// Of a window of its own whose panel asks for no size
        constexpr ImVec2 kFloatingSize{640.0f, 420.0f};
        constexpr const char* kChatPlaceholderName = "Agent###AgentColumn";
        constexpr const char* kNewChatButton = ICON_LC_PLUS " New chat...";

        String CaptureLayoutText() {
            size_t size = 0;
            const char* text = ImGui::SaveIniSettingsToMemory(&size);
            // SaveIniSettingsToMemory cancels the pending write of imgui.ini
            ImGui::MarkIniSettingsDirty();
            return String(text, size);
        }

        const char* ViewportWindowName() {
            for (const WorkspacePanel& panel : GetWorkspacePanels()) {
                if (panel.id == EditorPanelIds::kViewport) {
                    return panel.window.data();
                }
            }
            return "";
        }

        /// The dock node of a window, also of one that is not drawn or not yet made in this run; 0 for a floating one
        ImGuiID DockOfWindow(ImGuiID windowId) {
            if (const ImGuiWindow* const window = ImGui::FindWindowByID(windowId)) {
                return window->DockId;
            }
            const ImGuiWindowSettings* const settings = ImGui::FindWindowSettingsByID(windowId);
            return settings != nullptr ? settings->DockId : 0;
        }

        /// ImGui holds a place for the chat window that this editor can show: floating, in a floating group or in the dock space @p dockspace
        bool HasStoredPlace(ImGuiID windowId, ImGuiID dockspace) {
            const ImGuiWindow* const window = ImGui::FindWindowByID(windowId);
            const ImGuiWindowSettings* const settings = ImGui::FindWindowSettingsByID(windowId);
            const ImGuiID dock = DockOfWindow(windowId);
            if (dock == 0) {
                // A window made in this frame has no settings yet
                return settings != nullptr;
            }
            ImGuiDockNode* const node = ImGui::DockBuilderGetNode(dock);
            if (node == nullptr) {
                return false;
            }
            const ImGuiDockNode* const root = ImGui::DockNodeGetRootNode(node);
            return root->ID == dockspace || !root->IsDockSpace();
        }

        /// Also true where a window not yet made in this run will open, as two that are floated in one frame would not see each other
        bool IsAtPosition(const ImVec2& position, ImGuiID except) {
            for (const ImGuiWindow* window : GImGui->Windows) {
                if (window->ID != except && (window->Flags & (ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) == 0 && window->Pos.x == position.x &&
                    window->Pos.y == position.y) {
                    return true;
                }
            }
            const ImVec2 origin = ImGui::GetMainViewport()->Pos;
            for (ImGuiWindowSettings* settings = GImGui->SettingsWindows.begin(); settings != nullptr; settings = GImGui->SettingsWindows.next_chunk(settings)) {
                if (settings->ID != except && settings->DockId == 0 && settings->Size.x > 0 && origin.x + settings->Pos.x == position.x && origin.y + settings->Pos.y == position.y &&
                    ImGui::FindWindowByID(settings->ID) == nullptr) {
                    return true;
                }
            }
            return false;
        }

        /// The first start and a reset of Scene and Chat show the start layout instead of the workspace
        bool IsStartLayout(WorkspaceId workspace) {
            return workspace == WorkspaceId(EditorWorkspace::Scene) || workspace == WorkspaceId(EditorWorkspace::Chat);
        }

        /// A window of the chats' node: a registered chat, or the window that holds their place
        bool IsChatWindow(ImGuiID windowId) {
            const Span<const String> chats = EditorChatWindows::GetInstance().GetIds();
            return windowId == ImHashStr(kChatPlaceholderName) || eastl::any_of(chats.begin(), chats.end(), [windowId](const String& chat) { return ImHashStr(chat.c_str()) == windowId; });
        }

        void SetNodeGuard(ImGuiID id, bool guarded) {
            if (ImGuiDockNode* const node = ImGui::DockBuilderGetNode(id)) {
                const ImGuiDockNodeFlags flags = node->LocalFlags;
                node->SetLocalFlags(guarded ? flags | ImGuiDockNodeFlags_NoDockingOverMe : flags & ~ImGuiDockNodeFlags_NoDockingOverMe);
            }
        }

        /// The next step of the cascade inside the work area for a window of @p size, on which no window but @p except lies exactly
        ImVec2 FindCascadePosition(ImVec2 size, ImGuiID except) {
            const ImGuiViewport* const viewport = ImGui::GetMainViewport();
            const float step = ImGui::GetFrameHeight() * kCascadeStepInFrames;
            const ImVec2 room(ImMax(viewport->WorkSize.x - size.x, 0.0f), ImMax(viewport->WorkSize.y - size.y, 0.0f));
            ImVec2 position;
            for (int slot = 1; slot <= kCascadeSlots; ++slot) {
                const float offset = step * static_cast<float>(slot);
                position = ImTrunc(
                    ImVec2(viewport->WorkPos.x + ImFmod(room.x * kCascadeStartShare + offset, room.x + 1.0f), viewport->WorkPos.y + ImFmod(room.y * kCascadeStartShare + offset, room.y + 1.0f)));
                if (!IsAtPosition(position, except)) {
                    break;
                }
            }
            return position;
        }

    }  // namespace

    void SetNextPanelWindowPos(const char* window, ImVec2 size) {
        const ImGuiID id = ImHashStr(window);
        if (ImGui::FindWindowByID(id) != nullptr || ImGui::FindWindowSettingsByID(id) != nullptr) {
            return;
        }
        ImGui::SetNextWindowPos(FindCascadePosition(size, 0), ImGuiCond_FirstUseEver);
    }

    PanelDock::PanelDock(Path userDirectory, WorkspaceCatalog catalog, WorkspaceId firstStart) : _model(std::move(userDirectory)), _catalog(std::move(catalog)), _start(firstStart) {
        // With nothing to read the model says by itself that the start layout is due
        static_cast<void>(_model.Load());
    }

    void PanelDock::ApplyPreset(WorkspaceId preset) {
        CollectPanels();
        _model.ApplyPreset(_catalog, preset);
        FollowPreset(preset);
    }

    void PanelDock::Reset() {
        CollectPanels();
        _model.ResetToStart(_catalog);
        if (IsStartLayout(_start)) {
            FollowPreset(EditorWorkspace::Chat);
        } else {
            ApplyPreset(_start);
        }
    }

    void PanelDock::FollowPreset(WorkspaceId preset) {
        const WorkspaceState ready = _catalog.MakeReadyState(preset);
        if (const auto viewport = ready.open.find(EditorPanelIds::kViewport); viewport != ready.open.end()) {
            _viewportOpen = viewport->second;
        }
        _rebuild = true;
        _pendingLayout.reset();
    }

    bool PanelDock::Move(PoolString id, PanelPlace place) {
        CollectPanels();
        if (!_model.Move(id, place)) {
            return false;
        }
        _moved.push_back(id);
        return true;
    }

    bool PanelDock::SetPinned(PoolString id, bool pinned) {
        CollectPanels();
        return pinned ? _model.Pin(id) : _model.Unpin(id);
    }

    void PanelDock::Press(PoolString id) {
        // The rail draws from the live catalogue: a panel made again since the last Draw must not be reached by its old pointer
        CollectPanels();
        const Shown* const shown = FindShown(id);
        const Optional<PanelPress> press = _model.Press(id);
        if (shown == nullptr || !press) {
            return;
        }
        if (*press == PanelPress::Front) {
            _pendingFront.push_back(id);
        } else {
            shown->panel->SetOpen(*press == PanelPress::Open);
        }
    }

    bool PanelDock::BringCoveredToFront(PoolString id) {
        // A paged layout has no tabs, and what the model saw last is the desktop's
        if (_paged || _model.Press(id) != Optional<PanelPress>(PanelPress::Front)) {
            return false;
        }
        _pendingFront.push_back(id);
        return true;
    }

    Optional<bool> PanelDock::FindPlacedPanelOpen(PoolString panel) const {
        const Span<const PoolString> named = _catalog.GetNamedPanels();
        // Only a document's: an app's other panels live as long as the editor, so the presets alone place them
        if (!_catalog.IsDocumentPanel(panel) || eastl::find(named.begin(), named.end(), panel) == named.end()) {
            return std::nullopt;
        }
        if (_paged) {
            return true;
        }
        if (const Optional<bool> stored = _model.FindOpen(panel)) {
            return stored;
        }
        const PoolString preset = _model.GetPreset();
        const WorkspaceId shown = _model.IsStartDue() ? _start : preset.Empty() ? WorkspaceId(EditorWorkspace::Chat) : WorkspaceId(preset);
        // A workspace of the engine lists no document panel, which then opens with its document
        const WorkspaceState ready = _catalog.MakeReadyState(shown);
        const auto found = ready.open.find(panel);
        return found == ready.open.end() || found->second;
    }

    Optional<PanelPlace> PanelDock::FindPanelColumn(PoolString panel) const {
        const PanelPlace place = _model.GetPlace(panel);
        if (_paged || !IsDockColumn(place)) {
            return std::nullopt;
        }
        return place;
    }

    void PanelDock::LoadLayout(String text) {
        _pendingLayout = std::move(text);
        _adoptSizes = true;
    }

    void PanelDock::ApplyPending() {
        while (const Optional<StringView> notice = _model.TakeRetiredNotice()) {
            LOG_INFO("Editor: {}; what was stored of the old panel is dropped", *notice);
            EditorToastEvent::Emit(ToastLevel::Info, *notice);
        }
        if (_paged) {
            return;
        }
        if (_readIni) {
            _readIni = false;
            if (const char* const file = ImGui::GetIO().IniFilename) {
                ImGui::LoadIniSettingsFromDisk(file);
            }
        }
        // ImGui reads imgui.ini in its first NewFrame, which would replace a layout loaded before it
        if (!_drawn || !_pendingLayout) {
            return;
        }
        ImGui::LoadIniSettingsFromMemory(_pendingLayout->c_str(), _pendingLayout->size());
        // False for the text kept aside from a paged layout, which holds windows alone
        static_cast<void>(_model.TakeLayoutState(StringView(*_pendingLayout)));
        // imgui.ini follows the loaded layout
        ImGui::MarkIniSettingsDirty();
        _pendingLayout.reset();
        _checkLoaded = true;
    }

    void PanelDock::Draw(ImGuiID dockspaceId, ImVec2 size) {
        _dockspace = dockspaceId;
        CollectPanels();
        if (_model.IsStartDue()) {
            // Only the start layout closes what the workspace of a first start would leave as its asset says
            if (IsStartLayout(_start)) {
                Reset();
            } else {
                ApplyPreset(_start);
            }
        }

        SplitColumn(size);
        const bool intact = ReadSkeleton();
        const bool loaded = std::exchange(_checkLoaded, false);
        // What a preset, a restart or a loaded text left is no move of the person, so such a tree is made anew before the screen is noted
        const bool buildFirst = _rebuild || (!intact && (!_drawn || loaded));
        if (buildFirst) {
            Build(size, _rebuild);
        } else if (intact) {
            RecordSizes();
        }
        if (_viewportOpen) {
            if (IEditorPanel* const viewport = EditorPanelRegistry::GetInstance().Find(EditorPanelIds::kViewport)) {
                viewport->SetOpen(*_viewportOpen);
            }
            _viewportOpen.reset();
        }
        // Before the closed ones are placed, which would leave nothing to tell a window that was docked
        PlaceMoved(size);
        PlacePanels();
        SyncChats();
        const PanelOrders& orders = NoteScreen();
        Execute(orders);
        // A person's move took a node away; the model has the new place now. A drag may still dock back
        if (!buildFirst && !intact && GImGui->MovingWindow == nullptr) {
            Build(size, false);
        }
        GuardNodes();
        BringToFront({orders.front.data(), orders.front.size()});
        BringToFront({_pendingFront.data(), _pendingFront.size()});
        _pendingFront.clear();
        // ImGui colours a dock splitter with Border, not Separator: in the gap colour it parts the panels with no line
        ImGui::PushStyleColor(ImGuiCol_Border, GetImGuiPalette().windowBg);
        ImGui::DockSpace(dockspaceId, size, ImGuiDockNodeFlags_NoDockingSplit);
        ImGui::PopStyleColor();
        DrawChatPlaceholder();
        _drawn = true;

        // Not while a button is down: a splitter or a window being dragged would write at every frame
        if (_model.IsChanged() && !ImGui::IsAnyMouseDown() && GImGui->MovingWindow == nullptr) {
            _model.Save();
        }
    }

    void PanelDock::SetPaged(bool paged) {
        if (paged == _paged) {
            return;
        }
        _paged = paged;
        const bool hasContext = ImGui::GetCurrentContext() != nullptr;
        if (paged) {
            _pendingFront.clear();
            _moved.clear();
            _desktopLayout.clear();
            if (const IEditorPanel* const viewport = EditorPanelRegistry::GetInstance().Find(EditorPanelIds::kViewport)) {
                _viewportBeforePaged = viewport->IsOpen();
            }
            if (hasContext) {
                if (_drawn) {
                    _desktopLayout = _pendingLayout ? *_pendingLayout : CaptureLayoutText();
                }
                // The windows of a paged layout leave their dock nodes, which then merge, and ImGui would write that tree to imgui.ini
                ImGuiIO& io = ImGui::GetIO();
                _iniFilename = io.IniFilename;
                io.IniFilename = nullptr;
            }
            if (_model.IsChanged()) {
                _model.Save();
            }
            return;
        }
        if (hasContext) {
            ImGui::GetIO().IniFilename = _iniFilename;
        }
        if (!_drawn) {
            _readIni = true;
        } else if (!_rebuild) {
            if (!_pendingLayout && !_desktopLayout.empty()) {
                _pendingLayout = _desktopLayout;
            }
            _viewportOpen = _viewportBeforePaged;
        }
        // The panels opened or closed in the paged layout are not carried back
        _model.FollowStored();
        _checkLoaded = true;
        _desktopLayout.clear();
    }

    void PanelDock::WarnOfUnknownPanels() const {
        const Span<const PoolString> docked = _catalog.GetNamedPanels();
        Vector<PoolString> named(docked.begin(), docked.end());
        // A panel that only pins name is in no dock list, so that no workspace closes it
        for (const WorkspaceId id : _catalog.GetDeclared()) {
            const ReadyWorkspace ready = _catalog.GetReady(id);
            if (!ready.pins) {
                continue;
            }
            for (const PoolString pin : *ready.pins) {
                const bool engine = eastl::any_of(GetWorkspacePanels().begin(), GetWorkspacePanels().end(), [pin](const WorkspacePanel& panel) { return panel.id == pin; });
                if (!engine && eastl::find(named.begin(), named.end(), pin) == named.end()) {
                    named.push_back(pin);
                }
            }
        }
        for (const PoolString panel : named) {
            if (!_catalog.IsDocumentPanel(panel) && PanelCatalog::GetInstance().Find(panel) == nullptr) {
                LOG_WARNING("EditorWorkspaces: '{}' is no panel of this editor (a panel asset needs a `command` to be one); a workspace that names it shows nothing for it", panel.ToStringView());
            }
        }
    }

    void PanelDock::Shutdown() {
        if (_model.IsChanged()) {
            _model.Save();
        }
    }

    ImGuiID PanelDock::GetNodeId(PanelPlace place) const {
        switch (place) {
            case PanelPlace::Left:
                return _nodes.left;
            case PanelPlace::Bottom:
                return _nodes.bottom;
            case PanelPlace::Right:
                return _nodes.right;
            default:
                return 0;
        }
    }

    void PanelDock::CollectPanels() {
        const PanelCatalog& catalog = PanelCatalog::GetInstance();
        if (catalog.GetVersion() == _catalogVersion) {
            return;
        }
        _catalogVersion = catalog.GetVersion();
        Vector<Shown> panels;
        for (const PanelCatalogEntry& entry : catalog.GetEntries()) {
            // Of two panels of one id only the first counts
            const bool listed = eastl::any_of(panels.begin(), panels.end(), [&entry](const Shown& shown) { return shown.id == entry.id; });
            if (listed || entry.panel == nullptr) {
                continue;
            }
            const Shown* const before = FindShown(entry.id);
            const bool placed = before != nullptr && before->panel == entry.panel && before->placed;
            panels.push_back(Shown{entry.id, entry.window, ImHashStr(entry.window.c_str()), entry.panel, placed, ImVec2(entry.width, entry.height)});
        }
        _panels = std::move(panels);
        _model.SetPanels(catalog.GetEntries());
    }

    void PanelDock::SplitColumn(ImVec2 size) {
        const ImGuiDockNode* const root = ImGui::DockBuilderGetNode(_dockspace);
        if (root == nullptr || !root->IsSplitNode() || root->SplitAxis != ImGuiAxis_X || !root->ChildNodes[0]->IsSplitNode()) {
            return;
        }
        ImGuiDockNode* const column = root->ChildNodes[1];
        if (!column->IsLeafNode() || column->IsCentralNode()) {
            return;
        }
        const bool panels = eastl::any_of(column->Windows.begin(), column->Windows.end(), [](const ImGuiWindow* window) { return !IsChatWindow(window->ID); });
        const ImGuiID selected = column->SelectedTabId;
        const float share = _model.GetRightBottomHeight();
        ImGuiID chat = 0;
        ImGuiID right = 0;
        // What the node holds goes to the half away from the direction of the split
        if (panels) {
            ImGui::DockBuilderSplitNode(column->ID, ImGuiDir_Up, 1.0f - share, &chat, &right);
        } else {
            ImGui::DockBuilderSplitNode(column->ID, ImGuiDir_Down, share, &right, &chat);
        }
        // A node read from imgui.ini has no size before its first DockSpace(), so the halves take theirs from the dock space
        ImGuiDockNode* const lower = ImGui::DockBuilderGetNode(right);
        lower->SizeRef.y = ImTrunc(size.y * share);
        ImGui::DockBuilderGetNode(chat)->SizeRef.y = size.y - lower->SizeRef.y;
        // ImGui moves the windows of a split node but not the tab a node without a tab bar yet is to select
        ImGui::DockBuilderGetNode(panels ? right : chat)->SelectedTabId = selected;
        _seenRight = 0.0f;
        ImGui::MarkIniSettingsDirty();
    }

    bool PanelDock::ReadSkeleton() {
        const auto isSplit = [](const ImGuiDockNode* node, ImGuiAxis axis) { return node != nullptr && node->IsSplitNode() && node->SplitAxis == axis; };
        const auto isLeaf = [](const ImGuiDockNode* node) { return node != nullptr && node->IsLeafNode(); };

        const ImGuiDockNode* const root = ImGui::DockBuilderGetNode(_dockspace);
        if (!isSplit(root, ImGuiAxis_X)) {
            return false;
        }
        const ImGuiDockNode* const main = root->ChildNodes[0];
        const ImGuiDockNode* const column = root->ChildNodes[1];
        if (!isSplit(main, ImGuiAxis_X) || !isSplit(column, ImGuiAxis_Y)) {
            return false;
        }
        const ImGuiDockNode* const chat = column->ChildNodes[0];
        const ImGuiDockNode* const right = column->ChildNodes[1];
        if (!isLeaf(chat) || !isLeaf(right)) {
            return false;
        }
        const ImGuiDockNode* const left = main->ChildNodes[0];
        const ImGuiDockNode* const center = main->ChildNodes[1];
        if (!isLeaf(left) || !isSplit(center, ImGuiAxis_Y)) {
            return false;
        }
        const ImGuiDockNode* const viewport = center->ChildNodes[0];
        const ImGuiDockNode* const bottom = center->ChildNodes[1];
        if (!isLeaf(viewport) || !viewport->IsCentralNode() || !isLeaf(bottom)) {
            return false;
        }
        _nodes = Nodes{left->ID, viewport->ID, bottom->ID, column->ID, chat->ID, right->ID};
        return true;
    }

    void PanelDock::RecordSizes() {
        const ImGuiDockNode* const root = ImGui::DockBuilderGetNode(_dockspace);
        if (root->Size.x <= 0.0f || root->Size.y <= 0.0f) {
            return;
        }
        // A node keeps the size ImGui refers to, which only a splitter moves
        const auto sizeOf = [](ImGuiID id, ImGuiAxis axis) { return ImGui::DockBuilderGetNode(id)->SizeRef[axis]; };
        const auto record = [this](float size, float whole, float& seen, void (PanelShellModel::*store)(float)) {
            if (size > 0.0f && (_adoptSizes || (seen > 0.0f && size != seen))) {
                (_model.*store)(size / whole);
            }
            seen = size;
        };
        record(sizeOf(_nodes.left, ImGuiAxis_X), root->Size.x, _seenLeft, &PanelShellModel::SetLeftWidth);
        record(sizeOf(_nodes.bottom, ImGuiAxis_Y), root->Size.y, _seenBottom, &PanelShellModel::SetBottomHeight);
        record(sizeOf(_nodes.column, ImGuiAxis_X), root->Size.x, _seenChat, &PanelShellModel::SetChatWidth);
        // Of the two halves of the column ImGui keeps the ratio, whatever their sum is
        const float right = sizeOf(_nodes.right, ImGuiAxis_Y);
        record(right, right + sizeOf(_nodes.chat, ImGuiAxis_Y), _seenRight, &PanelShellModel::SetRightBottomHeight);
        _adoptSizes = false;
    }

    void PanelDock::Build(ImVec2 size, bool fresh) {
        // What stands in the tree besides the panels and the viewport: a chat window, a debug panel of an app
        Vector<Pair<const char*, PanelNodeRole>> docked;
        ImGuiID bottomTab = 0;
        if (const ImGuiDockNode* const bottom = ImGui::DockBuilderGetNode(_nodes.bottom)) {
            bottomTab = bottom->SelectedTabId;
        }
        const ImGuiID viewportWindow = ImHashStr(ViewportWindowName());
        for (const ImGuiWindow* window : GImGui->Windows) {
            if (window->DockNode == nullptr || ImGui::DockNodeGetRootNode(window->DockNode)->ID != _dockspace || window->ID == viewportWindow) {
                continue;
            }
            if (eastl::none_of(_panels.begin(), _panels.end(), [window](const Shown& shown) { return shown.windowId == window->ID; })) {
                docked.emplace_back(window->Name, RoleOf(window->DockNode->ID));
            }
        }
        // A hidden column's chats are in no node, and would lose their place with the tree
        for (const String& chat : EditorChatWindows::GetInstance().GetIds()) {
            if (const PanelNodeRole role = RoleOf(DockOfWindow(ImHashStr(chat.c_str()))); NodeOfRole(role) != 0) {
                docked.emplace_back(chat.c_str(), role);
            }
        }

        // Before the tree goes, which would leave nothing to tell a window of its own that was docked
        for (const Shown& shown : _panels) {
            if (_model.GetPlace(shown.id) == PanelPlace::Window) {
                PlaceWindow(shown);
            }
        }

        ImGui::DockBuilderRemoveNode(_dockspace);
        ImGui::DockBuilderAddNode(_dockspace, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(_dockspace, size);
        // The right column is split off the whole height first, then the left column, then the part under what is left of the middle
        ImGuiID main = 0;
        ImGui::DockBuilderSplitNode(_dockspace, ImGuiDir_Right, _model.GetChatWidth(), &_nodes.column, &main);
        ImGui::DockBuilderSplitNode(_nodes.column, ImGuiDir_Down, _model.GetRightBottomHeight(), &_nodes.right, &_nodes.chat);
        ImGuiID center = 0;
        const float leftOfMain = ImClamp(_model.GetLeftWidth() / (1.0f - _model.GetChatWidth()), kMinDockShare, kMaxDockShare);
        ImGui::DockBuilderSplitNode(main, ImGuiDir_Left, leftOfMain, &_nodes.left, &center);
        ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, _model.GetBottomHeight(), &_nodes.bottom, &_nodes.viewport);

        ImGui::DockBuilderDockWindow(ViewportWindowName(), _nodes.viewport);
        for (Shown& shown : _panels) {
            PlaceWindow(shown);
            shown.placed = true;
        }
        for (const Pair<const char*, PanelNodeRole>& window : docked) {
            if (const ImGuiID node = NodeOfRole(window.second); node != 0) {
                ImGui::DockBuilderDockWindow(window.first, node);
            }
        }
        if (fresh) {
            for (const String& chat : EditorChatWindows::GetInstance().GetIds()) {
                ImGui::DockBuilderDockWindow(chat.c_str(), _nodes.chat);
            }
        }
        ImGui::DockBuilderGetNode(_nodes.bottom)->SelectedTabId = bottomTab;
        ImGui::DockBuilderFinish(_dockspace);
        ImGui::MarkIniSettingsDirty();
        _seenLeft = 0.0f;
        _seenBottom = 0.0f;
        _seenChat = 0.0f;
        _seenRight = 0.0f;
        _adoptSizes = false;
        _rebuild = false;
    }

    void PanelDock::SyncChats() {
        const Span<const String> ids = EditorChatWindows::GetInstance().GetIds();
        _knownChats.erase(eastl::remove_if(_knownChats.begin(), _knownChats.end(), [ids](const String& known) { return eastl::find(ids.begin(), ids.end(), known) == ids.end(); }), _knownChats.end());
        for (const String& id : ids) {
            if (eastl::find(_knownChats.begin(), _knownChats.end(), id) != _knownChats.end()) {
                continue;
            }
            // Without their node, in the middle of a drag, the chat waits for the next frame
            if (ImGui::DockBuilderGetNode(_nodes.chat) == nullptr) {
                return;
            }
            _knownChats.push_back(id);
            // The chats of the run before stay where they were left; one made now docks into the column
            if (_drawn || !HasStoredPlace(ImHashStr(id.c_str()), _dockspace)) {
                ImGui::DockBuilderDockWindow(id.c_str(), _nodes.chat);
            }
        }
    }

    void PanelDock::DrawChatPlaceholder() {
        const EditorChatWindows& chats = EditorChatWindows::GetInstance();
        const bool wanted = chats.HasSource() || AgentChanges::GetInstance().HasPending();
        if (!wanted || !chats.GetIds().empty() || !_model.IsChatShown() || ImGui::DockBuilderGetNode(_nodes.chat) == nullptr) {
            return;
        }
        // Part of the column: not moved out of it, and it takes no focus from a panel when the last chat closes
        ImGui::SetNextWindowDockID(_nodes.chat, ImGuiCond_Always);
        if (ImGui::Begin(kChatPlaceholderName, nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing)) {
            if (chats.HasSource() && ImGui::Button(kNewChatButton, ImVec2(-FLT_MIN, 0.0f))) {
                EditorCommandEvent::Emit(EditorCommandIds::kTerminalNewChat);
            }
            _changes.Draw(1.0f);
        }
        ImGui::End();
    }

    void PanelDock::PlaceMoved(ImVec2 size) {
        if (_moved.empty()) {
            return;
        }
        bool gone = false;
        for (const PoolString& id : _moved) {
            const Shown* const shown = FindShown(id);
            if (shown == nullptr) {
                continue;
            }
            const PanelPlace place = _model.GetPlace(id);
            PlaceWindow(*shown);
            gone = gone || (place != PanelPlace::Window && ImGui::DockBuilderGetNode(GetNodeId(place)) == nullptr);
        }
        _moved.clear();
        SplitColumn(size);
        if ((gone || !ReadSkeleton()) && GImGui->MovingWindow == nullptr) {
            Build(size, false);
        }
    }

    void PanelDock::FloatWindow(const Shown& panel) {
        const ImGuiViewport* const viewport = ImGui::GetMainViewport();
        const ImVec2 wanted(panel.floatSize.x > 0.0f ? panel.floatSize.x : kFloatingSize.x, panel.floatSize.y > 0.0f ? panel.floatSize.y : kFloatingSize.y);
        const ImVec2 size = ImMin(wanted, viewport->WorkSize);
        ImGuiWindow* const window = ImGui::FindWindowByID(panel.windowId);
        const ImVec2 position = FindCascadePosition(size, panel.windowId);
        if (window != nullptr) {
            ImGui::SetWindowPos(window, position);
            ImGui::SetWindowSize(window, size);
            ImGui::MarkIniSettingsDirty(window);
            return;
        }
        ImGuiWindowSettings* settings = ImGui::FindWindowSettingsByID(panel.windowId);
        if (settings == nullptr) {
            settings = ImGui::CreateNewWindowSettings(panel.window.c_str());
        }
        settings->Pos = ImVec2ih(ImVec2(position.x - viewport->Pos.x, position.y - viewport->Pos.y));
        settings->Size = ImVec2ih(size);
        settings->DockId = 0;
        ImGui::MarkIniSettingsDirty();
    }

    void PanelDock::PlacePanels() {
        for (Shown& shown : _panels) {
            // A closed one is kept docked where it opens, so it is there in its first frame
            if (!shown.placed || !shown.panel->IsOpen()) {
                PlaceWindow(shown);
                shown.placed = true;
            }
        }
    }

    void PanelDock::PlaceWindow(const Shown& panel) {
        const PanelPlace place = _model.GetPlace(panel.id);
        const ImGuiID target = GetNodeId(place);
        if (place != PanelPlace::Window && ImGui::DockBuilderGetNode(target) == nullptr) {
            return;
        }
        const ImGuiID current = DockOfWindow(panel.windowId);
        PanelNodeRole wanted = PanelNodeRole::Outside;
        if (place == PanelPlace::Left) {
            wanted = PanelNodeRole::Left;
        } else if (place == PanelPlace::Bottom) {
            wanted = PanelNodeRole::Bottom;
        } else if (place == PanelPlace::Right) {
            wanted = PanelNodeRole::Right;
        }
        // A window a workspace or a command made one of its own gets a size and a place when ImGui has none or keeps those of a node. One that is a window by
        // its asset draws itself so
        const bool made = ImGui::FindWindowByID(panel.windowId) != nullptr || ImGui::FindWindowSettingsByID(panel.windowId) != nullptr;
        const bool floats = place == PanelPlace::Window && _model.IsPutInWindow(panel.id) && (!made || RoleOf(current) != PanelNodeRole::Outside);
        // A window of its own that floats in a group of the person's stays there
        if (RoleOf(current) != wanted) {
            ImGui::DockBuilderDockWindow(panel.window.c_str(), target);
        }
        if (floats) {
            FloatWindow(panel);
        }
    }

    const PanelOrders& PanelDock::NoteScreen() {
        // A window that is being dragged has no place yet: the model counts the move from the one it had
        const bool moving = GImGui->MovingWindow != nullptr;
        _sightings.clear();
        for (const Shown& shown : _panels) {
            PanelSighting sighting{shown.id, shown.panel->IsOpen(), std::nullopt, true, shown.panel->IsKeptByWorkspaces()};
            if (const ImGuiWindow* const window = ImGui::FindWindowByID(shown.windowId)) {
                if (!moving) {
                    const PanelNodeRole role = RoleOf(window->DockNode != nullptr ? window->DockNode->ID : window->DockId);
                    if (role == PanelNodeRole::Left) {
                        sighting.place = PanelPlace::Left;
                    } else if (role == PanelNodeRole::Bottom) {
                        sighting.place = PanelPlace::Bottom;
                    } else if (role == PanelNodeRole::Right) {
                        sighting.place = PanelPlace::Right;
                    } else if (role == PanelNodeRole::Outside) {
                        sighting.place = PanelPlace::Window;
                    }
                }
                sighting.front = window->DockNode == nullptr || window->DockNode->VisibleWindow == window;
            }
            _sightings.push_back(sighting);
        }
        return _model.Note({_sightings.data(), _sightings.size()});
    }

    void PanelDock::Execute(const PanelOrders& orders) {
        for (const PoolString& id : orders.open) {
            if (const Shown* const shown = FindShown(id)) {
                shown->panel->SetOpen(true);
            }
        }
        for (const PoolString& id : orders.close) {
            if (const Shown* const shown = FindShown(id)) {
                shown->panel->SetOpen(false);
            }
        }
    }

    void PanelDock::BringToFront(Span<const PoolString> panels) {
        for (const PoolString& id : panels) {
            const Shown* const shown = FindShown(id);
            ImGuiWindow* const window = shown != nullptr ? ImGui::FindWindowByID(shown->windowId) : nullptr;
            if (window == nullptr) {
                continue;
            }
            ImGui::FocusWindow(window);
            if (ImGuiDockNode* const node = ImGui::DockBuilderGetNode(window->DockId); node != nullptr && window->TabId != 0) {
                node->SelectedTabId = window->TabId;
                if (node->TabBar != nullptr) {
                    node->TabBar->NextSelectedTabId = window->TabId;
                }
            }
        }
    }

    void PanelDock::GuardNodes() {
        const ImGuiWindow* const moving = GImGui->MovingWindow;
        // The viewport and a chat window can still be dragged back to their own places
        SetNodeGuard(_nodes.viewport, moving == nullptr || moving->ID != ImHashStr(ViewportWindowName()));
        const bool movingChat = moving != nullptr && IsChatWindow(moving->ID);
        // ImGui delivers a drop in the frame of the release, in which nothing moves any more
        const bool draggedChat = std::exchange(_movingChat, movingChat) || movingChat;
        SetNodeGuard(_nodes.chat, !draggedChat);
        SetNodeGuard(_nodes.right, draggedChat);
    }

    PanelNodeRole PanelDock::RoleOf(ImGuiID node) const {
        if (node == 0) {
            return PanelNodeRole::Outside;
        }
        if (ImGuiDockNode* const found = ImGui::DockBuilderGetNode(node)) {
            if (ImGui::DockNodeGetRootNode(found)->ID != _dockspace) {
                return PanelNodeRole::Outside;
            }
            if (found->IsCentralNode()) {
                return PanelNodeRole::Center;
            }
            if (!found->IsLeafNode()) {
                return PanelNodeRole::Stale;
            }
        }
        // A node that is gone still says what a closed window was in
        if (node == _nodes.left) {
            return PanelNodeRole::Left;
        }
        if (node == _nodes.bottom) {
            return PanelNodeRole::Bottom;
        }
        if (node == _nodes.right) {
            return PanelNodeRole::Right;
        }
        if (node == _nodes.chat) {
            return PanelNodeRole::Chat;
        }
        return node == _nodes.viewport ? PanelNodeRole::Center : PanelNodeRole::Stale;
    }

    ImGuiID PanelDock::NodeOfRole(PanelNodeRole role) const {
        switch (role) {
            case PanelNodeRole::Left:
                return _nodes.left;
            case PanelNodeRole::Bottom:
                return _nodes.bottom;
            case PanelNodeRole::Right:
                return _nodes.right;
            case PanelNodeRole::Chat:
                return _nodes.chat;
            case PanelNodeRole::Center:
                return _nodes.viewport;
            default:
                return 0;
        }
    }

    const PanelDock::Shown* PanelDock::FindShown(PoolString id) const {
        const auto found = eastl::find_if(_panels.begin(), _panels.end(), [id](const Shown& shown) { return shown.id == id; });
        return found != _panels.end() ? &*found : nullptr;
    }

}  // namespace BECore
