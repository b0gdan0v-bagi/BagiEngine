#include "TerminalPanelModel.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <Generated/TerminalPanelModel.gen.hpp>
#include <Widgets/Console/ConsolePanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Terminal/PtyProcess.h>
#include <Widgets/Terminal/TerminalRevert.h>

namespace BECore {

    namespace {

        constexpr StringView kNoClientText = "This tab has no MCP client (the editor's MCP server was off when it started), so it made no calls";
        constexpr StringView kNothingToRevertText = "Nothing to revert now: the newest step of the open scene's history is not this tab's agent's (use Undo or the History panel)";

        String ExitText(int code) {
            if (code < 0) {
                return Format("The program was ended by signal {}", -code);
            }
            return Format("The program exited with code {}", code);
        }

    }  // namespace

    void TerminalPanelModel::Initialize() {
        _view.supported = PtyProcess::IsAvailable();
        if (!_settingsFileSet) {
            const Path folder = EditorUserDirectory();
            _settingsFile = folder.Empty() ? Path() : folder / kTerminalSettingsFile;
        }
        _settings = LoadTerminalSettings(_settingsFile);
        _tabs.SetLauncherChoice(_settings.launcher);
        _tabsSlot.Register();
        _slots.Register();
    }

    TypedRef TerminalPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void TerminalPanelModel::SetEnvironmentSource(EnvironmentSource source) {
        _tabs.SetEnvironmentSource(std::move(source));
    }

    void TerminalPanelModel::SetProgram(Vector<String> arguments) {
        _tabs.SetProgram(std::move(arguments));
    }

    void TerminalPanelModel::SetRevokeSink(RevokeSink sink) {
        _tabs.SetRevokeSink(std::move(sink));
    }

    void TerminalPanelModel::SetSettingsFile(Path file) {
        _settingsFile = std::move(file);
        _settingsFileSet = true;
    }

    const TerminalSession& TerminalPanelModel::GetSession() const {
        const TerminalSession* const active = _slots.GetSession();
        return active != nullptr ? *active : _idleSession;
    }

    void TerminalPanelModel::OnOpenChanged(bool open) {
        if (!open) {
            return;
        }
        if (_view.supported && _tabs.GetCount() == 0) {
            // The Shell, whatever `terminal.json` remembers: an agent must not start (and bill) because a panel was opened
            if (const auto added = _tabs.Add(TerminalLauncherKind::Shell); !added) {
                LOG_WARNING("Terminal: no first tab: {}", added.error());
            }
        }
        SyncState();
        _slots.RequestFocus();
    }

    void TerminalPanelModel::Update() {
        _tabs.Update();
        SyncState();
        PersistChoice();
    }

    bool TerminalPanelModel::RunCommand(StringView id, StringView /*argument*/) {
        const PoolString restart = EditorCommandIds::kTerminalRestart;
        const PoolString newTab = EditorCommandIds::kTerminalNewTab;
        const PoolString closeTab = EditorCommandIds::kTerminalCloseTab;
        const PoolString closeConfirm = EditorCommandIds::kTerminalCloseConfirm;
        const PoolString closeCancel = EditorCommandIds::kTerminalCloseCancel;
        const PoolString renameApply = EditorCommandIds::kTerminalRenameApply;
        const PoolString renameCancel = EditorCommandIds::kTerminalRenameCancel;
        const PoolString showCalls = EditorCommandIds::kTerminalShowCalls;
        const PoolString revertTab = EditorCommandIds::kTerminalRevertTab;
        if (id == restart.ToStringView()) {
            Restart();
        } else if (id == newTab.ToStringView()) {
            AddTab();
        } else if (id == closeTab.ToStringView()) {
            if (const Optional<TerminalTabId> active = _tabs.GetActive()) {
                _tabs.RequestClose(*active);
            }
        } else if (id == closeConfirm.ToStringView()) {
            _tabs.ConfirmClose();
            // The closed tab's session is gone: the slot must not draw it again before the next `Update`
            SyncState();
        } else if (id == closeCancel.ToStringView()) {
            _tabs.CancelClose();
        } else if (id == renameApply.ToStringView()) {
            if (const Optional<TerminalTabId> renaming = _tabs.GetRenaming()) {
                _tabs.Rename(*renaming, _view.renameText);
            }
            _tabs.EndRename();
        } else if (id == renameCancel.ToStringView()) {
            _tabs.EndRename();
        } else if (id == showCalls.ToStringView()) {
            ShowCalls();
        } else if (id == revertTab.ToStringView()) {
            RevertTab();
        } else {
            return false;
        }
        return true;
    }

    void TerminalPanelModel::Restart() {
        const Optional<TerminalTabId> active = _tabs.GetActive();
        if (!_view.supported || !active) {
            return;
        }
        _tabs.Restart(*active);
        SyncState();
        _slots.RequestFocus();
    }

    void TerminalPanelModel::ShowCalls() {
        if (_view.clientText.empty()) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNoClientText);
            return;
        }
        ShowConsoleOnClient(_view.clientText);
        _tabsSlot.RequestConsoleFocus();
    }

    void TerminalPanelModel::RevertTab() {
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const size_t count = FindRevertableSteps(history, scene, _view.clientText);
        if (count == 0 || !RevertClientSteps(history, *scene, count)) {
            EditorToastEvent::Emit(ToastLevel::Warning, kNothingToRevertText);
            return;
        }
        EditorToastEvent::Emit(ToastLevel::Info, Format("Reverted what {} did: {} step(s)", _view.clientText, count));
    }

    void TerminalPanelModel::AddTab() {
        if (!_view.supported) {
            return;
        }
        if (const auto added = _tabs.Add(_tabs.GetLauncherChoice()); !added) {
            EditorToastEvent::Emit(ToastLevel::Warning, added.error());
        }
    }

    void TerminalPanelModel::SyncState() {
        const Optional<TerminalTabId> active = _tabs.GetActive();
        TerminalSession* const session = _tabs.GetActiveSession();
        if (session != _slots.GetSession()) {
            _slots.SetSession(session);
            _slots.RequestFocus();
        }
        _view.hasTabs = _tabs.GetCount() > 0;
        _view.showEmpty = _view.supported && !_view.hasTabs;
        SyncFlows();

        const TerminalTabView* const tab = active ? _tabs.FindView(*active) : nullptr;
        SyncClient(tab);
        const TerminalSessionPhase phase = tab != nullptr ? tab->phase : TerminalSessionPhase::NotStarted;
        const int exitCode = tab != nullptr ? tab->exitCode : 0;
        const bool mcpOff = tab != nullptr && tab->mcpOff;
        const bool sameMessage = tab == nullptr ? _shownMessage.empty() : tab->message == _shownMessage;
        if (active == _shownTab && phase == _shownPhase && exitCode == _shownExitCode && mcpOff == _shownMcpOff && sameMessage) {
            return;
        }
        _shownTab = active;
        _shownPhase = phase;
        _shownExitCode = exitCode;
        _shownMcpOff = mcpOff;
        _shownMessage = tab != nullptr ? tab->message : String();
        _view.mcpOff = mcpOff;
        _view.exited = phase == TerminalSessionPhase::Exited;
        _view.failed = phase == TerminalSessionPhase::Failed;
        _view.canRestart = _view.exited || _view.failed || _view.mcpOff;
        if (_view.exited) {
            _view.statusText = ExitText(exitCode);
        } else if (_view.failed) {
            _view.statusText = Format("The program did not start: {}", _shownMessage);
        } else {
            _view.statusText.clear();
        }
    }

    void TerminalPanelModel::SyncClient(const TerminalTabView* tab) {
        // A name is compared every frame and copied only when it differs, so a steady frame allocates nothing
        const StringView client = tab != nullptr ? StringView(tab->clientName) : StringView();
        if (_view.clientText != client) {
            _view.clientText = String(client);
            _view.hasClient = !client.empty();
        }
        // The rule reads the newest steps by reference and allocates nothing, so it is asked each frame: the history's position, an open group, a scene
        // switch and a person's step on top each change the answer, and none of them has a signal of its own
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr;
        _view.canRevert = FindRevertableSteps(CoreManager::GetSceneEditHistory(), scene, client) > 0;
    }

    void TerminalPanelModel::SyncFlows() {
        const Optional<TerminalTabId> pending = _tabs.GetPendingClose();
        if (pending != _shownPendingClose) {
            _shownPendingClose = pending;
            _view.confirmClose = pending.has_value();
            const TerminalTabView* const tab = pending ? _tabs.FindView(*pending) : nullptr;
            _view.confirmText = tab != nullptr ? Format("The program of \"{}\" is still running. Close the tab and end it?", tab->title) : String();
        }
        const Optional<TerminalTabId> renaming = _tabs.GetRenaming();
        if (renaming != _shownRenaming) {
            _shownRenaming = renaming;
            _view.renaming = renaming.has_value();
            const TerminalTabView* const tab = renaming ? _tabs.FindView(*renaming) : nullptr;
            _view.renameText = tab != nullptr ? tab->title : String();
        }
    }

    void TerminalPanelModel::PersistChoice() {
        if (_tabs.GetLauncherChoice() == _settings.launcher) {
            return;
        }
        _settings.launcher = _tabs.GetLauncherChoice();
        if (const auto written = WriteTerminalSettings(_settingsFile, _settings); !written) {
            LOG_WARNING("Terminal: the last choice was not remembered: {}", written.error());
        }
    }

}  // namespace BECore
