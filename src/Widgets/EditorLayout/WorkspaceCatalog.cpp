#include "WorkspaceCatalog.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Utils/AsciiText.h>
#include <Generated/WorkspaceCatalog.gen.hpp>
#include <Widgets/EditorLayout/EditorPanelIds.h>

namespace BECore {

    namespace {

        constexpr auto kWorkspacesConfigName = "EditorWorkspaces"_intern;

        constexpr float kWideSideWidth = 0.4f;
        // Of the narrower rest that a wide right column leaves, so the left column is about as wide as in the other layouts
        constexpr float kLeftWidthBesideWide = 0.275f;
        // Agents has no right column, so this is a share of the whole dock space: the Todo card beside the Viewport
        constexpr float kAgentsLeftWidth = 0.3f;
        // Chat has no right column either, so this is a share of the whole dock space: the chat windows beside the Viewport
        constexpr float kChatLeftWidth = 0.4f;

        bool IsWorkspaceName(StringView name) {
            const auto isNameChar = [](char letter) { return AsciiText::IsAlpha(letter) || AsciiText::IsDigit(letter) || letter == '_'; };
            return !name.empty() && AsciiText::IsAlpha(name.front()) && eastl::all_of(name.begin(), name.end(), isNameChar);
        }

        bool IsEnginePanel(PoolString id) {
            const Span<const WorkspacePanel> panels = GetWorkspacePanels();
            return eastl::any_of(panels.begin(), panels.end(), [id](const WorkspacePanel& panel) { return panel.id == id; });
        }

        float ClampShare(float share, StringView workspace, StringView field) {
            // Written so that a NaN is out of bounds too
            if (share >= kMinDockShare && share <= kMaxDockShare) {
                return share;
            }
            const float clamped = share > kMaxDockShare ? kMaxDockShare : kMinDockShare;
            LOG_WARNING("EditorWorkspaces: {} of '{}' is out of {}..{}; {} is used", field, workspace, kMinDockShare, kMaxDockShare, clamped);
            return clamped;
        }

        /// The share a workspace says, within its bounds; 0 for one it does not say
        float ReadShare(Optional<float> share, StringView workspace, StringView field) {
            return share ? ClampShare(*share, workspace, field) : 0.0f;
        }

        /// The slot that @p panel stands in for the word @p said
        WorkspaceSlot ResolveSlot(PoolString panel, WorkspaceSlot said, StringView workspace) {
            if (panel == EditorPanelIds::kViewport) {
                if (said != WorkspaceSlot::Center) {
                    LOG_WARNING("EditorWorkspaces: the viewport of '{}' is the middle of the editor; its slot {} is read as Center", workspace, EnumUtils<WorkspaceSlot>::ToString(said));
                }
                return WorkspaceSlot::Center;
            }
            Optional<WorkspaceSlot> instead;
            if (said == WorkspaceSlot::LeftBottom || said == WorkspaceSlot::Center) {
                instead = WorkspaceSlot::CenterBottom;
            } else if (said == WorkspaceSlot::RightBottom) {
                instead = WorkspaceSlot::Right;
            }
            if (!instead) {
                return said;
            }
            LOG_WARNING("EditorWorkspaces: '{}' of '{}' cannot stand in {}; it is put in {}", panel.ToStringView(), workspace, EnumUtils<WorkspaceSlot>::ToString(said),
                        EnumUtils<WorkspaceSlot>::ToString(*instead));
            return *instead;
        }

        /// One panel stands in the column @p column at a time: the first open one that asks for the front, else the first open one. @p saidOpen: the panels the
        /// file says are open, which are told when they are closed all the same
        void KeepOneOpenInColumn(Vector<WorkspaceDock>& docks, WorkspaceSlot column, Span<const PoolString> saidOpen, StringView workspace) {
            const auto isOpenThere = [column](const WorkspaceDock& dock) { return dock.slot == column && dock.open; };
            auto keeper = eastl::find_if(docks.begin(), docks.end(), [&isOpenThere](const WorkspaceDock& dock) { return isOpenThere(dock) && dock.front; });
            if (keeper == docks.end()) {
                keeper = eastl::find_if(docks.begin(), docks.end(), isOpenThere);
            }
            const StringView side = column == WorkspaceSlot::Left ? "left" : "right";
            for (auto dock = docks.begin(); dock != docks.end(); ++dock) {
                if (dock == keeper || !isOpenThere(*dock)) {
                    continue;
                }
                dock->open = false;
                if (eastl::find(saidOpen.begin(), saidOpen.end(), dock->panel) != saidOpen.end()) {
                    LOG_WARNING("EditorWorkspaces: '{}' of '{}' says it is open, but '{}' is the one open on the {}", dock->panel.ToStringView(), workspace, keeper->panel.ToStringView(), side);
                }
            }
        }

    }  // namespace

    Span<const WorkspacePanel> GetWorkspacePanels() {
        using namespace EditorPanelIds;
        static const Array<WorkspacePanel, 19> panels = {{
            {kViewport, "Viewport"},
            {kSceneEditor, "Scene Editor"},
            {kAssetBrowser, "Files###AssetBrowser"},
            {kConsole, kConsoleWindow},
            {kProfiler, "Profiler###Profiler"},
            {kPoolStrings, "Pool Strings###PoolStrings"},
            {kGenerate, "Generate###Generate"},
            {kArtInbox, "Art Inbox###ArtInbox"},
            {kArtSources, "Art Sources###ArtSources"},
            {kAppPanel, "App###AppPanel"},
            {kFileChanges, "File changes###FileChanges"},
            {kFieldHelp, "Field Help###FieldHelp"},
            {kStringTable, "String Table###StringTable"},
            {kThemeEditor, "Theme Editor###ThemeEditor"},
            {kActivity, "Activity###Activity"},
            {kParticleEditor, "Particle Editor###ParticleEditor"},
            {kShaders, "Shaders###Shaders"},
            {kMcpConnect, "MCP###McpConnect"},
            {kTodo, "Todo###Todo"},
        }};
        return {panels.data(), panels.size()};
    }

    StringView WorkspaceWindowName(PoolString panelId) {
        for (const WorkspacePanel& panel : GetWorkspacePanels()) {
            if (panel.id == panelId) {
                return panel.window;
            }
        }
        return "";
    }

    const ReadyWorkspace& GetReadyWorkspace(EditorWorkspace workspace) {
        using namespace EditorPanelIds;
        using Slot = WorkspaceSlot;
        static const Array<WorkspaceDock, 2> scene = {{
            {kSceneEditor, Slot::Left},
            {kViewport, Slot::Center},
        }};
        static const Array<WorkspaceDock, 3> ui = {{
            {kSceneEditor, Slot::Left},
            {kViewport, Slot::Center},
            {kAssetBrowser, Slot::CenterBottom},
        }};
        static const Array<WorkspaceDock, 3> animation = {{
            {kSceneEditor, Slot::Left},
            {kViewport, Slot::Center},
            {kAssetBrowser, Slot::CenterBottom},
        }};
        static const Array<WorkspaceDock, 4> profiling = {{
            {kSceneEditor, Slot::Left},
            {kViewport, Slot::Center},
            {kConsole, Slot::CenterBottom},
            {kProfiler, Slot::CenterBottom},
        }};
        static const Array<WorkspaceDock, 2> agents = {{
            {kTodo, Slot::Left},
            {kViewport, Slot::Center},
        }};
        static const Array<WorkspaceDock, 1> chat = {{
            {kViewport, Slot::Center},
        }};
        static const Array<ReadyWorkspace, EnumUtils<EditorWorkspace>::Count()> ready = {{
            {kDockSideWidth, kDockLeftWidth, kDockBottomHeight, 0.0f, 0.0f, {scene.data(), scene.size()}},
            {kDockSideWidth, kDockLeftWidth, 0.0f, kDockBottomHeight, 0.0f, {ui.data(), ui.size()}},
            {kDockSideWidth, kDockLeftWidth, 0.0f, kDockBottomHeight, 0.0f, {animation.data(), animation.size()}},
            {kWideSideWidth, kLeftWidthBesideWide, 0.0f, kDockBottomHeight, 0.0f, {profiling.data(), profiling.size()}},
            {0.0f, kAgentsLeftWidth, 0.0f, 0.0f, 0.0f, {agents.data(), agents.size()}},
            {0.0f, kChatLeftWidth, 0.0f, 0.0f, 0.0f, {chat.data(), chat.size()}},
        }};
        return ready[static_cast<size_t>(workspace)];
    }

    WorkspaceState MakeReadyState(EditorWorkspace workspace) {
        WorkspaceState state;
        for (const WorkspacePanel& panel : GetWorkspacePanels()) {
            state.open[panel.id] = false;
        }
        for (const WorkspaceDock& dock : GetReadyWorkspace(workspace).docks) {
            state.open[dock.panel] = dock.open;
        }
        return state;
    }

    WorkspaceCatalog::WorkspaceCatalog() {
        for (const EditorWorkspace workspace : EnumUtils<EditorWorkspace>::Values()) {
            _ids.emplace_back(workspace);
        }
    }

    bool WorkspaceCatalog::Add(const EditorWorkspaceEntry& entry) {
        const StringView name = entry.name;
        if (!IsWorkspaceName(name)) {
            LOG_WARNING("EditorWorkspaces: '{}' is no workspace name (a letter, then letters, digits and _); the workspace is left out", name);
            return false;
        }
        for (const WorkspaceId& id : _ids) {
            if (AsciiText::EqualsIgnoreCase(id.name.ToStringView(), name)) {
                LOG_WARNING("EditorWorkspaces: the name '{}' is taken by the workspace '{}'; the workspace is left out", name, id.name.ToStringView());
                return false;
            }
        }

        Declared declared;
        declared.ready.chat = entry.chat;
        declared.ready.rightWidth = ReadShare(entry.rightWidth, name, "rightWidth");
        declared.ready.leftWidth = ReadShare(entry.leftWidth, name, "leftWidth");
        declared.ready.centerBottomHeight = ReadShare(entry.centerBottomHeight, name, "centerBottomHeight");
        declared.ready.rightBottomHeight = ReadShare(entry.rightBottomHeight, name, "rightBottomHeight");
        if (entry.leftBottomHeight) {
            LOG_WARNING("EditorWorkspaces: leftBottomHeight of '{}' is not read; the part under the viewport is sized by centerBottomHeight", name);
        }
        Vector<PoolString> saidOpen;
        for (const EditorWorkspacePanelEntry& panel : entry.panels) {
            const Optional<WorkspaceSlot> slot = EnumUtils<WorkspaceSlot>::Cast(StringView(panel.slot));
            if (panel.panel.Empty() || !slot) {
                LOG_WARNING("EditorWorkspaces: panel '{}' of '{}' has no id or '{}' is no slot; the panel is left out", panel.panel.ToStringView(), name, panel.slot);
                continue;
            }
            const bool listed = eastl::any_of(declared.docks.begin(), declared.docks.end(), [&panel](const WorkspaceDock& dock) { return dock.panel == panel.panel; });
            if (listed) {
                LOG_WARNING("EditorWorkspaces: panel '{}' is listed twice in '{}'; the first counts", panel.panel.ToStringView(), name);
                continue;
            }
            declared.docks.push_back(WorkspaceDock{panel.panel, ResolveSlot(panel.panel, *slot, name), panel.open.value_or(true), panel.front.value_or(false)});
            if (panel.open.value_or(false)) {
                saidOpen.push_back(panel.panel);
            }
            if (!IsEnginePanel(panel.panel) && eastl::find(_namedPanels.begin(), _namedPanels.end(), panel.panel) == _namedPanels.end()) {
                _namedPanels.push_back(panel.panel);
            }
        }
        for (const WorkspaceSlot column : {WorkspaceSlot::Left, WorkspaceSlot::Right}) {
            KeepOneOpenInColumn(declared.docks, column, {saidOpen.data(), saidOpen.size()}, name);
        }
        if (entry.pins) {
            Vector<PoolString>& pins = declared.pins.emplace();
            for (const EditorWorkspacePinEntry& pin : *entry.pins) {
                if (pin.panel.Empty() || eastl::find(pins.begin(), pins.end(), pin.panel) != pins.end()) {
                    LOG_WARNING("EditorWorkspaces: a pin of '{}' names no panel or '{}' a second time; it is left out", name, pin.panel.ToStringView());
                    continue;
                }
                pins.push_back(pin.panel);
            }
        }
        _declared.push_back(std::move(declared));
        _ids.emplace_back(PoolString::Intern(name));
        return true;
    }

    void WorkspaceCatalog::SetDocumentPanels(Span<const PoolString> ids) {
        _documentPanels.assign(ids.begin(), ids.end());
    }

    bool WorkspaceCatalog::IsDocumentPanel(PoolString id) const {
        return eastl::find(_documentPanels.begin(), _documentPanels.end(), id) != _documentPanels.end();
    }

    Optional<size_t> WorkspaceCatalog::FindIndex(WorkspaceId id) const {
        const auto found = eastl::find(_ids.begin(), _ids.end(), id);
        return found != _ids.end() ? Optional<size_t>(static_cast<size_t>(found - _ids.begin())) : std::nullopt;
    }

    Optional<WorkspaceId> WorkspaceCatalog::Find(StringView name) const {
        for (const WorkspaceId& id : _ids) {
            if (id.name.ToStringView() == name) {
                return id;
            }
        }
        return std::nullopt;
    }

    ReadyWorkspace WorkspaceCatalog::GetReady(WorkspaceId id) const {
        const size_t index = FindIndex(id).value_or(0);
        constexpr size_t engineCount = EnumUtils<EditorWorkspace>::Count();
        if (index < engineCount) {
            return GetReadyWorkspace(static_cast<EditorWorkspace>(index));
        }
        const Declared& declared = _declared[index - engineCount];
        ReadyWorkspace ready = declared.ready;
        ready.docks = {declared.docks.data(), declared.docks.size()};
        if (declared.pins) {
            ready.pins = Span<const PoolString>(declared.pins->data(), declared.pins->size());
        }
        return ready;
    }

    bool WorkspaceCatalog::IsDeclared(WorkspaceId id) const {
        return FindIndex(id).value_or(0) >= EnumUtils<EditorWorkspace>::Count();
    }

    WorkspaceState WorkspaceCatalog::MakeReadyState(WorkspaceId id) const {
        const bool declared = IsDeclared(id);
        WorkspaceState state;
        for (const WorkspacePanel& panel : GetWorkspacePanels()) {
            state.open[panel.id] = false;
        }
        for (const PoolString panel : _namedPanels) {
            if (declared || !IsDocumentPanel(panel)) {
                state.open[panel] = false;
            }
        }
        for (const WorkspaceDock& dock : GetReady(id).docks) {
            state.open[dock.panel] = dock.open;
        }
        return state;
    }

    WorkspaceCatalog ReadWorkspaceCatalog() {
        WorkspaceCatalog catalog;
        const ConfigManager& configs = CoreManager::GetConfigManager();
        const PoolString name = kWorkspacesConfigName;
        if (!configs.HasConfig(name)) {
            return catalog;
        }
        const auto deserializer = configs.CreateDeserializer(name);
        if (!deserializer) {
            LOG_WARNING("EditorWorkspaces: the file cannot be read; only the engine's workspaces are offered");
            return catalog;
        }
        EditorWorkspacesFile file;
        file.Deserialize(*deserializer);
        deserializer->FinishLoad();
        LogDeserializeErrors(name.ToStringView(), *deserializer);
        for (const EditorWorkspaceEntry& entry : file.workspaces) {
            catalog.Add(entry);
        }
        return catalog;
    }

}  // namespace BECore
