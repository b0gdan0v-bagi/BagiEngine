#include <BECore/Text/Utf8.h>
#include <Common/AllocCheck.h>
#include <Widgets/Terminal/TerminalScreen.h>

namespace BECore::Tests {

    namespace {

        constexpr uint16_t kRows = 4;
        constexpr uint16_t kCols = 12;
        constexpr uint32_t kScrollback = 16;

        constexpr StringView kEsc = "\x1b";

        /// The text of a row with the right half of a wide character and trailing blanks left out
        String RowText(const TerminalScreen& screen, uint16_t row) {
            String text;
            for (uint16_t col = 0; col < screen.GetCols(); ++col) {
                const TerminalCell cell = screen.GetCell(row, col);
                if (cell.width == 0) {
                    continue;
                }
                Utf8::Append(text, cell.codepoint == 0 ? U' ' : cell.codepoint);
            }
            while (!text.empty() && text.back() == ' ') {
                text.pop_back();
            }
            return text;
        }

        String ScrollbackText(const TerminalScreen& screen, uint32_t index) {
            String text;
            for (const TerminalCell& cell : screen.GetScrollbackRow(index)) {
                if (cell.width != 0) {
                    Utf8::Append(text, cell.codepoint == 0 ? U' ' : cell.codepoint);
                }
            }
            while (!text.empty() && text.back() == ' ') {
                text.pop_back();
            }
            return text;
        }

        /// A screen whose output handler appends to `sent`
        struct Probe {
            TerminalScreen screen{kRows, kCols, kScrollback};
            String sent;

            Probe() {
                screen.SetOutputHandler([this](StringView bytes) { sent.append(bytes.data(), bytes.size()); });
            }

            String Take() {
                String taken = sent;
                sent.clear();
                return taken;
            }
        };

        String Escape(StringView tail) {
            String text(kEsc.data(), kEsc.size());
            text.append(tail.data(), tail.size());
            return text;
        }

    }  // namespace

    TEST(TerminalScreenTest, TextLandsInTheCellsAndTheCursorFollowsIt) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        screen.Write("hello\r\nworld");
        EXPECT_EQ(RowText(screen, 0), "hello");
        EXPECT_EQ(RowText(screen, 1), "world");
        EXPECT_EQ(screen.GetCell(0, 0).codepoint, U'h');
        EXPECT_EQ(screen.GetCell(0, 5).codepoint, 0U);
        EXPECT_EQ(screen.GetCursor().row, 1);
        EXPECT_EQ(screen.GetCursor().col, 5);
    }

    TEST(TerminalScreenTest, UTF8TextArrivesInAnyChunking) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        const StringView text = "a\xC3\xA9z";  // a, e acute, z
        screen.Write(text.substr(0, 2));
        screen.Write(text.substr(2));
        EXPECT_EQ(RowText(screen, 0), "a\xC3\xA9z");
        EXPECT_EQ(screen.GetCell(0, 1).codepoint, U'é');
    }

    TEST(TerminalScreenTest, SgrSetsColoursAndAttributes) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        screen.Write(Escape("[1;31mR") + Escape("[0m") + Escape("[7mV") + Escape("[0;38;2;10;20;30;44mT") + Escape("[0mN"));

        const TerminalCell red = screen.GetCell(0, 0);
        EXPECT_TRUE((red.attributes & kTerminalAttrBold) != 0);
        EXPECT_FALSE(red.fg.isDefault);
        EXPECT_GT(red.fg.r, red.fg.g);
        EXPECT_GT(red.fg.r, red.fg.b);
        EXPECT_TRUE(red.bg.isDefault);

        const TerminalCell reversed = screen.GetCell(0, 1);
        EXPECT_TRUE((reversed.attributes & kTerminalAttrReverse) != 0);
        EXPECT_TRUE(reversed.fg.isDefault) << "the view swaps the colours, the screen only says reverse";

        const TerminalCell truecolor = screen.GetCell(0, 2);
        EXPECT_EQ(truecolor.fg, (TerminalColor{10, 20, 30, false}));
        EXPECT_FALSE(truecolor.bg.isDefault);
        EXPECT_GT(truecolor.bg.b, truecolor.bg.r);

        const TerminalCell plain = screen.GetCell(0, 3);
        EXPECT_EQ(plain.attributes, 0);
        EXPECT_TRUE(plain.fg.isDefault);
        EXPECT_TRUE(plain.bg.isDefault);
    }

    TEST(TerminalScreenTest, AWideCharacterTakesTwoCells) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        screen.Write("a\xE5\xA5\xBD"
                     "b");  // a, U+597D, b
        EXPECT_EQ(screen.GetCell(0, 1).codepoint, U'好');
        EXPECT_EQ(screen.GetCell(0, 1).width, 2);
        EXPECT_EQ(screen.GetCell(0, 2).width, 0);
        EXPECT_EQ(screen.GetCell(0, 3).codepoint, U'b');
        EXPECT_EQ(screen.GetCursor().col, 4);
    }

    TEST(TerminalScreenTest, TheCursorMovesAndHides) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        screen.Write(Escape("[3;5H"));
        EXPECT_EQ(screen.GetCursor().row, 2);
        EXPECT_EQ(screen.GetCursor().col, 4);
        EXPECT_TRUE(screen.GetCursor().visible);

        screen.Write(Escape("[?25l"));
        EXPECT_FALSE(screen.GetCursor().visible);
        screen.Write(Escape("[?25h"));
        EXPECT_TRUE(screen.GetCursor().visible);

        screen.Write(Escape("[?12l"));
        EXPECT_FALSE(screen.GetCursor().blink);
    }

    TEST(TerminalScreenTest, ClearScreenEmptiesTheCells) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        screen.Write("one\r\ntwo");
        screen.Write(Escape("[2J") + Escape("[H"));
        for (uint16_t row = 0; row < kRows; ++row) {
            EXPECT_EQ(RowText(screen, row), "") << "row " << row;
        }
        EXPECT_EQ(screen.GetCursor().row, 0);
    }

    TEST(TerminalScreenTest, AScreenShowsNoTextUntilACharacterIsOnItOrInTheScrollback) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        screen.Write("\x1b]0;a title\x07\x1b[2J\x1b[H   \x1b[44m \x1b[0m");
        screen.Resize(kRows - 1, kCols);
        EXPECT_TRUE(screen.ShowsNoText()) << "a title, a clear, blanks and a resize are no text";

        screen.Write("x");
        EXPECT_FALSE(screen.ShowsNoText());

        for (uint16_t i = 0; i < kRows; ++i) {
            screen.Write("\r\n");
        }
        ASSERT_GT(screen.GetScrollbackCount(), 0u);
        screen.Write("\x1b[2J");
        EXPECT_FALSE(screen.ShowsNoText()) << "what scrolled off was shown";
    }

    TEST(TerminalScreenTest, ABlankLineInTheScrollbackIsNoText) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        for (uint16_t i = 1; i < kRows; ++i) {
            screen.Write("\r\n");
        }
        // With the cursor on the last row a smaller screen pushes its first line out
        screen.Resize(kRows - 1, kCols);
        ASSERT_GT(screen.GetScrollbackCount(), 0u);
        EXPECT_TRUE(screen.ShowsNoText());
    }

    TEST(TerminalScreenTest, LinesThatScrollOffTheTopGoToTheScrollbackNewestFirst) {
        TerminalScreen screen(3, kCols, kScrollback);
        screen.Write("a\r\nb\r\nc\r\nd\r\ne");
        EXPECT_EQ(RowText(screen, 0), "c");
        EXPECT_EQ(RowText(screen, 2), "e");
        ASSERT_EQ(screen.GetScrollbackCount(), 2U);
        EXPECT_EQ(ScrollbackText(screen, 0), "b");
        EXPECT_EQ(ScrollbackText(screen, 1), "a");
        EXPECT_TRUE(screen.GetScrollbackRow(2).empty());
    }

    TEST(TerminalScreenTest, AFullScrollbackDropsTheOldestLine) {
        TerminalScreen screen(3, kCols, 2);
        screen.Write("a\r\nb\r\nc\r\nd\r\ne\r\nf");
        ASSERT_EQ(screen.GetScrollbackCount(), 2U);
        EXPECT_EQ(screen.GetScrollbackCapacity(), 2U);
        EXPECT_EQ(ScrollbackText(screen, 0), "c");
        EXPECT_EQ(ScrollbackText(screen, 1), "b");
    }

    TEST(TerminalScreenTest, ScrollbackKeepsTheColoursOfItsLines) {
        TerminalScreen screen(2, kCols, kScrollback);
        screen.Write(Escape("[38;2;1;2;3mx") + Escape("[0m\r\n\r\n\r\n"));
        ASSERT_GE(screen.GetScrollbackCount(), 1U);
        const Span<const TerminalCell> row = screen.GetScrollbackRow(screen.GetScrollbackCount() - 1);
        ASSERT_FALSE(row.empty());
        EXPECT_EQ(row[0].codepoint, U'x');
        EXPECT_EQ(row[0].fg, (TerminalColor{1, 2, 3, false}));
        EXPECT_TRUE(row[1].fg.isDefault);
    }

    TEST(TerminalScreenTest, ShrinkingThenGrowingTheScreenMovesLinesThroughTheScrollback) {
        TerminalScreen screen(4, kCols, kScrollback);
        screen.Write("1\r\n2\r\n3\r\n4");

        screen.Resize(2, kCols);
        EXPECT_EQ(screen.GetRows(), 2);
        EXPECT_EQ(RowText(screen, 0), "3");
        EXPECT_EQ(RowText(screen, 1), "4");
        ASSERT_EQ(screen.GetScrollbackCount(), 2U);
        EXPECT_EQ(ScrollbackText(screen, 0), "2");
        EXPECT_EQ(ScrollbackText(screen, 1), "1");

        screen.Resize(4, kCols);
        EXPECT_EQ(screen.GetScrollbackCount(), 0U);
        EXPECT_EQ(RowText(screen, 0), "1");
        EXPECT_EQ(RowText(screen, 1), "2");
        EXPECT_EQ(RowText(screen, 2), "3");
        EXPECT_EQ(RowText(screen, 3), "4");
        EXPECT_EQ(screen.GetCursor().row, 3);
    }

    TEST(TerminalScreenTest, AWriteThatChangesOneRowBumpsThatRowsRevisionOnly) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        screen.Write("a\r\nb\r\nc");
        uint64_t before[kRows];
        for (uint16_t row = 0; row < kRows; ++row) {
            before[row] = screen.GetRowRevision(row);
        }
        const uint64_t screenBefore = screen.GetScreenRevision();

        screen.Write("d");  // row 2 only

        EXPECT_EQ(screen.GetRowRevision(0), before[0]);
        EXPECT_EQ(screen.GetRowRevision(1), before[1]);
        EXPECT_GT(screen.GetRowRevision(2), before[2]);
        EXPECT_EQ(screen.GetRowRevision(3), before[3]);
        EXPECT_GT(screen.GetScreenRevision(), screenBefore);

        const uint64_t quiet = screen.GetScreenRevision();
        screen.Write("");
        EXPECT_EQ(screen.GetScreenRevision(), quiet);
    }

    TEST(TerminalScreenTest, AScrollBumpsEveryRowItMovedAndAResizeBumpsAll) {
        TerminalScreen screen(3, kCols, kScrollback);
        screen.Write("a\r\nb\r\nc");
        uint64_t before[3];
        for (uint16_t row = 0; row < 3; ++row) {
            before[row] = screen.GetRowRevision(row);
        }
        const uint64_t scrollbackBefore = screen.GetScrollbackRevision();
        screen.Write("\r\nd");
        for (uint16_t row = 0; row < 3; ++row) {
            EXPECT_GT(screen.GetRowRevision(row), before[row]) << "row " << row;
        }
        EXPECT_GT(screen.GetScrollbackRevision(), scrollbackBefore);

        const uint64_t afterScroll = screen.GetRowRevision(0);
        screen.Resize(3, kCols + 4);
        for (uint16_t row = 0; row < 3; ++row) {
            EXPECT_GT(screen.GetRowRevision(row), afterScroll) << "row " << row;
        }
    }

    TEST(TerminalScreenTest, TheCursorReportReachesTheOutputHandler) {
        Probe probe;
        probe.screen.Write("ab");
        probe.screen.Write(Escape("[6n"));
        EXPECT_EQ(probe.Take(), Escape("[1;3R"));
    }

    TEST(TerminalScreenTest, KeysBecomeTheBytesAProgramExpects) {
        Probe probe;
        probe.screen.SendKey(TerminalKey::Up);
        EXPECT_EQ(probe.Take(), Escape("[A"));

        probe.screen.Write(Escape("[?1h"));
        probe.screen.SendKey(TerminalKey::Up);
        EXPECT_EQ(probe.Take(), Escape("OA"));
        probe.screen.Write(Escape("[?1l"));

        probe.screen.SendText("c", kTerminalModCtrl);
        EXPECT_EQ(probe.Take(), "\x03");
        probe.screen.SendKey(TerminalKey::Enter);
        EXPECT_EQ(probe.Take(), "\r");
        probe.screen.SendKey(TerminalKey::Backspace);
        EXPECT_EQ(probe.Take(), "\x7f");
        probe.screen.SendKey(TerminalKey::F5);
        EXPECT_EQ(probe.Take(), Escape("[15~"));
        probe.screen.SendKey(TerminalKey::F1);
        EXPECT_EQ(probe.Take(), Escape("OP"));
        probe.screen.SendKey(TerminalKey::Delete, kTerminalModCtrl);
        EXPECT_EQ(probe.Take(), Escape("[3;5~"));
        probe.screen.SendText("x", kTerminalModAlt);
        EXPECT_EQ(probe.Take(), Escape("x"));
        probe.screen.SendText("h\xC3\xA9");
        EXPECT_EQ(probe.Take(), "h\xC3\xA9");
    }

    TEST(TerminalScreenTest, TheMouseIsReportedAsTheProgramAskedForIt) {
        Probe probe;
        probe.screen.Write(Escape("[?1000h") + Escape("[?1006h"));
        EXPECT_EQ(probe.screen.GetMouseMode(), TerminalMouseMode::Click);

        EXPECT_TRUE(probe.screen.SendMouseButton(1, 2, TerminalMouseButton::Left, true));
        EXPECT_EQ(probe.Take(), Escape("[<0;3;2M"));
        EXPECT_FALSE(probe.screen.SendMouseMove(2, 5)) << "mode 1000 has no drag";
        EXPECT_TRUE(probe.screen.SendMouseButton(2, 5, TerminalMouseButton::Left, false));
        EXPECT_EQ(probe.Take(), Escape("[<0;6;3m"));

        EXPECT_TRUE(probe.screen.SendMouseButton(0, 0, TerminalMouseButton::WheelUp, true));
        EXPECT_TRUE(probe.screen.SendMouseButton(0, 0, TerminalMouseButton::WheelDown, true, kTerminalModCtrl));
        EXPECT_EQ(probe.Take(), Escape("[<64;1;1M") + Escape("[<81;1;1M"));

        // A cell outside the screen is its last one
        EXPECT_TRUE(probe.screen.SendMouseButton(100, 100, TerminalMouseButton::Right, true));
        EXPECT_TRUE(probe.screen.SendMouseButton(100, 100, TerminalMouseButton::Right, false));
        EXPECT_EQ(probe.Take(), Escape("[<2;12;4M") + Escape("[<2;12;4m"));
    }

    TEST(TerminalScreenTest, DragAndMotionAreReportedUnderTheirModes) {
        Probe probe;
        probe.screen.Write(Escape("[?1002h") + Escape("[?1006h"));
        EXPECT_EQ(probe.screen.GetMouseMode(), TerminalMouseMode::Drag);
        EXPECT_FALSE(probe.screen.SendMouseMove(1, 1)) << "no button is down";
        probe.screen.SendMouseButton(1, 1, TerminalMouseButton::Left, true);
        probe.Take();
        EXPECT_TRUE(probe.screen.SendMouseMove(1, 3));
        EXPECT_EQ(probe.Take(), Escape("[<32;4;2M"));
        probe.screen.SendMouseButton(1, 3, TerminalMouseButton::Left, false);
        probe.Take();

        probe.screen.Write(Escape("[?1003h"));
        EXPECT_EQ(probe.screen.GetMouseMode(), TerminalMouseMode::Move);
        EXPECT_TRUE(probe.screen.SendMouseMove(2, 2));
        EXPECT_EQ(probe.Take(), Escape("[<35;3;3M"));
    }

    TEST(TerminalScreenTest, WithoutSgrTheMouseIsTheX10Report) {
        Probe probe;
        probe.screen.Write(Escape("[?1000h"));
        probe.screen.SendMouseButton(1, 2, TerminalMouseButton::Left, true);
        probe.screen.SendMouseButton(1, 2, TerminalMouseButton::Left, false);
        // Each number is a byte offset by 32: the button (3 is a release), then column and row from 1
        EXPECT_EQ(probe.Take(), Escape("[M #\"") + Escape("[M##\""));
    }

    TEST(TerminalScreenTest, NothingIsSentWithNoMouseModeOrAfterAReset) {
        Probe probe;
        EXPECT_EQ(probe.screen.GetMouseMode(), TerminalMouseMode::Off);
        EXPECT_FALSE(probe.screen.SendMouseButton(1, 1, TerminalMouseButton::Left, true));
        EXPECT_FALSE(probe.screen.SendMouseButton(1, 1, TerminalMouseButton::Left, false));
        EXPECT_FALSE(probe.screen.SendMouseButton(1, 1, TerminalMouseButton::WheelUp, true));

        probe.screen.Write(Escape("[?1003h") + Escape("[?1006h") + Escape("c"));
        EXPECT_FALSE(probe.screen.SendMouseMove(2, 2));
        EXPECT_FALSE(probe.screen.SendMouseButton(2, 2, TerminalMouseButton::WheelUp, true));
        EXPECT_EQ(probe.Take(), "");

        probe.screen.Write(Escape("[?1000h") + Escape("[?1000l"));
        EXPECT_EQ(probe.screen.GetMouseMode(), TerminalMouseMode::Off);
    }

    TEST(TerminalScreenTest, APasteIsBracketedOnlyAfterTheProgramAsked) {
        Probe probe;
        probe.screen.Paste("a\nb\r\nc");
        EXPECT_EQ(probe.Take(), "a\rb\rc");

        probe.screen.Write(Escape("[?2004h"));
        probe.screen.Paste("a\nb");
        EXPECT_EQ(probe.Take(), Escape("[200~") + "a\rb" + Escape("[201~"));

        probe.screen.Write(Escape("[?2004l"));
        probe.screen.Paste("a");
        EXPECT_EQ(probe.Take(), "a");
    }

    TEST(TerminalScreenTest, AskingForTheBracketedPasteModeSendsNothing) {
        Probe probe;
        EXPECT_FALSE(probe.screen.IsBracketedPaste());
        probe.screen.Write(Escape("[?2004h"));
        EXPECT_TRUE(probe.screen.IsBracketedPaste());
        // A reset of the terminal ends the mode too
        probe.screen.Write(Escape("c"));
        EXPECT_FALSE(probe.screen.IsBracketedPaste());
        EXPECT_EQ(probe.Take(), "");
    }

    TEST(TerminalScreenTest, APasteCannotEndItsOwnBracketOrRunAsKeys) {
        Probe probe;
        probe.screen.Write(Escape("[?2004h"));
        probe.screen.Paste(Escape("[201~") + "rm\x03\x7f\ttab\xC3\xA9");
        EXPECT_EQ(probe.Take(), Escape("[200~") + "[201~rm\ttab\xC3\xA9" + Escape("[201~"));
    }

    TEST(TerminalScreenTest, TheAlternateScreenLeavesTheScrollbackAlone) {
        TerminalScreen screen(3, kCols, kScrollback);
        screen.Write("a\r\nb\r\nc\r\nd");
        ASSERT_EQ(screen.GetScrollbackCount(), 1U);
        EXPECT_FALSE(screen.IsAlternateScreen());

        screen.Write(Escape("[?1049h"));
        EXPECT_TRUE(screen.IsAlternateScreen());
        EXPECT_EQ(RowText(screen, 0), "");
        screen.Write("x\r\ny\r\nz\r\nw\r\nv");
        EXPECT_EQ(screen.GetScrollbackCount(), 1U);

        screen.Write(Escape("[?1049l"));
        EXPECT_FALSE(screen.IsAlternateScreen());
        EXPECT_EQ(RowText(screen, 0), "b");
        EXPECT_EQ(RowText(screen, 2), "d");
        EXPECT_EQ(screen.GetScrollbackCount(), 1U);
    }

    TEST(TerminalScreenTest, AnOscTitleIsKeptOnceComplete) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        EXPECT_TRUE(screen.GetTitle().empty());
        screen.Write(Escape("]2;my ") + "ti");
        EXPECT_TRUE(screen.GetTitle().empty()) << "not complete yet";
        screen.Write("tle\x07");
        EXPECT_EQ(screen.GetTitle(), "my title");
    }

    TEST(TerminalScreenTest, TheScreenReportsABadRowAsEmpty) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        EXPECT_EQ(screen.GetCell(kRows, 0), TerminalCell{});
        EXPECT_EQ(screen.GetCell(0, kCols), TerminalCell{});
        EXPECT_EQ(screen.GetRowRevision(kRows), 0U);
        Vector<TerminalCell> cells(kCols);
        screen.CopyRow(kRows, Span<TerminalCell>{cells.data(), cells.size()});
    }

    TEST(TerminalScreenTest, CopyRowFillsAsManyCellsAsTheSpanHolds) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        screen.Write("abcdef");
        Vector<TerminalCell> cells(3);
        screen.CopyRow(0, Span<TerminalCell>{cells.data(), cells.size()});
        EXPECT_EQ(cells[0].codepoint, U'a');
        EXPECT_EQ(cells[2].codepoint, U'c');

        Vector<TerminalCell> wide(kCols + 5);
        screen.CopyRow(0, Span<TerminalCell>{wide.data(), wide.size()});
        EXPECT_EQ(wide[5].codepoint, U'f');
        EXPECT_EQ(wide[kCols - 1].codepoint, 0U);
    }

    TEST(TerminalScreenTest, ASteadyWriteAndCopyAllocateNothing) {
        TerminalScreen screen(kRows, kCols, kScrollback);
        Vector<TerminalCell> cells(kCols);
        const Span<TerminalCell> row{cells.data(), cells.size()};
        screen.Write("a\r\nb\r\nc\r\nd\r\ne\r\nf\r\n");
        const String line = Escape("[1;32mhello world\r\n");
        ExpectNoAllocations([&] {
            for (int i = 0; i < 20; ++i) {
                screen.Write(line);
                for (uint16_t y = 0; y < kRows; ++y) {
                    screen.CopyRow(y, row);
                }
                screen.SendKey(TerminalKey::Up);
            }
        });
    }

}  // namespace BECore::Tests
