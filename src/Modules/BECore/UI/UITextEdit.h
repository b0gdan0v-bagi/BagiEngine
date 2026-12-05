#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// Which characters typing and pasting let into a text field: every printable one, or only ASCII digits, ASCII letters, or both
    CORE_ENUM(UITextFilter, uint8_t, Any, Digits, Latin, LatinDigits)

    /**
     * @brief A single line of UTF-8 text under edit: the value, a caret, a selection and the composition of an input method.
     *
     * Positions are byte offsets on code point boundaries, as Utf8::DecodeNext walks the value (a malformed byte counts as one). The
     * selection lies between the anchor and the caret. Editing never lets in a control character or a line break, a malformed byte,
     * what the filter refuses, or text past the limit; SetText takes the owner's value as it is. Buffers keep their capacity.
     */
    class UITextEdit {
    public:
        /// No edit grows the value past this, whatever the limit in characters says
        static constexpr size_t kMaxBytes = 4096;

        /// The most code points an edit may make the value; 0 leaves only kMaxBytes
        void SetLimit(size_t maxLength) {
            _maxLength = maxLength;
        }

        /// @p allowed, when not empty, narrows @p filter to its code points
        void SetFilter(UITextFilter filter, StringView allowed);

        /// The owner's value: kept even past the limit or the filter. The caret and the anchor stay, pulled back onto the new text
        void SetText(StringView text);

        [[nodiscard]] StringView GetText() const {
            return _text;
        }

        [[nodiscard]] size_t GetCaret() const {
            return _caret;
        }

        /// The end of the selection that stays while the caret moves; equals the caret when nothing is selected
        [[nodiscard]] size_t GetAnchor() const {
            return _anchor;
        }

        [[nodiscard]] bool HasSelection() const {
            return _anchor != _caret;
        }

        [[nodiscard]] size_t GetSelectionBegin() const {
            return _anchor < _caret ? _anchor : _caret;
        }

        [[nodiscard]] size_t GetSelectionEnd() const {
            return _anchor < _caret ? _caret : _anchor;
        }

        /// Valid until the next change of the value
        [[nodiscard]] StringView GetSelectedText() const {
            return GetText().substr(GetSelectionBegin(), GetSelectionEnd() - GetSelectionBegin());
        }

        /// Puts what may enter of @p text (typed or pasted) in place of the selection and ends the composition. When nothing of it may
        /// enter, the value and the selection stay. @return true when the value changed
        bool Insert(StringView text);

        /// Removes the selection, else the code point before (Backspace) or after (Delete) the caret. @return true when the value changed
        bool Backspace();
        bool Delete();
        bool DeleteSelection();

        /// @p extend keeps the anchor, so the selection grows or shrinks; without it Left and Right first collapse a selection to its side
        void MoveLeft(bool extend);
        void MoveRight(bool extend);
        void MoveHome(bool extend);
        void MoveEnd(bool extend);
        void SelectAll();

        /// An offset inside a code point goes to its start, one past the end to the end
        void SetCaret(size_t byteOffset, bool extend);

        /// The text an input method shows at the caret and has not committed: no part of the value. Empty ends it
        void SetComposition(StringView text);

        [[nodiscard]] StringView GetComposition() const {
            return _composition;
        }

        /// Grows with every change of the value, the caret, the selection or the composition
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        [[nodiscard]] bool Accepts(char32_t codePoint) const;
        void Place(size_t caret, bool extend);

        String _text;
        String _composition;
        String _allowed;
        String _incoming;  ///< what of a new text may enter, gathered before anything changes: the text may point into the buffers above
        size_t _caret = 0;
        size_t _anchor = 0;
        size_t _maxLength = 0;
        uint64_t _version = 0;
        UITextFilter _filter = UITextFilter::Any;
    };

}  // namespace BECore
