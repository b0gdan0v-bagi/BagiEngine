#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// A colour of a cell. `isDefault` means the program set none: the view draws its own text or background colour. Indexed colours
    /// are already resolved to RGB through the palette of the screen; reverse video is not applied (the view swaps).
    struct TerminalColor {
        uint8_t r = 0;
        uint8_t g = 0;
        uint8_t b = 0;
        bool isDefault = true;

        friend bool operator==(const TerminalColor&, const TerminalColor&) = default;
    };

    inline constexpr uint8_t kTerminalAttrBold = 1U << 0;
    inline constexpr uint8_t kTerminalAttrItalic = 1U << 1;
    inline constexpr uint8_t kTerminalAttrUnderline = 1U << 2;  ///< single, double and curly alike
    inline constexpr uint8_t kTerminalAttrBlink = 1U << 3;
    inline constexpr uint8_t kTerminalAttrReverse = 1U << 4;
    inline constexpr uint8_t kTerminalAttrStrike = 1U << 5;

    /// One character cell. A combining mark is dropped: one code point per cell.
    struct TerminalCell {
        char32_t codepoint = 0;  ///< 0: an empty cell, drawn as a space
        uint8_t width = 1;       ///< 2 for the left half of a wide character; 0 for its right half, which draws nothing
        TerminalColor fg;
        TerminalColor bg;
        uint8_t attributes = 0;  ///< kTerminalAttr* bits

        friend bool operator==(const TerminalCell&, const TerminalCell&) = default;
    };

    /// The most bytes of a title kept: the program chooses its length, and a longer one is cut at a character boundary
    inline constexpr size_t kTerminalTitleBytes = 1024;

    /// Modifier bits of SendKey and SendText
    inline constexpr uint8_t kTerminalModShift = 1U << 0;
    inline constexpr uint8_t kTerminalModAlt = 1U << 1;
    inline constexpr uint8_t kTerminalModCtrl = 1U << 2;

    /// The keys that are not text; what a program receives for them depends on its modes (application cursor keys)
    CORE_ENUM(TerminalKey, uint8_t, Enter, Tab, Backspace, Escape, Up, Down, Left, Right, Home, End, PageUp, PageDown, Insert, Delete, F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12)

    /// What the program asked to hear of the mouse: presses (mode 1000), also motion with a button held (1002), or all motion (1003)
    CORE_ENUM(TerminalMouseMode, uint8_t, Off, Click, Drag, Move)

    /// The buttons in the order a terminal numbers them; a wheel has presses only
    CORE_ENUM(TerminalMouseButton, uint8_t, Left, Middle, Right, WheelUp, WheelDown)

    struct TerminalCursor {
        uint16_t row = 0;
        uint16_t col = 0;
        bool visible = true;
        bool blink = true;
    };

    /**
     * @brief The screen of a terminal: bytes a program wrote go in, cells, a cursor and a scrollback come out, and keys and the
     * mouse become the bytes the program expects.
     *
     * A model with no ImGui and no PTY over libvterm (`vterm.h` stays in the .cpp). Not thread safe: one thread calls everything.
     *
     * **Revisions.** Each row has a counter and the screen has one, all from one increasing clock, so a number never repeats and a
     * cache that kept the number it saw knows its row is the same iff the number is. The damage and move callbacks of libvterm bump the
     * rows they name (merged to whole rows); a resize bumps every row. The screen revision moves on every change that can be seen,
     * the cursor and the title included.
     *
     * **Scrollback.** A ring of `scrollbackLines` lines that is allocated once; a line pushed into a full ring drops the oldest. Lines
     * leave it again when the screen grows taller (libvterm pops them). The alternate screen never touches it.
     *
     * **Output.** Whatever the program must receive (keys, the mouse, replies to queries such as the cursor report) goes to the handler,
     * in order, during the call that caused it. Without a handler it is dropped.
     *
     * Steady `Write`, `GetCell`, `CopyRow` and the keys allocate nothing.
     */
    class TerminalScreen {
    public:
        TerminalScreen(uint16_t rows, uint16_t cols, uint32_t scrollbackLines);
        ~TerminalScreen();

        TerminalScreen(const TerminalScreen&) = delete;
        TerminalScreen& operator=(const TerminalScreen&) = delete;

        /// The size libvterm reflows to: lines that fall off the top go to the scrollback, lines that come back are taken from it
        void Resize(uint16_t rows, uint16_t cols);

        /// Feeds what the program wrote (any chunking; UTF-8)
        void Write(StringView bytes);

        void SetOutputHandler(MoveOnlyFunction<void(StringView)> handler);

        [[nodiscard]] uint16_t GetRows() const;
        [[nodiscard]] uint16_t GetCols() const;

        /// An empty cell outside the screen
        [[nodiscard]] TerminalCell GetCell(uint16_t row, uint16_t col) const;

        /// Copies the cells of @p row, as many as @p out holds and the screen is wide; the rest of @p out is left alone
        void CopyRow(uint16_t row, Span<TerminalCell> out) const;

        [[nodiscard]] TerminalCursor GetCursor() const;

        /// The last complete title (OSC 0 or 2), at most kTerminalTitleBytes; valid until the next Write
        [[nodiscard]] StringView GetTitle() const;

        [[nodiscard]] bool IsAlternateScreen() const;

        /// No visible character on the screen and an empty scrollback: a program that has shown nothing, however often the screen was set up
        /// or resized
        [[nodiscard]] bool ShowsNoText() const;

        [[nodiscard]] uint64_t GetRowRevision(uint16_t row) const;
        [[nodiscard]] uint64_t GetScreenRevision() const;

        [[nodiscard]] uint32_t GetScrollbackCapacity() const;
        [[nodiscard]] uint32_t GetScrollbackCount() const;

        /// The line @p index back from the newest (0 is the newest); a line keeps the width the screen had when it was pushed
        [[nodiscard]] Span<const TerminalCell> GetScrollbackRow(uint32_t index) const;

        /// Moves on every push, pop and clear of the scrollback
        [[nodiscard]] uint64_t GetScrollbackRevision() const;

        /// Text as typed, UTF-8. With a modifier the program gets what libvterm sends for it: Ctrl + `c` is 0x03, Alt + `x` is ESC `x`.
        void SendText(StringView utf8, uint8_t modifiers = 0);

        void SendKey(TerminalKey key, uint8_t modifiers = 0);

        /// The mode the program turned on last. A terminal reset turns the mouse off without saying so, so this can be stale: what the two
        /// calls below return is the truth.
        [[nodiscard]] TerminalMouseMode GetMouseMode() const;

        /// The pointer is at this cell (clamped to the screen), which a program that asked for motion hears of. True when bytes went out.
        bool SendMouseMove(uint16_t row, uint16_t col, uint8_t modifiers = 0);

        /// A press or a release at this cell, in the encoding the program asked for. A press needs its release, also after the program
        /// turned the mouse off: the screen keeps which buttons are down. True when bytes went out.
        bool SendMouseButton(uint16_t row, uint16_t col, TerminalMouseButton button, bool pressed, uint8_t modifiers = 0);

        /// Whether the program asked for bracketed paste (ESC [ ? 2004 h)
        [[nodiscard]] bool IsBracketedPaste();

        /// Text of a paste. Wrapped in the bracketed-paste markers when the program asked for them (ESC [ ? 2004 h). Line breaks become CR,
        /// and the control characters other than tab are left out so the text cannot end the bracket or run as keys.
        void Paste(StringView text);

    private:
        struct Impl;

        UniquePtr<Impl> _impl;
    };

}  // namespace BECore
