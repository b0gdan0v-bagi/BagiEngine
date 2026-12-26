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
        _settingsFile = std::move(settingsFile);
        _settings = LoadTerminalSettings(_settingsFile);
        _chats.Restore(_settings.chats, _settings.nextChatId);
        // What was just read is what the file holds
        _savedVersion = _chats.GetVersion();
    }

    void TerminalChatsHost::Persist() {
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
