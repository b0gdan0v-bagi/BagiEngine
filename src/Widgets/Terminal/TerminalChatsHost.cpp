#include "TerminalChatsHost.h"

namespace BECore {

    TerminalChatsHost::TerminalChatsHost() {
        Subscribe<RenderEvents::NewFrameEvent, &TerminalChatsHost::OnNewFrame>(this);
    }

    void TerminalChatsHost::Open(Path settingsFile) {
        if (_opened) {
            return;
        }
        _opened = true;
        const TerminalSettings settings = _store.Open(std::move(settingsFile));
        _launcher = settings.launcher;
        _chats.Restore(settings.chats, settings.nextChatId);
        // What was just read is what the file holds
        _savedVersion = _chats.GetVersion();
    }

    void TerminalChatsHost::Persist() {
        _savedVersion = _chats.GetVersion();
        if (const auto written = _store.Write(_chats.Snapshot(), _pickedLauncher); written) {
            _pickedLauncher.reset();
        } else {
            LOG_WARNING("Terminal: the chats were not remembered: {}", written.error());
        }
    }

    void TerminalChatsHost::Update() {
        _chats.Update();
        if (_chats.GetVersion() != _savedVersion) {
            Persist();
        }
    }

    void TerminalChatsHost::OnNewFrame(const RenderEvents::NewFrameEvent& /*event*/) {
        if (!_shown) {
            Update();
        }
    }

}  // namespace BECore
