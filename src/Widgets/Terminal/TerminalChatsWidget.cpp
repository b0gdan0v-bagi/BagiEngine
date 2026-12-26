#include "TerminalChatsWidget.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <Generated/TerminalChatsWidget.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Terminal/PtyProcess.h>
#include <Widgets/Todo/TodoEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kAssetName = "TerminalChatPanel";
        constexpr StringView kNotSupportedText = "The terminal is not available on this platform";
        constexpr StringView kNoEntryIdText = "No entry to start an agent on";

        bool IsKnownCommand(StringView name) {
            return FindEditorCommand(name) != nullptr;
        }

        /// A chat that was just asked for is to be seen
        void ShowColumn() {
            if (IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get()) {
                host->ShowChatColumn();
            }
        }

    }  // namespace

    bool TerminalChatsWidget::Initialize(IDeserializer& /*deserializer*/) {
        Subscribe<TerminalChatRequestEvent, &TerminalChatsWidget::OnChatRequest>(this);
        Subscribe<TodoStartAgentRequestEvent, &TerminalChatsWidget::OnStartAgentRequest>(this);
        Subscribe<AssetSelectedEvent, &TerminalChatsWidget::OnAssetSelected>(this);
        Subscribe<SceneNodeSelectedEvent, &TerminalChatsWidget::OnNodeSelected>(this);
        Subscribe<ConfigEvents::ConfigChangedEvent, &TerminalChatsWidget::OnConfigChanged>(this);
        Subscribe<ConfigEvents::ConfigReloadFailedEvent, &TerminalChatsWidget::OnReloadFailed>(this);
        _active = PtyProcess::IsAvailable() && GetEditorHost() == EditorHostKind::Desktop;
        if (!_active) {
            return true;
        }
        _sourceHandle = EditorChatWindows::GetInstance().RegisterSource();
        if (!_settingsFileSet) {
            const Path folder = EditorUserDirectory();
            _settingsFile = folder.Empty() ? Path() : folder / kTerminalSettingsFile;
        }
        LoadAsset();
        _settings = LoadTerminalSettings(_settingsFile);
        _chats.Restore(_settings.chats, _settings.nextChatId);
        for (size_t i = 0; i < _chats.GetCount(); ++i) {
            AddWindow(_chats.GetView(i).id, false);
        }
        // What was just read is what the file holds
        _savedVersion = _chats.GetVersion();
        return true;
    }

    void TerminalChatsWidget::SetSettingsFile(Path file) {
        _settingsFile = std::move(file);
        _settingsFileSet = true;
    }

    void TerminalChatsWidget::SetConfigManager(const ConfigManager& configs) {
        _configs = &configs;
    }

    TerminalChatWindow* TerminalChatsWidget::FindWindow(TerminalChatId id) {
        for (const UniquePtr<TerminalChatWindow>& window : _windows) {
            if (window->GetModel().GetChatId() == id) {
                return window.get();
            }
        }
        return nullptr;
    }

    void TerminalChatsWidget::LoadAsset() {
        const FunctionRef<bool(StringView)> knownCommand(IsKnownCommand);
        const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
        const FunctionRef<bool(StringView)> knownCategory(IsKnownPanelCategory);
        PanelValidationContext context;
        context.isKnownCommand = knownCommand;
        context.isKnownModel = knownModel;
        context.isKnownCategory = knownCategory;
        _asset.Load(_configs != nullptr ? *_configs : CoreManager::GetConfigManager(), kAssetName, context);
    }

    void TerminalChatsWidget::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        if (event.name.ToStringView() == kAssetName) {
            _reloadPending = true;
            _failurePending = false;
        }
    }

    void TerminalChatsWidget::OnReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event) {
        if (event.name.ToStringView() != kAssetName) {
            return;
        }
        if (_reloadPending) {
            _pendingFailure = event.reason;
            _failurePending = true;
        } else {
            _asset.ApplyReloadFailure(event.reason);
        }
    }

    // The reload waits for `Update`, as `AssetPanelWidget`'s does: the event may come from inside a window's own command
    void TerminalChatsWidget::ApplyPendingReload() {
        if (!_reloadPending) {
            return;
        }
        _reloadPending = false;
        LoadAsset();
        if (_failurePending) {
            _failurePending = false;
            _asset.ApplyReloadFailure(_pendingFailure);
        }
    }

    TerminalChatWindow& TerminalChatsWidget::AddWindow(TerminalChatId id, bool begin) {
        _windows.push_back(MakeUnique<TerminalChatWindow>(_chats, id, _asset, begin));
        TerminalChatWindow& window = *_windows.back();
        if (!_lastAsset.empty()) {
            window.GetModel().SetSelectedAsset(_lastAsset);
        }
        if (_assetChosenLast) {
            window.GetModel().PreferSelectedAsset();
        }
        return window;
    }

    void TerminalChatsWidget::OnAssetSelected(const AssetSelectedEvent& event) {
        _lastAsset = String(event.path.ToStringView());
        _assetChosenLast = !_lastAsset.empty();
        for (const UniquePtr<TerminalChatWindow>& window : _windows) {
            window->GetModel().SetSelectedAsset(_lastAsset);
        }
    }

    void TerminalChatsWidget::OnNodeSelected(const SceneNodeSelectedEvent& event) {
        _assetChosenLast = _assetChosenLast && event.node == nullptr;
    }

    void TerminalChatsWidget::OnChatRequest(const TerminalChatRequestEvent& event) {
        if (!_active) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNotSupportedText);
            return;
        }
        const std::expected<TerminalChatId, String> added = _chats.Add(event.kind);
        if (!added) {
            EditorToastEvent::Emit(ToastLevel::Warning, added.error());
            return;
        }
        _settings.launcher = event.kind;
        AddWindow(*added, true);
        ShowColumn();
        Persist();
    }

    // Answers with no panel open. The id is pasted into the program once its screen is quiet and no Enter is pressed: the person reads it there and submits it
    void TerminalChatsWidget::OnStartAgentRequest(const TodoStartAgentRequestEvent& event) {
        if (!_active) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNotSupportedText);
            return;
        }
        if (event.entryId.empty()) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNoEntryIdText);
            return;
        }
        const std::expected<TerminalChatId, String> added = _chats.Add(_settings.launcher);
        if (!added) {
            EditorToastEvent::Emit(ToastLevel::Warning, added.error());
            return;
        }
        AddWindow(*added, true).GetModel().PasteWhenQuiet(event.entryId);
        ShowColumn();
        Persist();
    }

    void TerminalChatsWidget::EraseClosedWindows() {
        for (size_t i = _windows.size(); i-- > 0;) {
            if (_windows[i]->IsClosed()) {
                _windows.erase(_windows.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
    }

    void TerminalChatsWidget::Persist() {
        _savedVersion = _chats.GetVersion();
        if (_settingsFile.Empty()) {
            return;
        }
        const TerminalChatsSnapshot snapshot = _chats.Snapshot();
        _settings.chats = snapshot.chats;
        _settings.nextChatId = snapshot.nextChatId;
        if (const auto written = WriteTerminalSettings(_settingsFile, _settings); !written) {
            LOG_WARNING("Terminal: the chats were not remembered: {}", written.error());
        }
    }

    void TerminalChatsWidget::Update() {
        ApplyPendingReload();
        if (!_active) {
            return;
        }
        _chats.Update();
        // Not inside a draw: a window's chat may have closed in the update above, and its session with it
        EraseClosedWindows();
        if (_chats.GetVersion() != _savedVersion) {
            Persist();
        }
        for (const UniquePtr<TerminalChatWindow>& window : _windows) {
            window->Update();
        }
        const IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
        if (host != nullptr && !host->IsChatColumnShown()) {
            return;
        }
        ImGuiID dock = 0;
        for (const UniquePtr<TerminalChatWindow>& window : _windows) {
            window->Draw(dock);
            dock = window->GetDockId();
        }
    }

}  // namespace BECore
