#include "WorkspaceSwitcher.h"

#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/WorkspaceLayouts.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        String CaptureLayoutText() {
            size_t size = 0;
            const char* text = ImGui::SaveIniSettingsToMemory(&size);
            // SaveIniSettingsToMemory cancels the pending write of imgui.ini
            ImGui::MarkIniSettingsDirty();
            return String(text, size);
        }

        WorkspaceState CaptureScreen() {
            const EditorPanelRegistry& registry = EditorPanelRegistry::GetInstance();
            WorkspaceState shown{CaptureLayoutText(), {}};
            for (const EditorPanelRegistry::Entry& entry : registry.GetEntries()) {
                shown.open.insert(MakePair(entry.id, entry.panel->IsOpen()));
            }
            return shown;
        }

        void ApplyOpenFlags(const WorkspacePanelStates& states) {
            for (const EditorPanelRegistry::Entry& entry : EditorPanelRegistry::GetInstance().GetEntries()) {
                if (const auto found = states.find(entry.id); found != states.end() && entry.panel->IsKeptByWorkspaces()) {
                    entry.panel->SetOpen(found->second);
                }
            }
        }

        /// The dock node a registered chat window is in or was just docked to, 0 when it floats or ImGui knows nothing of it yet
        ImGuiID DockedNodeOf(const String& windowId) {
            const ImGuiID id = ImHashStr(windowId.c_str());
            ImGuiID node = 0;
            if (const ImGuiWindow* const window = ImGui::FindWindowByID(id)) {
                node = window->DockNode != nullptr ? window->DockNode->ID : window->DockId;
            } else if (const ImGuiWindowSettings* const settings = ImGui::FindWindowSettingsByID(id)) {
                node = settings->DockId;
            }
            return ImGui::DockBuilderGetNode(node) != nullptr ? node : 0;
        }

    }  // namespace

    WorkspaceSwitcher::WorkspaceSwitcher(Path userDirectory, WorkspaceId firstStart, WorkspaceCatalog catalog) : _model(std::move(userDirectory), std::move(catalog)) {
        _model.Load(firstStart);
    }

    Optional<bool> WorkspaceSwitcher::FindPlacedPanelOpen(PoolString panel) const {
        const WorkspaceCatalog& catalog = GetCatalog();
        const Span<const PoolString> named = catalog.GetNamedPanels();
        // Only a document's: an app's other panels live as long as the editor, so the switches alone place them
        if (!catalog.IsDocumentPanel(panel) || eastl::find(named.begin(), named.end(), panel) == named.end()) {
            return std::nullopt;
        }
        if (_paged) {
            return true;
        }
        if (const WorkspaceState* const stored = _model.FindStored(GetActive())) {
            if (const auto found = stored->open.find(panel); found != stored->open.end()) {
                return found->second;
            }
        }
        // A workspace of the engine lists no document panel, which then opens with its document
        const WorkspaceState ready = catalog.MakeReadyState(GetActive());
        const auto found = ready.open.find(panel);
        return found == ready.open.end() || found->second;
    }

    void WorkspaceSwitcher::SwitchTo(WorkspaceId target) {
        if (target == _model.GetActive()) {
            return;
        }
        // Only what is really on screen: not before the first layout, nor while an earlier change waits
        Optional<WorkspaceState> shown;
        if (_started && !_paged && !_model.IsPending()) {
            shown = CaptureScreen();
        }
        if (Optional<WorkspaceState> answer = _model.SwitchTo(target, shown ? &*shown : nullptr)) {
            SetPending(std::move(*answer));
            _model.Save();
        }
    }

    void WorkspaceSwitcher::Reset() {
        SetPending(_model.Reset());
        _model.Save();
    }

    void WorkspaceSwitcher::LoadLayout(String text) {
        _model.LoadLayout(StringView(text));
        // A switch that still waits keeps its panel flags and gets this layout
        WorkspaceState state = _pending ? std::move(*_pending) : WorkspaceState{};
        state.layout = std::move(text);
        SetPending(std::move(state));
        _model.Save();
    }

    void WorkspaceSwitcher::SetPending(WorkspaceState state) {
        _pending = std::move(state);
        _buildReady = false;
        _checkTree = false;
    }

    void WorkspaceSwitcher::ApplyPending() {
        // ImGui reads imgui.ini in its first NewFrame, which would replace a layout loaded before it
        if (!_started || _paged || !_pending) {
            return;
        }
        ApplyOpenFlags(_pending->open);
        if (_pending->layout.empty()) {
            _buildReady = true;
        } else {
            ImGui::LoadIniSettingsFromMemory(_pending->layout.c_str(), _pending->layout.size());
            // imgui.ini follows the loaded layout
            ImGui::MarkIniSettingsDirty();
            _checkTree = true;
            _model.MarkApplied();
        }
        _pending.reset();
    }

    void WorkspaceSwitcher::SetPaged(bool paged) {
        if (paged == _paged) {
            return;
        }
        const bool hasContext = ImGui::GetCurrentContext() != nullptr;
        if (paged) {
            // Only what is really on screen, as in SwitchTo
            if (_started && !_model.IsPending() && hasContext) {
                NoteOpenFlags();
                _model.StoreLayout(StringView(CaptureLayoutText()));
                _model.Save();
            }
            _paged = true;
            if (hasContext) {
                // The windows of a paged layout leave their dock nodes, which then merge, and ImGui would write that tree to imgui.ini; the file keeps the desktop layout instead.
                // When this is the start of the run, ImGui has not read imgui.ini yet and reads nothing: Desktop restores the stored layout
                ImGuiIO& io = ImGui::GetIO();
                _iniFilename = io.IniFilename;
                io.IniFilename = nullptr;
            }
            return;
        }
        _paged = false;
        if (hasContext) {
            ImGui::GetIO().IniFilename = _iniFilename;
        }
        // A change that waited since before the paged layout, or came during it, is shown by ApplyPending as it is
        if (_started && !_pending && !_model.IsPending()) {
            SetPending(_model.Restore());
        }
    }

    void WorkspaceSwitcher::Update(ImGuiID dockspaceId, ImVec2 size) {
        if (!_started) {
            Start(dockspaceId, size);
            SyncChatWindows(dockspaceId, true, false);
            return;
        }
        // Only the Chat workspace marks a chat as seen: a chat made elsewhere stays unseen until the Chat layout is shown, where a ready build docks it with the rest and a loaded text leaves it to
        // the first plain Update
        const bool inChat = _model.GetActive() == EditorWorkspace::Chat;
        bool markSeen = inChat;
        bool dockNew = false;
        if (_buildReady) {
            _buildReady = false;
            BuildWorkspaceLayout(dockspaceId, size, GetCatalog().GetReady(_model.GetActive()));
            ImGui::MarkIniSettingsDirty();
            _model.MarkApplied();
        } else if (_checkTree) {
            _checkTree = false;
            if (ImGui::DockBuilderGetNode(dockspaceId) == nullptr) {
                BuildWorkspaceLayout(dockspaceId, size, GetCatalog().GetReady(_model.GetActive()));
            } else {
                markSeen = false;
            }
        } else if (inChat && !_paged) {
            dockNew = true;
        }
        SyncChatWindows(dockspaceId, markSeen || dockNew, dockNew);
        NoteOpenFlags();
    }

    void WorkspaceSwitcher::SyncChatWindows(ImGuiID dockspaceId, bool markSeen, bool dockNew) {
        const Span<const String> ids = EditorChatWindows::GetInstance().GetIds();
        _knownChats.erase(eastl::remove_if(_knownChats.begin(), _knownChats.end(), [ids](const String& known) { return eastl::find(ids.begin(), ids.end(), known) == ids.end(); }), _knownChats.end());
        if (!markSeen) {
            return;
        }
        for (const String& id : ids) {
            if (eastl::find(_knownChats.begin(), _knownChats.end(), id) != _knownChats.end()) {
                continue;
            }
            // Known first, so it is never docked twice and never taken for the chat it should join
            _knownChats.push_back(id);
            if (dockNew) {
                DockNewChat(dockspaceId, id);
            }
        }
    }

    void WorkspaceSwitcher::DockNewChat(ImGuiID dockspaceId, const String& windowId) {
        for (const String& other : _knownChats) {
            if (other == windowId) {
                continue;
            }
            if (const ImGuiID node = DockedNodeOf(other); node != 0) {
                ImGui::DockBuilderDockWindow(windowId.c_str(), node);
                return;
            }
        }
        const ImGuiDockNode* const root = ImGui::DockBuilderGetNode(dockspaceId);
        // A split tree is the user's own arrangement; the window floats there
        if (root == nullptr || !root->IsLeafNode()) {
            return;
        }
        ImGuiID column = 0;
        ImGui::DockBuilderSplitNode(dockspaceId, ImGuiDir_Left, GetReadyWorkspace(EditorWorkspace::Chat).leftWidth, &column, nullptr);
        ImGui::DockBuilderDockWindow(windowId.c_str(), column);
        ImGui::DockBuilderFinish(dockspaceId);
    }

    void WorkspaceSwitcher::Start(ImGuiID dockspaceId, ImVec2 size) {
        _started = true;
        const WorkspaceState* const stored = _model.FindStored(_model.GetActive());
        const bool hasTree = ImGui::DockBuilderGetNode(dockspaceId) != nullptr;
        if (stored != nullptr) {
            ApplyOpenFlags(stored->open);
        } else if (_model.GetActive() != EditorWorkspace::Scene || (!hasTree && GetCatalog().HasDeclared())) {
            // A first start in another workspace (EditorConfig::workspace): the panel assets open as the Scene workspace has them, not as this one needs. With
            // workspaces of an app, a panel of its own that opens by itself would float over the ready layout of Scene too
            ApplyOpenFlags(GetCatalog().MakeReadyState(_model.GetActive()).open);
        }
        // A change asked before the first frame comes at the next; else the tree of imgui.ini is what the last session showed
        if (_pending || hasTree) {
            return;
        }
        if (stored != nullptr) {
            SetPending(_model.Restore());
        } else {
            BuildWorkspaceLayout(dockspaceId, size, GetCatalog().GetReady(_model.GetActive()));
        }
    }

    void WorkspaceSwitcher::NoteOpenFlags() {
        const EditorPanelRegistry& registry = EditorPanelRegistry::GetInstance();
        bool changed = false;
        for (const EditorPanelRegistry::Entry& entry : registry.GetEntries()) {
            // Of two panels of one id only the first counts, or the flag would change in every frame
            if (registry.Find(entry.id) == entry.panel && entry.panel->IsKeptByWorkspaces()) {
                changed = _model.NoteOpen(entry.id, entry.panel->IsOpen()) || changed;
            }
        }
        if (changed) {
            _model.Save();
        }
    }

    void WorkspaceSwitcher::WarnOfUnknownPanels() const {
        const WorkspaceCatalog& catalog = GetCatalog();
        for (const PoolString panel : catalog.GetNamedPanels()) {
            if (!catalog.IsDocumentPanel(panel) && EditorPanelRegistry::GetInstance().Find(panel) == nullptr) {
                LOG_WARNING("EditorWorkspaces: '{}' is no docked panel of this editor; the workspaces that name it leave its place empty", panel.ToStringView());
            }
        }
    }

    StringView WorkspaceSwitcher::GetStoredLayout() const {
        const WorkspaceState* const stored = _model.FindStored(_model.GetActive());
        return stored != nullptr ? StringView(stored->layout) : StringView();
    }

    void WorkspaceSwitcher::Shutdown() {
        if (!_started || _paged || _model.IsPending()) {
            return;
        }
        _model.StoreLayout(StringView(CaptureLayoutText()));
        _model.Save();
    }

}  // namespace BECore
