#include <BECore/Text/Utf8.h>
#include <BECore/Utils/EnumUtils.h>
#include <Fuzz/FuzzTargets.h>
#include <Widgets/Terminal/TerminalScreen.h>

// The layout of an input: a byte of rows, a byte of columns, then what the program writes. A byte 0xFF, never part of UTF-8 text, and the byte
// after it are an operation of the person at the terminal; the first five take two argument bytes.

namespace BECore::Fuzz {

    namespace {

        /// The list is the layout of an input: it grows at the end only
        CORE_ENUM(Operation, uint8_t, Resize, Text, Key, MouseMove, MouseButton, Paste, ReadAll)

        constexpr uint8_t kOperationByte = 0xFF;

        /// What an argument is when the input ends before it
        constexpr uint8_t kMissingFirst = 7;
        constexpr uint8_t kMissingSecond = 9;

        constexpr uint8_t kStartRows = 30;
        constexpr uint8_t kStartCols = 60;
        constexpr uint8_t kResizedRows = 40;
        constexpr uint8_t kResizedCols = 80;
        constexpr uint32_t kScrollbackLines = 50;

        /// A code point is the first argument shifted by up to this, which reaches every plane in use
        constexpr uint8_t kCodePointShifts = 13;
        constexpr uint8_t kModifierBits = kTerminalModShift | kTerminalModAlt | kTerminalModCtrl;

        // The work of one input
        constexpr size_t kMaxOperations = 256;
        constexpr size_t kMaxFullReads = 8;
        constexpr size_t kMaxProgramBytes = 16 * 1024;

        struct Terminal {
            TerminalScreen screen;
            uint16_t rows;
            uint16_t cols;
            uint16_t mouseRow = 0;
            uint16_t mouseCol = 0;
            size_t operations = 0;
            size_t fullReads = 0;
            size_t programBytes = 0;
            size_t replyBytes = 0;
            /// The last piece the program wrote, in a block of exactly its size, so a read past it is a sanitizer's finding
            Vector<char> output;

            Terminal(uint16_t startRows, uint16_t startCols) : screen(startRows, startCols, kScrollbackLines), rows(startRows), cols(startCols) {
                screen.SetOutputHandler([this](StringView bytes) { replyBytes += bytes.size(); });
            }

            void Check() const {
                FUZZ_CHECK(screen.GetRows() == rows && screen.GetCols() == cols);
                FUZZ_CHECK(screen.GetCursor().row < rows && screen.GetCursor().col < cols);
                FUZZ_CHECK(screen.GetTitle().size() <= kTerminalTitleBytes);
                FUZZ_CHECK(screen.GetScrollbackCount() <= screen.GetScrollbackCapacity());
            }

            void Write(const uint8_t* first, const uint8_t* last) {
                const size_t room = kMaxProgramBytes - programBytes;
                const size_t size = std::min(static_cast<size_t>(last - first), room);
                if (size == 0) {
                    return;
                }
                programBytes += size;
                output = Vector<char>(first, first + size);
                screen.Write(StringView{output.data(), output.size()});
                Check();
            }

            void ReadAll() {
                if (fullReads == kMaxFullReads) {
                    return;
                }
                ++fullReads;
                Array<TerminalCell, kResizedCols> cells;
                for (uint16_t row = 0; row < rows; ++row) {
                    screen.CopyRow(row, Span<TerminalCell>{cells.data(), cells.size()});
                }
                size_t read = 0;
                for (uint32_t index = 0; index < screen.GetScrollbackCount(); ++index) {
                    for (const TerminalCell& cell : screen.GetScrollbackRow(index)) {
                        read += cell.width;
                    }
                }
                for (const char c : screen.GetTitle()) {
                    read += static_cast<uint8_t>(c);
                }
                // Read so the loops over the scrollback and the title are not dropped
                volatile size_t sink = read;
                (void)sink;
                (void)screen.IsBracketedPaste();
                (void)screen.GetMouseMode();
            }

            void Apply(Operation operation, uint8_t first, uint8_t second) {
                const uint8_t modifiers = second & kModifierBits;
                switch (operation) {
                    case Operation::Resize:
                        rows = static_cast<uint16_t>(1 + first % kResizedRows);
                        cols = static_cast<uint16_t>(1 + second % kResizedCols);
                        screen.Resize(rows, cols);
                        break;
                    case Operation::Text: {
                        String text;
                        Utf8::Append(text, static_cast<char32_t>(first) << (second % kCodePointShifts));
                        screen.SendText(StringView{text}, modifiers);
                        break;
                    }
                    case Operation::Key:
                        screen.SendKey(EnumUtils<TerminalKey>::Values()[first % EnumUtils<TerminalKey>::Count()], modifiers);
                        break;
                    case Operation::MouseMove:
                        mouseRow = first;
                        mouseCol = second;
                        screen.SendMouseMove(mouseRow, mouseCol);
                        break;
                    case Operation::MouseButton: {
                        const auto button = EnumUtils<TerminalMouseButton>::Values()[first % EnumUtils<TerminalMouseButton>::Count()];
                        screen.SendMouseButton(mouseRow, mouseCol, button, (second & 1U) != 0);
                        break;
                    }
                    case Operation::Paste:
                        screen.Paste(StringView{output.data(), output.size()});
                        break;
                    case Operation::ReadAll:
                        ReadAll();
                        break;
                }
                Check();
            }
        };

    }  // namespace

    void FuzzTerminalOutput(const uint8_t* data, size_t size) {
        if (size < 2) {
            return;
        }
        Terminal terminal(static_cast<uint16_t>(1 + data[0] % kStartRows), static_cast<uint16_t>(1 + data[1] % kStartCols));
        const uint8_t* const end = data + size;
        const uint8_t* written = data + 2;
        const uint8_t* at = written;
        while (at < end && terminal.operations < kMaxOperations) {
            if (*at != kOperationByte || at + 1 == end) {
                ++at;
                continue;
            }
            terminal.Write(written, at);
            ++terminal.operations;
            const auto operation = static_cast<Operation>(at[1] % EnumUtils<Operation>::Count());
            at += 2;
            const uint8_t first = at < end ? at[0] : kMissingFirst;
            const uint8_t second = at + 1 < end ? at[1] : kMissingSecond;
            // Paste and ReadAll take no argument: the bytes after them are output
            if (operation != Operation::Paste && operation != Operation::ReadAll) {
                at += std::min<ptrdiff_t>(2, end - at);
            }
            terminal.Apply(operation, first, second);
            written = at;
        }
        terminal.Write(written, at);
        terminal.ReadAll();
    }

}  // namespace BECore::Fuzz
