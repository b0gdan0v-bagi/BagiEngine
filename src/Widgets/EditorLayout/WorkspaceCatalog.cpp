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

    }  // namespace

    Span<const WorkspacePanel> GetWorkspacePanels() {
        using namespace EditorPanelIds;
        static const Array<WorkspacePanel, 19> panels = {{
            {kViewport, "Viewport"},
            {kSceneEditor, "Scene Editor"},
            {kConfigEditor, "Config Editor###ConfigEditor"},
            {kSpriteLibrary, "Sprite Library###SpriteLibrary"},
            {kAssetBrowser, "Asset Browser###AssetBrowser"},
            {kConsole, kConsoleWindow},
            {kProfiler, "Profiler###Profiler"},
            {kPoolStrings, "Pool Strings###PoolStrings"},
            {kGenerate, "Generate###Generate"},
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

    const ReadyWorkspace& GetReadyWorkspace(EditorWorkspace workspace) {
        using namespace EditorPanelIds;
        using Slot = WorkspaceSlot;
        static const Array<WorkspaceDock, 4> scene = {{
            {kSceneEditor, Slot::Left},
            {kConfigEditor, Slot::LeftBottom},
            {kViewport, Slot::Center},
            {kSpriteLibrary, Slot::Right},
        }};
        static const Array<WorkspaceDock, 5> ui = {{
            {kSceneEditor, Slot::Left},
            {kViewport, Slot::Center},
            {kAssetBrowser, Slot::CenterBottom},
            {kSpriteLibrary, Slot::Right},
            {kConfigEditor, Slot::RightBottom},
        }};
        static const Array<WorkspaceDock, 4> animation = {{
            {kSceneEditor, Slot::Left},
            {kViewport, Slot::Center},
            {kAssetBrowser, Slot::CenterBottom},
            {kSpriteLibrary, Slot::Right},
        }};
        static const Array<WorkspaceDock, 4> profiling = {{
            {kSceneEditor, Slot::Left},
            {kViewport, Slot::Center},
            {kConsole, Slot::CenterBottom},
            {kProfiler, Slot::Right},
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
            {kDockSideWidth, kDockLeftWidth, 0.0f, kDockBottomHeight, kDockRightBottomHeight, {ui.data(), ui.size()}},
            {kDockSideWidth, kDockLeftWidth, 0.0f, kDockBottomHeight, 0.0f, {animation.data(), animation.size()}},
            {kWideSideWidth, kLeftWidthBesideWide, 0.0f, kDockBottomHeight, 0.0f, {profiling.data(), profiling.size()}},
            {0.0f, kAgentsLeftWidth, 0.0f, 0.0f, 0.0f, {agents.data(), agents.size()}},
            {0.0f, kChatLeftWidth, 0.0f, 0.0f, 0.0f, {chat.data(), chat.size()}, Slot::Left},
        }};
        return ready[static_cast<size_t>(workspace)];
    }

    WorkspaceState MakeReadyState(EditorWorkspace workspace) {
        WorkspaceState state;
        for (const WorkspacePanel& panel : GetWorkspacePanels()) {
            state.open[panel.id] = false;
        }
        for (const WorkspaceDock& dock : GetReadyWorkspace(workspace).docks) {
            state.open[dock.panel] = true;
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
        declared.sizes.rightWidth = ClampShare(entry.rightWidth, name, "rightWidth");
        declared.sizes.leftWidth = ClampShare(entry.leftWidth, name, "leftWidth");
        declared.sizes.leftBottomHeight = ClampShare(entry.leftBottomHeight, name, "leftBottomHeight");
        declared.sizes.centerBottomHeight = ClampShare(entry.centerBottomHeight, name, "centerBottomHeight");
        declared.sizes.rightBottomHeight = ClampShare(entry.rightBottomHeight, name, "rightBottomHeight");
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
            declared.docks.push_back(WorkspaceDock{panel.panel, *slot});
            if (!IsEnginePanel(panel.panel) && eastl::find(_namedPanels.begin(), _namedPanels.end(), panel.panel) == _namedPanels.end()) {
                _namedPanels.push_back(panel.panel);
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
        ReadyWorkspace ready = declared.sizes;
        ready.docks = {declared.docks.data(), declared.docks.size()};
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
            state.open[dock.panel] = true;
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
