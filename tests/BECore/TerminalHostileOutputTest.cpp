#include <BECore/Text/Utf8.h>
#include <Common/Printers.h>
#include <Widgets/Terminal/TerminalScreen.h>

namespace BECore::Tests {

    namespace {

        constexpr uint16_t kRows = 4;
        constexpr uint16_t kCols = 12;

        /// Far past the title bound, so a read beyond the written bytes lands in the filler
        constexpr size_t kForeignBytes = 8 * kTerminalTitleBytes;
        constexpr char kForeign = 'Z';

        /// The characters of a row, a blank for an empty cell, without the trailing blanks
        String HostileRowText(const TerminalScreen& screen, uint16_t row) {
            String text;
            for (uint16_t col = 0; col < screen.GetCols(); ++col) {
                const TerminalCell cell = screen.GetCell(row, col);
                if (cell.width != 0) {
                    Utf8::Append(text, cell.codepoint == 0 ? U' ' : cell.codepoint);
                }
            }
            while (!text.empty() && text.back() == ' ') {
                text.pop_back();
            }
            return text;
        }

        /// Writes exactly @p bytes out of a larger buffer, so a read past them shows without a sanitizer
        void WriteBeforeForeignMemory(TerminalScreen& screen, StringView bytes) {
            String buffer(bytes.data(), bytes.size());
            buffer.append(kForeignBytes, kForeign);
            screen.Write(StringView{buffer.data(), bytes.size()});
        }

        /// The screen still takes text, a line break and a cursor move
        void ExpectStillWorks(TerminalScreen& screen) {
            screen.Write("\x1b[m\x1b[2J\x1b[Hok\r\nnext\x1b[3;4HX");
            EXPECT_EQ(HostileRowText(screen, 0), "ok");
            EXPECT_EQ(HostileRowText(screen, 1), "next");
            EXPECT_EQ(screen.GetCell(2, 3).codepoint, U'X');
            EXPECT_EQ(screen.GetCursor().row, 2);
            EXPECT_EQ(screen.GetCursor().col, 4);
        }

        void ExpectCursorInside(const TerminalScreen& screen) {
            EXPECT_LT(screen.GetCursor().row, screen.GetRows());
            EXPECT_LT(screen.GetCursor().col, screen.GetCols());
        }

    }  // namespace

    TEST(TerminalHostileOutputTest, ACsiWithMoreParametersThanTheParserKeepsIsHarmless) {
        for (const int parameters : {17, 64, 1000}) {
            for (const char separator : {';', ':'}) {
                SCOPED_TRACE(testing::Message() << parameters << " parameters, separated by " << separator);
                TerminalScreen screen(kRows, kCols, 0);
                String sequence = "\x1b[";
                for (int i = 1; i < parameters; ++i) {
                    sequence.push_back('1');
                    sequence.push_back(separator);
                }
                sequence += "1m";
                screen.Write(StringView{sequence});
                ExpectStillWorks(screen);
            }
        }
    }

    TEST(TerminalHostileOutputTest, RepeatWithNothingToRepeatReturns) {
        TerminalScreen fresh(kRows, kCols, 0);
        fresh.Write("\x1b[b");
        ExpectStillWorks(fresh);

        TerminalScreen marked(kRows, kCols, 0);
        marked.Write("\x1b[2;5H\xCC\x81\x1b[b");
        ExpectStillWorks(marked);
    }

    TEST(TerminalHostileOutputTest, RepeatOfAWideCharacterStopsBeforeTheEndOfTheRow) {
        TerminalScreen screen(kRows, kCols, 0);
        screen.Write("a\xE6\x97\xA5\x1b[200b");  // a, U+65E5, REP
        EXPECT_EQ(screen.GetCell(0, 9).codepoint, U'日');
        EXPECT_EQ(screen.GetCell(0, kCols - 1).codepoint, 0U);
        ExpectCursorInside(screen);
        ExpectStillWorks(screen);
    }

    TEST(TerminalHostileOutputTest, AWideCharacterOnAOneColumnScreenIsHarmless) {
        TerminalScreen screen(2, 1, 0);
        screen.Write("\xE6\x97\xA5");
        ExpectCursorInside(screen);
        screen.Write("\r\na");
        EXPECT_EQ(screen.GetCell(screen.GetCursor().row, 0).codepoint, U'a');
    }

    TEST(TerminalHostileOutputTest, AFloodOfCombiningMarksLeavesTheGlyphAsItWas) {
        TerminalScreen screen(kRows, kCols, 0);
        screen.Write("e");
        String marks;
        for (int i = 0; i < 64; ++i) {
            marks += "\xCC\x81";  // U+0301, combining acute
        }
        for (int i = 0; i < 200; ++i) {
            screen.Write(StringView{marks});
        }
        EXPECT_EQ(screen.GetCell(0, 0).codepoint, U'e');
        EXPECT_EQ(screen.GetCursor().col, 1);

        screen.Write("\x1b[bx");  // REP draws the kept glyph again
        EXPECT_EQ(HostileRowText(screen, 0), "eex");
        ExpectStillWorks(screen);
    }

    TEST(TerminalHostileOutputTest, ACursorShapeRestoredWithoutASaveIsReportedAsABlock) {
        TerminalScreen screen(kRows, kCols, 0);
        String sent;
        screen.SetOutputHandler([&sent](StringView bytes) { sent.append(bytes.data(), bytes.size()); });
        screen.Write("\x1b"
                     "8"
                     "\x1bP$q q\x1b\\");
        EXPECT_EQ(StringView{sent}, StringView{"\x1bP1$r2 q\x1b\\"});
    }

    TEST(TerminalHostileOutputTest, ACursorRestoredAfterTheScreenShrankIsInside) {
        TerminalScreen screen(8, 20, 0);
        screen.Write("\x1b[8;20H\x1b"
                     "7");
        screen.Resize(kRows, 10);
        screen.Write("\x1b"
                     "8");
        ASSERT_LT(screen.GetCursor().row, screen.GetRows());
        ASSERT_LT(screen.GetCursor().col, screen.GetCols());

        screen.Write("0123456789A");  // one character past the corner, then a whole row
        EXPECT_EQ(HostileRowText(screen, kRows - 2), "         0");
        EXPECT_EQ(HostileRowText(screen, kRows - 1), "123456789A");
    }

    TEST(TerminalHostileOutputTest, AStringCutByAnIncompleteCharacterReadsNothingForeign) {
        TerminalScreen screen(kRows, kCols, 0);
        WriteBeforeForeignMemory(screen, "\x1b]0;x\x1b");
        WriteBeforeForeignMemory(screen, "\xC3");
        EXPECT_EQ(screen.GetTitle().find(kForeign), StringView::npos);
        ExpectStillWorks(screen);
    }

    TEST(TerminalHostileOutputTest, AStringWhoseWriteEndsAfterAnEscapeAndAControlReadsNothingForeign) {
        TerminalScreen screen(kRows, kCols, 0);
        WriteBeforeForeignMemory(screen, "\x1b]0;x\x1b\n");
        WriteBeforeForeignMemory(screen, "\x1b\\");
        ASSERT_FALSE(screen.GetTitle().empty());
        EXPECT_EQ(screen.GetTitle().front(), 'x');
        EXPECT_EQ(screen.GetTitle().find(kForeign), StringView::npos);
        ExpectStillWorks(screen);
    }

    TEST(TerminalHostileOutputTest, ALongTitleIsCutAtTheBound) {
        TerminalScreen screen(kRows, kCols, 0);
        String sequence = "\x1b]0;";
        sequence.append(100000, 't');
        sequence.push_back('\x07');
        screen.Write(StringView{sequence});
        EXPECT_EQ(screen.GetTitle().size(), kTerminalTitleBytes);
    }

    TEST(TerminalHostileOutputTest, ATitleWithNoEndStaysBoundedAndALaterOneReplacesIt) {
        TerminalScreen screen(kRows, kCols, 0);
        screen.Write("\x1b]0;");
        const String chunk(kTerminalTitleBytes / 3, 't');
        for (int i = 0; i < 300; ++i) {
            screen.Write(StringView{chunk});
        }
        screen.Write("\x07");
        EXPECT_EQ(screen.GetTitle().size(), kTerminalTitleBytes);

        screen.Write("\x1b]2;next\x07");
        EXPECT_EQ(screen.GetTitle(), StringView{"next"});
    }

    TEST(TerminalHostileOutputTest, ATitleIsNotCutInsideACharacter) {
        TerminalScreen screen(kRows, kCols, 0);
        String sequence = "\x1b]0;a";
        for (size_t i = 0; i < kTerminalTitleBytes; ++i) {
            sequence += "\xC3\xA9";  // e acute
        }
        sequence.push_back('\x07');
        screen.Write(StringView{sequence});

        // The bound is even, so after the one ASCII byte it falls inside a character
        const StringView title = screen.GetTitle();
        ASSERT_EQ(title.size(), kTerminalTitleBytes - 1);
        EXPECT_EQ(title.substr(title.size() - 2), StringView{"\xC3\xA9"});
    }

    TEST(TerminalHostileOutputTest, AScrollRegionThatNoLongerFitsIsDropped) {
        TerminalScreen screen(10, 20, 0);
        screen.Write("\x1b[8;10r\x1b[?69h\x1b[15;20s");
        screen.Resize(kRows, 10);
        screen.Write("\x1b[Ha\r\nb\r\nc\r\nd\x1b[2S");
        EXPECT_EQ(HostileRowText(screen, 0), "c");
        EXPECT_EQ(HostileRowText(screen, 1), "d");
        EXPECT_EQ(HostileRowText(screen, 2), "");
    }

    TEST(TerminalHostileOutputTest, ADoubleWidthRowOfAOneColumnScreenKeepsTheCursorInside) {
        TerminalScreen screen(kRows, 1, 0);
        screen.Write("\x1b#6\x1b[m");
        EXPECT_EQ(screen.GetCursor().col, 0);
        screen.Write("ab");
        ExpectCursorInside(screen);
    }

    TEST(TerminalHostileOutputTest, AC1ControlWrittenInUtf8TakesNoColumn) {
        TerminalScreen screen(kRows, kCols, 0);
        screen.Write("\xC2\x8D");
        EXPECT_EQ(screen.GetCursor().col, 0);
        ExpectStillWorks(screen);
    }

    TEST(TerminalHostileOutputTest, AStatusRequestWithBytesPastAsciiIsRefused) {
        TerminalScreen screen(kRows, kCols, 0);
        String sent;
        screen.SetOutputHandler([&sent](StringView bytes) { sent.append(bytes.data(), bytes.size()); });
        screen.Write("\x1bP$q\xC3\xA9\x1b\\");
        EXPECT_EQ(StringView{sent}, StringView{"\x1bP0$r\x1b\\"});
    }

    TEST(TerminalHostileOutputTest, ANumberTooLargeForTheParserDoesNotWrap) {
        TerminalScreen screen(kRows, kCols, 0);
        screen.Write("\x1b[4294967297C");  // 1 when the number wraps at 32 bits
        EXPECT_EQ(screen.GetCursor().col, kCols - 1);

        screen.Write("\x1b]4294967296;evil\x07");  // OSC 0, the title, when it wraps
        EXPECT_EQ(screen.GetTitle(), StringView{""});
    }

}  // namespace BECore::Tests
