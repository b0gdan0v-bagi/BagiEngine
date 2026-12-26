#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/IWidget.h>
#include <BECore/Widgets/PanelAssets/PanelAssetHolder.h>
#include <Events/ConfigEvents.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/Terminal/TerminalChatEvents.h>
#include <Widgets/Terminal/TerminalChatWindow.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <Widgets/Terminal/TerminalSettings.h>

namespace BECore {

    class ConfigManager;
    struct TodoStartAgentRequestEvent;

    /**
     * @brief The editor's chats: the list `TerminalChats`, a dock window per chat, and what brings a chat about (the "New chat" dialog, the Todo card's Start agent)
     *
     * `<widget type="TerminalChatsWidget"/>`; it registers no panel in `EditorPanelRegistry` (a chat window is not a workspace panel) but a source of chats in
     * `EditorChatWindows`, which gives the editor its chat column. A hidden column draws no window while the chats go on, and a chat that is made shows it. At `Initialize` it reads
     * `terminal.json` of the user folder and puts the chats of the last run back as windows that have not begun. It answers `TerminalChatRequestEvent` (a new
     * chat of that kind, remembered as the last choice; the window begins it at once when the MCP server listens) and `TodoStartAgentRequestEvent` (a chat of
     * the remembered kind; the entry's id is pasted into its program when the screen is quiet, no Enter). The windows are built in `Update`, as every panel's: `Draw` is empty.
     *
     * `terminal.json` is written when the list changes (add, close) and never at the destructor: a mode switch destroys the widget, which ends every program
     * and revokes every token, and the next one brings the same windows back. Inert (no windows, a toast for a request) where there are no pseudo-terminals
     * and in a browser editor.
     */
    class TerminalChatsWidget : public IWidget {
        BE_CLASS(TerminalChatsWidget)
    public:
        TerminalChatsWidget() = default;

        bool Initialize(IDeserializer& deserializer) override;
        void Update() override;
        void Draw() override {}

        /// Before `Initialize`: the file instead of `terminal.json` of the editor's user folder (a test); an empty path writes and reads none
        void SetSettingsFile(Path file);
        /// Before `Initialize`: the config manager the asset is read from instead of the one of `CoreManager` (a test)
        void SetConfigManager(const ConfigManager& configs);

        /// The list, for the seams of a test (`SetProgram`, `SetEnvironmentSource`, ...)
        [[nodiscard]] TerminalChats& GetChats() {
            return _chats;
        }

        [[nodiscard]] size_t GetWindowCount() const {
            return _windows.size();
        }

        /// Null for a chat that has no window
        [[nodiscard]] TerminalChatWindow* FindWindow(TerminalChatId id);

        [[nodiscard]] bool IsActive() const {
            return _active;
        }

    private:
        void OnChatRequest(const TerminalChatRequestEvent& event);
        void OnStartAgentRequest(const TodoStartAgentRequestEvent& event);
        void OnAssetSelected(const AssetSelectedEvent& event);
        void OnNodeSelected(const SceneNodeSelectedEvent& event);
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        void OnReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event);

        void LoadAsset();
        void ApplyPendingReload();
        /// A window for chat @p id; @p begin is a new chat (its window begins it at once when it can), not a restored one
        TerminalChatWindow& AddWindow(TerminalChatId id, bool begin);
        void EraseClosedWindows();
        /// Writes the list and the last choice; a failure is one warning, and the list counts as written so it is not tried every frame
        void Persist();

        const ConfigManager* _configs = nullptr;
        Path _settingsFile;
        bool _settingsFileSet = false;
        bool _active = false;
        bool _reloadPending = false;
        String _pendingFailure;
        bool _failurePending = false;
        String _lastAsset;
        /// `_lastAsset` was chosen after the node selected now: what a new window attaches
        bool _assetChosenLast = false;
        TerminalSettings _settings;
        EditorChatWindowHandle _sourceHandle;  // while active
        uint32_t _savedVersion = 0;
        PanelAssetHolder _asset;
        // The windows hold the list and the asset: they are destroyed first, then the list ends every program and revokes every token
        TerminalChats _chats;
        Vector<UniquePtr<TerminalChatWindow>> _windows;
    };

}  // namespace BECore
