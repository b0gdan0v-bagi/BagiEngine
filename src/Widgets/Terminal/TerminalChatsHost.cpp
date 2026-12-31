#include "TerminalChatsHost.h"

#include <Widgets/McpConnect/EditorAgents.h>

namespace BECore {

    TerminalChatsHost::TerminalChatsHost() {
        Subscribe<RenderEvents::NewFrameEvent, &TerminalChatsHost::OnNewFrame>(this);
    }

    TerminalChatsHost::~TerminalChatsHost() {
        if (!_retry.IsPending()) {
            return;
        }
        Persist();
        if (_retry.IsPending()) {
            LOG_WARNING("Terminal: what changed in the chats of this run is lost");
        }
    }

    void TerminalChatsHost::Open(Path settingsFile, UserFileRetry::Clock::time_point now) {
        if (_opened) {
            return;
        }
        _opened = true;
        // Beside the settings, so a host with no settings file never reads the person's folder
        _chats.SetAgentsFile(settingsFile.Empty() ? Path() : settingsFile.Parent() / kEditorAgentsFileName);
        const TerminalSettings settings = _store.Open(std::move(settingsFile));
        _launcher = settings.launcher;
        _chats.Restore(settings.chats, settings.nextChatId);
        // What was just read is what the file holds
        _savedVersion = _chats.GetVersion();
        // Told and tried again like a refused write: the person sees no chats and is to know why
        if (settings.unread) {
            _retry.Fail(kTerminalSettingsFile, now);
        }
    }

    void TerminalChatsHost::Persist(UserFileRetry::Clock::time_point now, uint32_t lockWaitMs) {
        _savedVersion = _chats.GetVersion();
        if (const auto written = _store.Write(_chats.Snapshot(), _pickedLauncher, lockWaitMs); written) {
            _pickedLauncher.reset();
            _retry.Succeed();
        } else {
            if (!_retry.IsPending()) {
                LOG_WARNING("Terminal: the chats are not remembered now: {}", written.error());
            }
            _retry.Fail(kTerminalSettingsFile, now);
        }
    }

    void TerminalChatsHost::Update(UserFileRetry::Clock::time_point now) {
        _chats.Update();
        if (_chats.GetVersion() != _savedVersion || _retry.IsDue(now)) {
            // While a try is pending the next one comes by itself, so no frame waits for the file
            Persist(now, _retry.IsPending() ? kEditorFileLockRetryWaitMs : kEditorFileLockWaitMs);
        }
        _retry.Update();
    }

    void TerminalChatsHost::OnNewFrame(const RenderEvents::NewFrameEvent& /*event*/) {
        if (!_shown) {
            Update();
        }
    }

}  // namespace BECore
