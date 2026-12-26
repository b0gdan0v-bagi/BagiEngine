#include "AgentAttachment.h"

#include <BECore/Text/Utf8.h>

namespace BECore {

    namespace {

        constexpr char32_t kFirstPrintable = 0x20;
        constexpr char32_t kFirstControlAfterAscii = 0x7F;  // DEL, then the C1 controls
        constexpr char32_t kLastC1Control = 0x9F;
        constexpr char32_t kLineSeparator = 0x2028;
        constexpr char32_t kParagraphSeparator = 0x2029;
        constexpr char kCarriageReturn = '\r';
        constexpr char kEscape = '\x1b';
        constexpr char kInterrupt = 'c';  // with Ctrl
        // With Ctrl: kill to the start of the line, the word behind, to the end of the line
        constexpr StringView kKillChords = "uwk";

        bool IsControl(char32_t c) {
            return c < kFirstPrintable || (c >= kFirstControlAfterAscii && c <= kLastC1Control) || c == kLineSeparator || c == kParagraphSeparator;
        }

        void CleanInto(String& out, StringView path) {
            out.clear();
            for (size_t pos = 0; pos < path.size();) {
                const char32_t c = Utf8::DecodeNext(path, pos);
                Utf8::Append(out, IsControl(c) ? U' ' : c);
            }
        }

    }  // namespace

    void AgentAttachment::ChooseNode(StringView path) {
        if (path.empty()) {
            _nodePath.clear();
            return;
        }
        CleanInto(_scratch, path);
        if (_scratch != _nodePath) {
            _nodePath = _scratch;
            _current = &_nodePath;
        }
    }

    void AgentAttachment::MoveNode(StringView path) {
        CleanInto(_nodePath, path);
    }

    void AgentAttachment::ChooseFile(StringView path) {
        if (path.empty()) {
            _filePath.clear();
            return;
        }
        CleanInto(_scratch, path);
        if (_scratch != _filePath) {
            _filePath = _scratch;
            _current = &_filePath;
        }
    }

    void AgentAttachment::NoteTyped(StringView utf8) {
        for (size_t pos = 0; pos < utf8.size();) {
            const char32_t c = Utf8::DecodeNext(utf8, pos);
            _last = c;
            if (c == U' ' || IsControl(c)) {
                _wordStart = true;
                _completing = false;
                _lineStart = _lineStart || c == U'\n' || c == U'\r';
                continue;
            }
            _command = _command || (_lineStart && (c == U'/' || c == U'!' || c == U'#'));
            _completing = _wordStart ? c == U'@' : _completing;
            _lineStart = false;
            _wordStart = false;
            ++_typed;
        }
    }

    StringView AgentAttachment::NoteStroke(const TerminalKeyStroke& stroke) {
        if (stroke.isText) {
            // The chords a terminal turns into the bytes of Enter, Esc and the interrupt
            const bool ctrl = (stroke.modifiers & kTerminalModCtrl) != 0;
            if ((ctrl && stroke.text == kInterrupt) || stroke.text == kCarriageReturn || stroke.text == kEscape) {
                Forget();
            } else if (ctrl && kKillChords.find(stroke.text) != StringView::npos) {
                NoteLineEdit();
            }
            return {};
        }
        if (stroke.key == TerminalKey::Escape) {
            Forget();
        } else if (stroke.key == TerminalKey::Backspace) {
            if ((stroke.modifiers & (kTerminalModCtrl | kTerminalModAlt)) != 0) {
                NoteLineEdit();  // a whole word
            } else if (_typed <= 1 && !_partial) {
                Forget();
            } else {
                _typed -= _typed > 0 ? 1 : 0;
                _lineStart = _lineStart || _typed == 0;
                _last = 0;
            }
        } else if (stroke.key == TerminalKey::Enter && stroke.modifiers == 0) {
            return TakeMention();
        }
        return {};
    }

    StringView AgentAttachment::TakeMention() {
        if (_last == U'\\' || _completing) {
            // This Enter makes a new line or takes a completion: the message is not sent yet
            _last = 0;
            _completing = false;
            _lineStart = true;
            _wordStart = true;
            return {};
        }
        const bool send = _typed >= kAttachmentMinTyped && !_command && !GetPath().empty();
        Forget();
        if (!send) {
            return {};
        }
        // A space, so the path does not join the last word of the message
        _mention = " ";
        const StringView path = GetPath();
        _mention.append(path.data(), path.size());
        return _mention;
    }

    void AgentAttachment::NoteLineEdit() {
        _typed = 0;
        _last = 0;
        _lineStart = true;
        _wordStart = true;
        _completing = false;
        _partial = true;
    }

    void AgentAttachment::Forget() {
        _typed = 0;
        _last = 0;
        _command = false;
        _lineStart = true;
        _wordStart = true;
        _completing = false;
        _partial = false;
    }

}  // namespace BECore
