#include "TerminalSession.h"

#include <BECore/Time/FrameWake.h>
#include <Widgets/Terminal/TerminalKeyMap.h>

namespace BECore {

    namespace {

        constexpr StringView kTermName = "TERM";
        constexpr StringView kTermValue = "xterm-256color";
        constexpr StringView kColorTermName = "COLORTERM";
        constexpr StringView kColorTermValue = "truecolor";

        bool Names(const Vector<Pair<String, String>>& environment, StringView name) {
            return std::any_of(environment.begin(), environment.end(), [&](const Pair<String, String>& entry) { return StringView(entry.first) == name; });
        }

    }  // namespace

    void TerminalSession::Start(TerminalSessionOptions options) {
        _pty.reset();
        _screen = MakeUnique<TerminalScreen>(options.rows, options.cols, options.scrollbackLines);
        _view = TerminalView();
        _scrollOffset = 0;
        _screen->SetOutputHandler([this](StringView bytes) {
            if (_pty != nullptr) {
                _pty->Write(bytes);
            }
        });

        PtyOptions pty;
        pty.arguments = std::move(options.arguments);
        pty.verbatimArguments = options.verbatimArguments;
        pty.workingDirectory = std::move(options.workingDirectory);
        pty.environment = std::move(options.environment);
        pty.removedVariablePrefixes = std::move(options.removedVariablePrefixes);
        if (!Names(pty.environment, kTermName)) {
            pty.environment.emplace_back(String(kTermName), String(kTermValue));
        }
        if (!Names(pty.environment, kColorTermName)) {
            pty.environment.emplace_back(String(kColorTermName), String(kColorTermValue));
        }
        pty.rows = options.rows;
        pty.cols = options.cols;
        pty.killGraceMs = options.killGraceMs;
        pty.onActivity = std::move(options.onActivity);

        auto started = PtyProcess::Start(std::move(pty));
        if (!started) {
            _state = {TerminalSessionPhase::Failed, 0, std::move(started.error())};
        } else {
            _pty = std::move(*started);
            _state = {TerminalSessionPhase::Running, 0, {}};
        }
        _view.Update(*_screen, _scrollOffset);
    }

    void TerminalSession::Update() {
        if (_screen == nullptr) {
            return;
        }
        if (_pty != nullptr) {
            _pty->Drain([this](StringView bytes) { _screen->Write(bytes); }, kTerminalFrameOutputBytes);
            if (const Optional<int> code = _pty->GetExitCode()) {
                _state = {TerminalSessionPhase::Exited, *code, {}};
                _pty.reset();
            } else if (_pty->GetBufferedOutputBytes() > 0) {
                // A flood left more than this frame took; the thread has nothing new to say about it
                WakeMainLoop();
            }
        }
        _view.Update(*_screen, _scrollOffset);
        _scrollOffset = _view.GetScrollOffset();
    }

    UniquePtr<PtyProcess> TerminalSession::HangUp() {
        if (_pty == nullptr) {
            return {};
        }
        _pty->Terminate();
        _state = {};
        return std::move(_pty);
    }

    void TerminalSession::Resize(uint16_t rows, uint16_t cols) {
        if (_screen == nullptr || rows == 0 || cols == 0 || (rows == _screen->GetRows() && cols == _screen->GetCols())) {
            return;
        }
        _screen->Resize(rows, cols);
        if (_pty != nullptr) {
            _pty->Resize(rows, cols);
        }
    }

    void TerminalSession::SendText(StringView utf8, uint8_t modifiers) {
        if (_pty == nullptr) {
            return;
        }
        _scrollOffset = 0;
        // A stroke is one ASCII character, with a modifier or a control one (ESC of Ctrl + `[`); anything else is typed text
        if (utf8.size() == 1 && (modifiers != 0 || utf8.front() < ' ')) {
            TerminalKeyStroke stroke;
            stroke.isText = true;
            stroke.text = utf8.front();
            stroke.modifiers = modifiers;
            if (SendForConsole(stroke)) {
                return;
            }
        }
        _screen->SendText(utf8, modifiers);
    }

    void TerminalSession::SendKey(TerminalKey key, uint8_t modifiers) {
        if (_pty == nullptr) {
            return;
        }
        _scrollOffset = 0;
        TerminalKeyStroke stroke;
        stroke.key = key;
        stroke.modifiers = modifiers;
        if (!SendForConsole(stroke)) {
            _screen->SendKey(key, modifiers);
        }
    }

    bool TerminalSession::SendForConsole(const TerminalKeyStroke& stroke) {
        const auto bytes = EncodeTerminalStroke(stroke, kTerminalInputPlatform, _screen->IsBracketedPaste());
        if (bytes) {
            _pty->Write(StringView(bytes->data(), bytes->size()));
        }
        return bytes.has_value();
    }

    void TerminalSession::Paste(StringView text) {
        if (_pty == nullptr) {
            return;
        }
        _scrollOffset = 0;
        _screen->Paste(text);
    }

    TerminalMouseMode TerminalSession::GetMouseMode() const {
        return _pty != nullptr ? _screen->GetMouseMode() : TerminalMouseMode::Off;
    }

    bool TerminalSession::SendMouseMove(uint16_t row, uint16_t col, uint8_t modifiers) {
        return _pty != nullptr && _screen->SendMouseMove(row, col, modifiers);
    }

    bool TerminalSession::SendMouseButton(uint16_t row, uint16_t col, TerminalMouseButton button, bool pressed, uint8_t modifiers) {
        return _pty != nullptr && _screen->SendMouseButton(row, col, button, pressed, modifiers);
    }

    void TerminalSession::Scroll(int32_t lines) {
        if (_screen == nullptr) {
            return;
        }
        const int64_t wanted = static_cast<int64_t>(_scrollOffset) + lines;
        _scrollOffset = static_cast<uint32_t>(std::clamp<int64_t>(wanted, 0, _screen->GetScrollbackCount()));
    }

}  // namespace BECore
