#include "UITextEdit.h"

#include <BECore/Text/Utf8.h>

namespace BECore {

    namespace {

        constexpr char32_t kFirstPrintable = U' ';
        constexpr char32_t kFirstHighControl = 0x7F;  // DEL, then the C1 controls
        constexpr char32_t kLastHighControl = 0x9F;
        constexpr char32_t kLineSeparator = 0x2028;
        constexpr char32_t kParagraphSeparator = 0x2029;

        bool IsControlOrLineBreak(char32_t codePoint) {
            return codePoint < kFirstPrintable || (codePoint >= kFirstHighControl && codePoint <= kLastHighControl) || codePoint == kLineSeparator || codePoint == kParagraphSeparator;
        }

        struct Character {
            StringView bytes;
            char32_t codePoint = 0;
            bool printable = false;  ///< well formed, and neither a control nor a line break
        };

        Character NextCharacter(StringView text, size_t& pos) {
            const size_t start = pos;
            const char32_t codePoint = Utf8::DecodeNext(text, pos);
            // A malformed byte decodes to the replacement character too, but alone
            const bool malformed = codePoint == Utf8::kReplacement && pos - start == 1;
            return Character{text.substr(start, pos - start), codePoint, !malformed && !IsControlOrLineBreak(codePoint)};
        }

        /// The last code point boundary at or before @p offset
        size_t FloorBoundary(StringView text, size_t offset) {
            if (offset >= text.size()) {
                return text.size();
            }
            size_t boundary = 0;
            for (size_t pos = 0; pos <= offset;) {
                boundary = pos;
                (void)Utf8::DecodeNext(text, pos);
            }
            return boundary;
        }

        size_t PreviousBoundary(StringView text, size_t offset) {
            return offset == 0 ? 0 : FloorBoundary(text, offset - 1);
        }

        size_t NextBoundary(StringView text, size_t offset) {
            (void)Utf8::DecodeNext(text, offset);
            return offset;
        }

    }  // namespace

    void UITextEdit::SetFilter(UITextFilter filter, StringView allowed) {
        _filter = filter;
        _allowed.assign(allowed.data(), allowed.size());
    }

    void UITextEdit::SetText(StringView text) {
        if (GetText() == text) {
            return;
        }
        _text.assign(text.data(), text.size());
        _caret = FloorBoundary(_text, _caret);
        _anchor = FloorBoundary(_text, _anchor);
        ++_version;
    }

    bool UITextEdit::Accepts(char32_t codePoint) const {
        const bool digit = codePoint >= U'0' && codePoint <= U'9';
        const bool letter = (codePoint >= U'a' && codePoint <= U'z') || (codePoint >= U'A' && codePoint <= U'Z');
        switch (_filter) {
            case UITextFilter::Any:
                break;
            case UITextFilter::Digits:
                if (!digit) {
                    return false;
                }
                break;
            case UITextFilter::Latin:
                if (!letter) {
                    return false;
                }
                break;
            case UITextFilter::LatinDigits:
                if (!letter && !digit) {
                    return false;
                }
                break;
        }
        if (_allowed.empty()) {
            return true;
        }
        for (size_t pos = 0; pos < _allowed.size();) {
            if (Utf8::DecodeNext(_allowed, pos) == codePoint) {
                return true;
            }
        }
        return false;
    }

    bool UITextEdit::Insert(StringView text) {
        const size_t begin = GetSelectionBegin();
        const size_t selected = GetSelectionEnd() - begin;
        // Of what stays around the new text
        size_t characters = Utf8::CountCodePoints(GetText()) - Utf8::CountCodePoints(GetSelectedText());
        size_t bytes = _text.size() - selected;

        _incoming.clear();
        for (size_t pos = 0; pos < text.size();) {
            const Character character = NextCharacter(text, pos);
            if (!character.printable || !Accepts(character.codePoint)) {
                continue;
            }
            if ((_maxLength != 0 && characters >= _maxLength) || bytes + character.bytes.size() > kMaxBytes) {
                break;
            }
            _incoming.append(character.bytes.data(), character.bytes.size());
            ++characters;
            bytes += character.bytes.size();
        }

        if (!_composition.empty()) {
            _composition.clear();
            ++_version;
        }
        if (_incoming.empty()) {
            return false;
        }
        const bool changed = GetSelectedText() != StringView(_incoming);
        _text.replace(begin, selected, _incoming.data(), _incoming.size());
        if (changed) {
            ++_version;
        }
        Place(FloorBoundary(_text, begin + _incoming.size()), false);
        return changed;
    }

    bool UITextEdit::Backspace() {
        if (!HasSelection()) {
            _anchor = PreviousBoundary(_text, _caret);
        }
        return DeleteSelection();
    }

    bool UITextEdit::Delete() {
        if (!HasSelection()) {
            _anchor = NextBoundary(_text, _caret);
        }
        return DeleteSelection();
    }

    bool UITextEdit::DeleteSelection() {
        if (!HasSelection()) {
            return false;
        }
        const size_t begin = GetSelectionBegin();
        _text.erase(begin, GetSelectionEnd() - begin);
        // Bytes around a hole in a malformed value may have joined into one code point
        _caret = FloorBoundary(_text, begin);
        _anchor = _caret;
        ++_version;
        return true;
    }

    void UITextEdit::MoveLeft(bool extend) {
        Place(!extend && HasSelection() ? GetSelectionBegin() : PreviousBoundary(_text, _caret), extend);
    }

    void UITextEdit::MoveRight(bool extend) {
        Place(!extend && HasSelection() ? GetSelectionEnd() : NextBoundary(_text, _caret), extend);
    }

    void UITextEdit::MoveHome(bool extend) {
        Place(0, extend);
    }

    void UITextEdit::MoveEnd(bool extend) {
        Place(_text.size(), extend);
    }

    void UITextEdit::SelectAll() {
        if (_anchor == 0 && _caret == _text.size()) {
            return;
        }
        _anchor = 0;
        _caret = _text.size();
        ++_version;
    }

    void UITextEdit::SetCaret(size_t byteOffset, bool extend) {
        Place(FloorBoundary(_text, byteOffset), extend);
    }

    void UITextEdit::SetComposition(StringView text) {
        _incoming.clear();
        for (size_t pos = 0; pos < text.size();) {
            const Character character = NextCharacter(text, pos);
            if (!character.printable) {
                continue;
            }
            if (_incoming.size() + character.bytes.size() > kMaxBytes) {
                break;
            }
            _incoming.append(character.bytes.data(), character.bytes.size());
        }
        if (_composition == _incoming) {
            return;
        }
        _composition.assign(_incoming.data(), _incoming.size());
        ++_version;
    }

    void UITextEdit::Place(size_t caret, bool extend) {
        const size_t anchor = extend ? _anchor : caret;
        if (caret == _caret && anchor == _anchor) {
            return;
        }
        _caret = caret;
        _anchor = anchor;
        ++_version;
    }

}  // namespace BECore
