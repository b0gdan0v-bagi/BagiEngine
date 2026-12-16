#include "PhonePanelTable.h"

#include <Widgets/EditorLayout/EditorPanelIds.h>

namespace BECore {

    namespace {

        // The panels that are floating assets have no id in EditorPanelIds: these are their asset ids
        constexpr auto kHistory = "History"_intern;
        constexpr auto kAttach = "Attach"_intern;
        constexpr auto kExport = "Export"_intern;
        constexpr auto kPhysics = "Physics"_intern;

        using Policy = PhonePolicy;

    }  // namespace

    Span<const PhonePanelRow> GetPhonePanelTable() {
        using namespace EditorPanelIds;
        static const Array<PhonePanelRow, 25> rows = {{
            {kViewport, "Viewport", "monitor", Policy::Shown},
            {kSceneEditor, "Scene Editor", "layers", Policy::Shown},
            {kConfigEditor, "Config Editor", "settings", Policy::Shown},
            {kAssetBrowser, "Asset Browser", "folder-open", Policy::Shown},
            {kConsole, "Console", "file-text", Policy::Shown},
            {kGamePanel, "Game", "gamepad-2", Policy::Shown},
            {kActivity, "Activity", "activity", Policy::Shown},
            {kAgentChat, "Chat", "send", Policy::Shown},
            {kHistory, "History", "rotate-ccw", Policy::Shown},
            {kAttach, "Attach", "plug", Policy::Shown},
            {kProfiler, "Profiler", "weight", Policy::Simplified},
            {kFieldHelp, "Field Help", "info", Policy::Simplified},
            {kGenerate, "Generate", "sparkles", Policy::Hidden},
            {kExport, "Export", "package", Policy::Hidden},
            {kFileChanges, "File changes", "file-diff", Policy::Hidden},
            {kPoolStrings, "Pool Strings", "type", Policy::Hidden},
            {kSpriteLibrary, "Sprite Library", "image", Policy::Hidden},
            {kStringTable, "String Table", "list", Policy::Hidden},
            {kThemeEditor, "Theme Editor", "sun", Policy::Hidden},
            {kParticleEditor, "Particle Editor", "shapes", Policy::Hidden},
            {kPhysics, "Physics", "magnet", Policy::Hidden},
            {kShaders, "Shaders", "file-text", Policy::Hidden},
            {kTerminal, "Terminal", "file-text", Policy::Hidden},
            {kMcpConnect, "MCP", "plug", Policy::Hidden},
            {kTodo, "Todo", "list-checks", Policy::Hidden},
        }};
        return {rows.data(), rows.size()};
    }

    const PhonePanelRow* FindPhonePanelRow(PoolString id) {
        for (const PhonePanelRow& row : GetPhonePanelTable()) {
            if (row.id == id) {
                return &row;
            }
        }
        return nullptr;
    }

    PhonePolicy GetPhonePolicy(PoolString id) {
        const PhonePanelRow* const row = FindPhonePanelRow(id);
        return row != nullptr ? row->policy : PhonePolicy::Shown;
    }

}  // namespace BECore
