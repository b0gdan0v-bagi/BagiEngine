#include "TerminalScreen.h"

#include <BECore/Text/Utf8.h>
#include <vterm.h>

namespace BECore {

    namespace {

        constexpr uint16_t kMinSize = 1;

        constexpr char kCarriageReturn = '\r';
        constexpr char kLineFeed = '\n';
        constexpr char kTab = '\t';
        constexpr char kFirstPrintable = ' ';
        constexpr char kDelete = '\x7f';

        constexpr uint32_t kSpace = ' ';

        /// libvterm marks the right half of a wide character with this code point
        constexpr uint32_t kWideContinuation = static_cast<uint32_t>(-1);

        constexpr unsigned char kContinuationMask = 0xC0;
        constexpr unsigned char kContinuationBits = 0x80;
        constexpr unsigned char kTwoByteLead = 0xC0;
        constexpr unsigned char kThreeByteLead = 0xE0;
        constexpr unsigned char kFourByteLead = 0xF0;
        constexpr size_t kLongestSequence = 4;

        /// How many leading bytes end on a character boundary. libvterm keeps the state of a sequence cut by the end of a write apart for a
        /// run that starts with ASCII and for one that starts with the cut sequence's own bytes, so a split character comes out as U+FFFD;
        /// the cut tail is held back and goes in with the next write.
        size_t CompletePrefixLength(StringView bytes) {
            const size_t size = bytes.size();
            const size_t reach = size < kLongestSequence - 1 ? size : kLongestSequence - 1;
            for (size_t back = 1; back <= reach; ++back) {
                const auto byte = static_cast<unsigned char>(bytes[size - back]);
                if ((byte & kContinuationMask) == kContinuationBits) {
                    continue;
                }
                if (byte < kTwoByteLead) {
                    return size;
                }
                const size_t length = byte < kThreeByteLead ? 2 : (byte < kFourByteLead ? 3 : kLongestSequence);
                return back < length ? size - back : size;
            }
            return size;
        }

        uint16_t ClampSize(uint16_t size) {
            return size < kMinSize ? kMinSize : size;
        }

        TerminalColor ConvertColor(const VTermScreen* screen, VTermColor color, uint8_t defaultBit) {
            if ((color.type & defaultBit) != 0) {
                return {};
            }
            vterm_screen_convert_color_to_rgb(screen, &color);
            return {color.rgb.red, color.rgb.green, color.rgb.blue, false};
        }

        VTermColor ToVTermColor(const TerminalColor& color, uint8_t defaultBit) {
            VTermColor out{};
            if (color.isDefault) {
                out.type = defaultBit;
            } else {
                vterm_color_rgb(&out, color.r, color.g, color.b);
            }
            return out;
        }

        TerminalCell ConvertCell(const VTermScreen* screen, const VTermScreenCell& cell) {
            TerminalCell out;
            if (cell.chars[0] == kWideContinuation) {
                out.width = 0;
            } else {
                out.codepoint = static_cast<char32_t>(cell.chars[0]);
                out.width = cell.width == 2 ? 2 : 1;
            }
            out.fg = ConvertColor(screen, cell.fg, VTERM_COLOR_DEFAULT_FG);
            out.bg = ConvertColor(screen, cell.bg, VTERM_COLOR_DEFAULT_BG);
            uint8_t attributes = 0;
            attributes |= cell.attrs.bold != 0 ? kTerminalAttrBold : 0;
            attributes |= cell.attrs.italic != 0 ? kTerminalAttrItalic : 0;
            attributes |= cell.attrs.underline != 0 ? kTerminalAttrUnderline : 0;
            attributes |= cell.attrs.blink != 0 ? kTerminalAttrBlink : 0;
            attributes |= cell.attrs.reverse != 0 ? kTerminalAttrReverse : 0;
            attributes |= cell.attrs.strike != 0 ? kTerminalAttrStrike : 0;
            out.attributes = attributes;
            return out;
        }

        /// What libvterm takes back from the scrollback when the screen grows. Width 0 never reaches it: libvterm steps over the right half
        /// of a wide cell by the width of the left one.
        VTermScreenCell ToVTermCell(const TerminalCell& cell) {
            VTermScreenCell out{};
            out.chars[0] = static_cast<uint32_t>(cell.codepoint);
            out.width = cell.width == 2 ? 2 : 1;
            out.fg = ToVTermColor(cell.fg, VTERM_COLOR_DEFAULT_FG);
            out.bg = ToVTermColor(cell.bg, VTERM_COLOR_DEFAULT_BG);
            out.attrs.bold = (cell.attributes & kTerminalAttrBold) != 0 ? 1U : 0U;
            out.attrs.italic = (cell.attributes & kTerminalAttrItalic) != 0 ? 1U : 0U;
            out.attrs.underline = (cell.attributes & kTerminalAttrUnderline) != 0 ? VTERM_UNDERLINE_SINGLE : VTERM_UNDERLINE_OFF;
            out.attrs.blink = (cell.attributes & kTerminalAttrBlink) != 0 ? 1U : 0U;
            out.attrs.reverse = (cell.attributes & kTerminalAttrReverse) != 0 ? 1U : 0U;
            out.attrs.strike = (cell.attributes & kTerminalAttrStrike) != 0 ? 1U : 0U;
            return out;
        }

        VTermModifier ToVTermModifier(uint8_t modifiers) {
            int out = VTERM_MOD_NONE;
            out |= (modifiers & kTerminalModShift) != 0 ? VTERM_MOD_SHIFT : 0;
            out |= (modifiers & kTerminalModAlt) != 0 ? VTERM_MOD_ALT : 0;
            out |= (modifiers & kTerminalModCtrl) != 0 ? VTERM_MOD_CTRL : 0;
            return static_cast<VTermModifier>(out);
        }

        TerminalMouseMode ToMouseMode(int property) {
            switch (property) {
                case VTERM_PROP_MOUSE_CLICK:
                    return TerminalMouseMode::Click;
                case VTERM_PROP_MOUSE_DRAG:
                    return TerminalMouseMode::Drag;
                case VTERM_PROP_MOUSE_MOVE:
                    return TerminalMouseMode::Move;
                default:
                    return TerminalMouseMode::Off;
            }
        }

        /// libvterm counts the buttons from 1, in the order of `TerminalMouseButton`
        int ToVTermButton(TerminalMouseButton button) {
            return static_cast<int>(button) + 1;
        }

        VTermKey ToVTermKey(TerminalKey key) {
            switch (key) {
                case TerminalKey::Enter:
                    return VTERM_KEY_ENTER;
                case TerminalKey::Tab:
                    return VTERM_KEY_TAB;
                case TerminalKey::Backspace:
                    return VTERM_KEY_BACKSPACE;
                case TerminalKey::Escape:
                    return VTERM_KEY_ESCAPE;
                case TerminalKey::Up:
                    return VTERM_KEY_UP;
                case TerminalKey::Down:
                    return VTERM_KEY_DOWN;
                case TerminalKey::Left:
                    return VTERM_KEY_LEFT;
                case TerminalKey::Right:
                    return VTERM_KEY_RIGHT;
                case TerminalKey::Home:
                    return VTERM_KEY_HOME;
                case TerminalKey::End:
                    return VTERM_KEY_END;
                case TerminalKey::PageUp:
                    return VTERM_KEY_PAGEUP;
                case TerminalKey::PageDown:
                    return VTERM_KEY_PAGEDOWN;
                case TerminalKey::Insert:
                    return VTERM_KEY_INS;
                case TerminalKey::Delete:
                    return VTERM_KEY_DEL;
                case TerminalKey::F1:
                case TerminalKey::F2:
                case TerminalKey::F3:
                case TerminalKey::F4:
                case TerminalKey::F5:
                case TerminalKey::F6:
                case TerminalKey::F7:
                case TerminalKey::F8:
                case TerminalKey::F9:
                case TerminalKey::F10:
                case TerminalKey::F11:
                case TerminalKey::F12:
                    return static_cast<VTermKey>(VTERM_KEY_FUNCTION(1 + (+key - +TerminalKey::F1)));
            }
            return VTERM_KEY_NONE;
        }

    }  // namespace

    struct TerminalScreen::Impl {
        VTerm* vterm = nullptr;
        VTermScreen* screen = nullptr;
        uint16_t rows = 0;
        uint16_t cols = 0;
        MoveOnlyFunction<void(StringView)> output;

        /// One increasing counter for every revision, so a number is never reused
        uint64_t clock = 0;
        Vector<uint64_t> rowRevisions;

        TerminalCursor cursor;
        bool altScreen = false;
        TerminalMouseMode mouseMode = TerminalMouseMode::Off;
        uint64_t outputCount = 0;
        bool holdOutput = false;
        String titleBuilding;
        String title;

        Vector<Vector<TerminalCell>> lines;  ///< the ring; every line keeps the capacity of the widest screen it saw
        uint32_t head = 0;                   ///< where the next pushed line goes
        uint32_t count = 0;
        uint64_t scrollbackRevision = 0;

        String pasteBuffer;
        String carry;  ///< the cut tail of a UTF-8 sequence, see CompletePrefixLength

        Impl() = default;
        Impl(const Impl&) = delete;
        Impl& operator=(const Impl&) = delete;

        ~Impl() {
            if (vterm != nullptr) {
                vterm_free(vterm);
            }
        }

        [[nodiscard]] uint32_t Capacity() const {
            return static_cast<uint32_t>(lines.size());
        }

        void BumpRows(int firstRow, int endRow) {
            ++clock;
            const int last = endRow < static_cast<int>(rowRevisions.size()) ? endRow : static_cast<int>(rowRevisions.size());
            for (int row = firstRow < 0 ? 0 : firstRow; row < last; ++row) {
                rowRevisions[static_cast<size_t>(row)] = clock;
            }
        }

        static int OnDamage(VTermRect rect, void* user) {
            static_cast<Impl*>(user)->BumpRows(rect.start_row, rect.end_row);
            return 1;
        }

        static int OnMoveRect(VTermRect dest, VTermRect /*src*/, void* user) {
            // The rows the lines left are erased afterwards, which damages them
            static_cast<Impl*>(user)->BumpRows(dest.start_row, dest.end_row);
            return 1;
        }

        static int OnMoveCursor(VTermPos pos, VTermPos /*oldPos*/, int visible, void* user) {
            auto* self = static_cast<Impl*>(user);
            ++self->clock;
            self->cursor.row = static_cast<uint16_t>(pos.row);
            self->cursor.col = static_cast<uint16_t>(pos.col);
            self->cursor.visible = visible != 0;
            return 1;
        }

        static int OnSetTermProp(VTermProp prop, VTermValue* value, void* user) {
            auto* self = static_cast<Impl*>(user);
            ++self->clock;
            switch (prop) {
                case VTERM_PROP_CURSORVISIBLE:
                    self->cursor.visible = value->boolean != 0;
                    break;
                case VTERM_PROP_CURSORBLINK:
                    self->cursor.blink = value->boolean != 0;
                    break;
                case VTERM_PROP_ALTSCREEN:
                    self->altScreen = value->boolean != 0;
                    break;
                case VTERM_PROP_MOUSE:
                    self->mouseMode = ToMouseMode(value->number);
                    break;
                case VTERM_PROP_TITLE: {
                    if (value->string.initial) {
                        self->titleBuilding.clear();
                    }
                    const size_t room = kTerminalTitleBytes - self->titleBuilding.size();
                    self->titleBuilding.append(value->string.str, value->string.len < room ? value->string.len : room);
                    if (value->string.final) {
                        self->title.assign(self->titleBuilding.data(), CompletePrefixLength(StringView{self->titleBuilding}));
                    }
                    break;
                }
                default:
                    break;
            }
            return 1;
        }

        static int OnResize(int rows, int cols, void* user) {
            auto* self = static_cast<Impl*>(user);
            self->rows = static_cast<uint16_t>(rows);
            self->cols = static_cast<uint16_t>(cols);
            self->rowRevisions.assign(static_cast<size_t>(rows), ++self->clock);
            if (self->cursor.row >= self->rows) {
                self->cursor.row = static_cast<uint16_t>(self->rows - 1);
            }
            if (self->cursor.col >= self->cols) {
                self->cursor.col = static_cast<uint16_t>(self->cols - 1);
            }
            return 1;
        }

        static int OnPushLine(int cols, const VTermScreenCell* cells, void* user) {
            auto* self = static_cast<Impl*>(user);
            const uint32_t capacity = self->Capacity();
            if (capacity == 0) {
                return 0;
            }
            Vector<TerminalCell>& line = self->lines[self->head];
            line.resize(static_cast<size_t>(cols));
            for (int col = 0; col < cols; ++col) {
                line[static_cast<size_t>(col)] = ConvertCell(self->screen, cells[col]);
            }
            self->head = (self->head + 1) % capacity;
            if (self->count < capacity) {
                ++self->count;
            }
            self->scrollbackRevision = ++self->clock;
            return 1;
        }

        static int OnPopLine(int cols, VTermScreenCell* cells, void* user) {
            auto* self = static_cast<Impl*>(user);
            if (self->count == 0) {
                return 0;
            }
            const uint32_t capacity = self->Capacity();
            self->head = (self->head + capacity - 1) % capacity;
            --self->count;
            const Vector<TerminalCell>& line = self->lines[self->head];
            const TerminalCell blank;
            for (int col = 0; col < cols; ++col) {
                const size_t index = static_cast<size_t>(col);
                cells[col] = ToVTermCell(index < line.size() ? line[index] : blank);
            }
            self->scrollbackRevision = ++self->clock;
            return 1;
        }

        static int OnClearScrollback(void* user) {
            auto* self = static_cast<Impl*>(user);
            self->head = 0;
            self->count = 0;
            self->scrollbackRevision = ++self->clock;
            return 1;
        }

        static void OnOutput(const char* bytes, size_t length, void* user) {
            auto* self = static_cast<Impl*>(user);
            ++self->outputCount;
            if (self->output && !self->holdOutput) {
                self->output(StringView{bytes, length});
            }
        }
    };

    TerminalScreen::TerminalScreen(uint16_t rows, uint16_t cols, uint32_t scrollbackLines) : _impl(MakeUnique<Impl>()) {
        Impl& impl = *_impl;
        impl.rows = ClampSize(rows);
        impl.cols = ClampSize(cols);
        impl.vterm = vterm_new(impl.rows, impl.cols);
        vterm_set_utf8(impl.vterm, 1);
        vterm_output_set_callback(impl.vterm, &Impl::OnOutput, &impl);

        impl.rowRevisions.assign(impl.rows, ++impl.clock);
        impl.lines.resize(scrollbackLines);
        for (Vector<TerminalCell>& line : impl.lines) {
            line.reserve(impl.cols);
        }

        impl.screen = vterm_obtain_screen(impl.vterm);
        static VTermScreenCallbacks callbacks = [] {
            VTermScreenCallbacks table{};
            table.damage = &Impl::OnDamage;
            table.moverect = &Impl::OnMoveRect;
            table.movecursor = &Impl::OnMoveCursor;
            table.settermprop = &Impl::OnSetTermProp;
            table.resize = &Impl::OnResize;
            table.sb_pushline = &Impl::OnPushLine;
            table.sb_popline = &Impl::OnPopLine;
            table.sb_clear = &Impl::OnClearScrollback;
            return table;
        }();
        vterm_screen_enable_altscreen(impl.screen, 1);
        vterm_screen_set_callbacks(impl.screen, &callbacks, &impl);
        vterm_screen_set_damage_merge(impl.screen, VTERM_DAMAGE_ROW);
        vterm_screen_reset(impl.screen, 1);
    }

    TerminalScreen::~TerminalScreen() = default;

    void TerminalScreen::Resize(uint16_t rows, uint16_t cols) {
        Impl& impl = *_impl;
        rows = ClampSize(rows);
        cols = ClampSize(cols);
        if (rows == impl.rows && cols == impl.cols) {
            return;
        }
        vterm_set_size(impl.vterm, rows, cols);
        vterm_screen_flush_damage(impl.screen);
    }

    void TerminalScreen::Write(StringView bytes) {
        Impl& impl = *_impl;
        const bool joined = !impl.carry.empty();
        if (joined) {
            impl.carry.append(bytes.data(), bytes.size());
        }
        const StringView input = joined ? StringView{impl.carry} : bytes;
        const size_t complete = CompletePrefixLength(input);
        // libvterm derives the length of an open string from what it was handed, so it is never handed nothing
        if (complete > 0) {
            vterm_input_write(impl.vterm, input.data(), complete);
        }
        vterm_screen_flush_damage(impl.screen);
        if (joined) {
            impl.carry.erase(0, complete);
        } else if (complete < input.size()) {
            impl.carry.assign(input.data() + complete, input.size() - complete);
        }
    }

    void TerminalScreen::SetOutputHandler(MoveOnlyFunction<void(StringView)> handler) {
        _impl->output = eastl::move(handler);
    }

    uint16_t TerminalScreen::GetRows() const {
        return _impl->rows;
    }

    uint16_t TerminalScreen::GetCols() const {
        return _impl->cols;
    }

    TerminalCell TerminalScreen::GetCell(uint16_t row, uint16_t col) const {
        const Impl& impl = *_impl;
        if (row >= impl.rows || col >= impl.cols) {
            return {};
        }
        VTermScreenCell cell;
        if (vterm_screen_get_cell(impl.screen, VTermPos{row, col}, &cell) == 0) {
            return {};
        }
        return ConvertCell(impl.screen, cell);
    }

    void TerminalScreen::CopyRow(uint16_t row, Span<TerminalCell> out) const {
        const Impl& impl = *_impl;
        if (row >= impl.rows) {
            return;
        }
        const size_t count = out.size() < impl.cols ? out.size() : impl.cols;
        VTermScreenCell cell;
        for (size_t col = 0; col < count; ++col) {
            if (vterm_screen_get_cell(impl.screen, VTermPos{row, static_cast<int>(col)}, &cell) != 0) {
                out[col] = ConvertCell(impl.screen, cell);
            } else {
                out[col] = TerminalCell{};
            }
        }
    }

    TerminalCursor TerminalScreen::GetCursor() const {
        return _impl->cursor;
    }

    StringView TerminalScreen::GetTitle() const {
        return StringView{_impl->title};
    }

    bool TerminalScreen::IsAlternateScreen() const {
        return _impl->altScreen;
    }

    bool TerminalScreen::ShowsNoText() const {
        const Impl& impl = *_impl;
        // A smaller screen pushes its blank lines out too, so a line in the scrollback alone says nothing
        for (uint32_t index = 0; index < impl.count; ++index) {
            for (const TerminalCell& pushed : GetScrollbackRow(index)) {
                if (pushed.codepoint != 0 && pushed.codepoint != kSpace) {
                    return false;
                }
            }
        }
        VTermScreenCell cell;
        for (int row = 0; row < impl.rows; ++row) {
            for (int col = 0; col < impl.cols; ++col) {
                if (vterm_screen_get_cell(impl.screen, VTermPos{row, col}, &cell) != 0 && cell.chars[0] != 0 && cell.chars[0] != kSpace) {
                    return false;
                }
            }
        }
        return true;
    }

    uint64_t TerminalScreen::GetRowRevision(uint16_t row) const {
        return row < _impl->rowRevisions.size() ? _impl->rowRevisions[row] : 0;
    }

    uint64_t TerminalScreen::GetScreenRevision() const {
        return _impl->clock;
    }

    uint32_t TerminalScreen::GetScrollbackCapacity() const {
        return _impl->Capacity();
    }

    uint32_t TerminalScreen::GetScrollbackCount() const {
        return _impl->count;
    }

    Span<const TerminalCell> TerminalScreen::GetScrollbackRow(uint32_t index) const {
        const Impl& impl = *_impl;
        if (index >= impl.count) {
            return {};
        }
        const uint32_t capacity = impl.Capacity();
        const Vector<TerminalCell>& line = impl.lines[(impl.head + capacity - 1 - index) % capacity];
        return Span<const TerminalCell>{line.data(), line.size()};
    }

    uint64_t TerminalScreen::GetScrollbackRevision() const {
        return _impl->scrollbackRevision;
    }

    void TerminalScreen::SendText(StringView utf8, uint8_t modifiers) {
        Impl& impl = *_impl;
        const VTermModifier modifier = ToVTermModifier(modifiers);
        size_t pos = 0;
        while (pos < utf8.size()) {
            vterm_keyboard_unichar(impl.vterm, static_cast<uint32_t>(Utf8::DecodeNext(utf8, pos)), modifier);
        }
    }

    void TerminalScreen::SendKey(TerminalKey key, uint8_t modifiers) {
        vterm_keyboard_key(_impl->vterm, ToVTermKey(key), ToVTermModifier(modifiers));
    }

    TerminalMouseMode TerminalScreen::GetMouseMode() const {
        return _impl->mouseMode;
    }

    bool TerminalScreen::SendMouseMove(uint16_t row, uint16_t col, uint8_t modifiers) {
        Impl& impl = *_impl;
        const uint64_t before = impl.outputCount;
        const int lastRow = impl.rows - 1;
        const int lastCol = impl.cols - 1;
        vterm_mouse_move(impl.vterm, row < lastRow ? row : lastRow, col < lastCol ? col : lastCol, ToVTermModifier(modifiers));
        return impl.outputCount != before;
    }

    bool TerminalScreen::SendMouseButton(uint16_t row, uint16_t col, TerminalMouseButton button, bool pressed, uint8_t modifiers) {
        const bool moved = SendMouseMove(row, col, modifiers);
        Impl& impl = *_impl;
        const uint64_t before = impl.outputCount;
        vterm_mouse_button(impl.vterm, ToVTermButton(button), pressed, ToVTermModifier(modifiers));
        return moved || impl.outputCount != before;
    }

    bool TerminalScreen::IsBracketedPaste() {
        Impl& impl = *_impl;
        // libvterm keeps the mode to itself: the marker it opens a paste with, written nowhere, tells
        const uint64_t before = impl.outputCount;
        impl.holdOutput = true;
        vterm_keyboard_start_paste(impl.vterm);
        impl.holdOutput = false;
        return impl.outputCount != before;
    }

    void TerminalScreen::Paste(StringView text) {
        Impl& impl = *_impl;
        // The payload is not given to libvterm as keys: it would turn a line break into whatever Enter sends
        String& payload = impl.pasteBuffer;
        payload.clear();
        for (size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            if (c == kCarriageReturn) {
                payload.push_back(kCarriageReturn);
                if (i + 1 < text.size() && text[i + 1] == kLineFeed) {
                    ++i;
                }
            } else if (c == kLineFeed) {
                payload.push_back(kCarriageReturn);
            } else if (c == kTab || (static_cast<unsigned char>(c) >= static_cast<unsigned char>(kFirstPrintable) && c != kDelete)) {
                payload.push_back(c);
            }
        }
        vterm_keyboard_start_paste(impl.vterm);
        if (impl.output && !payload.empty()) {
            impl.output(StringView{payload});
        }
        vterm_keyboard_end_paste(impl.vterm);
    }

}  // namespace BECore
