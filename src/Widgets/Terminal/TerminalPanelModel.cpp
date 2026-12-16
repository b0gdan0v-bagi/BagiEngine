#include "TerminalPanelModel.h"

#include <Generated/TerminalPanelModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Terminal/PtyProcess.h>

namespace BECore {

    namespace {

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
    }

    bool TerminalPanelModel::RunCommand(StringView id, StringView /*argument*/) {
        const PoolString restart = EditorCommandIds::kTerminalRestart;
        if (id == restart.ToStringView()) {
            Restart();
            return true;
        }
        return false;
    }

    void TerminalPanelModel::Restart() {
        const Optional<TerminalTabId> active = _tabs.GetActive();
        if (!_view.supported || !active) {
            return;
        }
        _tabs.Restart(*active);
        _shownTab.reset();
        SyncState();
        _slots.RequestFocus();
    }

    void TerminalPanelModel::SyncState() {
        const Optional<TerminalTabId> active = _tabs.GetActive();
        TerminalSession* const session = _tabs.GetActiveSession();
        if (session != _slots.GetSession()) {
            _slots.SetSession(session);
            _slots.RequestFocus();
        }
        const TerminalTabView* const tab = active ? _tabs.FindView(*active) : nullptr;
        const TerminalSessionPhase phase = tab != nullptr ? tab->phase : TerminalSessionPhase::NotStarted;
        const int exitCode = tab != nullptr ? tab->exitCode : 0;
        const bool mcpOff = tab != nullptr && tab->mcpOff;
        if (active == _shownTab && phase == _shownPhase && exitCode == _shownExitCode && mcpOff == _shownMcpOff) {
            return;
        }
        _shownTab = active;
        _shownPhase = phase;
        _shownExitCode = exitCode;
        _shownMcpOff = mcpOff;
        _view.mcpOff = mcpOff;
        _view.exited = phase == TerminalSessionPhase::Exited;
        _view.failed = phase == TerminalSessionPhase::Failed;
        _view.canRestart = _view.exited || _view.failed || _view.mcpOff;
        if (_view.exited) {
            _view.statusText = ExitText(exitCode);
        } else if (_view.failed) {
            _view.statusText = Format("The program did not start: {}", tab->message);
        } else {
            _view.statusText.clear();
        }
    }

}  // namespace BECore
