#include <Common/AllocCheck.h>
#include <Widgets/Terminal/TerminalScreen.h>
#include <Widgets/Terminal/TerminalView.h>

namespace BECore::Tests {

    namespace {

        constexpr uint16_t kRows = 4;
        constexpr uint16_t kCols = 12;
        constexpr uint32_t kScrollback = 16;

        StringView RunText(const TerminalRowView& row, const TerminalRun& run) {
            return row.text.substr(run.textOffset, run.textBytes);
        }

        struct Fixture {
            TerminalScreen screen{kRows, kCols, kScrollback};
            TerminalView view;

            /// Updates the view and returns how many rows it built again
            uint32_t Refresh(uint32_t scrollOffset = 0) {
                view.Update(screen, scrollOffset);
                return view.GetRebuiltRowCount();
            }
        };

    }  // namespace

    TEST(TerminalViewTest, AdjacentCellsOfOneLookMergeIntoOneRun) {
        Fixture fixture;
        fixture.screen.Write("hello");
        fixture.Refresh();

        const TerminalRowView row = fixture.view.GetRow(0);
        ASSERT_EQ(row.runs.size(), 1U);
        EXPECT_EQ(row.runs[0].col, 0U);
        EXPECT_EQ(row.runs[0].cellCount, 5U);
        EXPECT_EQ(RunText(row, row.runs[0]), "hello");
        EXPECT_EQ(fixture.view.GetRow(1).runs.size(), 0U);
    }

    TEST(TerminalViewTest, ColourAndAttributeChangesSplitRuns) {
        Fixture fixture;
        fixture.screen.Write("ab\x1b[31mcd\x1b[1mef\x1b[0mg");
        fixture.Refresh();

        const TerminalRowView row = fixture.view.GetRow(0);
        ASSERT_EQ(row.runs.size(), 4U);
        EXPECT_EQ(RunText(row, row.runs[0]), "ab");
        EXPECT_EQ(row.runs[0].fg.source, TerminalPaintSource::DefaultForeground);
        EXPECT_EQ(RunText(row, row.runs[1]), "cd");
        EXPECT_EQ(row.runs[1].fg.source, TerminalPaintSource::Rgb);
        EXPECT_EQ(row.runs[1].col, 2U);
        EXPECT_EQ(RunText(row, row.runs[2]), "ef");
        EXPECT_NE(row.runs[2].attributes & kTerminalAttrBold, 0);
        EXPECT_EQ(RunText(row, row.runs[3]), "g");
        EXPECT_EQ(row.runs[3].attributes, 0);
    }

    TEST(TerminalViewTest, ABlankOnTheDefaultBackgroundMakesNoRun) {
        Fixture fixture;
        fixture.screen.Write("a  b\x1b[44m  \x1b[0m");
        fixture.Refresh();

        const TerminalRowView row = fixture.view.GetRow(0);
        ASSERT_EQ(row.runs.size(), 3U);
        EXPECT_EQ(row.runs[0].col, 0U);
        EXPECT_EQ(row.runs[1].col, 3U);
        EXPECT_EQ(row.runs[2].col, 4U);
        EXPECT_EQ(RunText(row, row.runs[2]), "  ");
        EXPECT_EQ(row.runs[2].bg.source, TerminalPaintSource::Rgb);
    }

    TEST(TerminalViewTest, ReverseSwapsTheColoursAlsoOfTheDefaults) {
        Fixture fixture;
        fixture.screen.Write("\x1b[7mx\x1b[0m");
        fixture.Refresh();

        const TerminalRowView row = fixture.view.GetRow(0);
        ASSERT_EQ(row.runs.size(), 1U);
        EXPECT_EQ(row.runs[0].fg.source, TerminalPaintSource::DefaultBackground);
        EXPECT_EQ(row.runs[0].bg.source, TerminalPaintSource::DefaultForeground);
        EXPECT_EQ(row.runs[0].attributes & kTerminalAttrReverse, 0);
    }

    TEST(TerminalViewTest, AWideCharacterTakesTwoCellsOfTheRun) {
        Fixture fixture;
        fixture.screen.Write("a\xe4\xb8\xad"
                             "b");
        fixture.Refresh();

        const TerminalRowView row = fixture.view.GetRow(0);
        ASSERT_EQ(row.runs.size(), 1U);
        EXPECT_EQ(row.runs[0].cellCount, 4U);
        EXPECT_EQ(RunText(row, row.runs[0]), "a\xe4\xb8\xad"
                                             "b");
    }

    TEST(TerminalViewTest, ASecondUpdateWithNothingWrittenRebuildsNothingAndAllocatesNothing) {
        Fixture fixture;
        fixture.screen.Write("one\r\ntwo\x1b[32m green");
        EXPECT_EQ(fixture.Refresh(), kRows);

        ExpectNoAllocations([&] { EXPECT_EQ(fixture.Refresh(), 0U); });
    }

    TEST(TerminalViewTest, OneChangedRowRebuildsOneRow) {
        Fixture fixture;
        fixture.screen.Write("one\r\ntwo");
        fixture.Refresh();

        fixture.screen.Write("\x1b[4;1Hx");
        EXPECT_EQ(fixture.Refresh(), 1U);
        EXPECT_EQ(RunText(fixture.view.GetRow(3), fixture.view.GetRow(3).runs[0]), "x");
    }

    TEST(TerminalViewTest, AResizeRebuildsEveryRow) {
        Fixture fixture;
        fixture.screen.Write("one");
        fixture.Refresh();

        fixture.screen.Resize(kRows + 1, kCols + 3);
        EXPECT_EQ(fixture.Refresh(), kRows + 1U);
        EXPECT_EQ(fixture.view.GetRowCount(), kRows + 1U);
        EXPECT_EQ(fixture.Refresh(), 0U);
    }

    TEST(TerminalViewTest, ScrolledUpRowsComeFromTheScrollback) {
        Fixture fixture;
        fixture.screen.Write("l1\r\nl2\r\nl3\r\nl4\r\nl5\r\nl6");
        ASSERT_EQ(fixture.screen.GetScrollbackCount(), 2U);
        fixture.Refresh();
        EXPECT_EQ(RunText(fixture.view.GetRow(0), fixture.view.GetRow(0).runs[0]), "l3");

        EXPECT_EQ(fixture.Refresh(1), kRows);
        EXPECT_EQ(fixture.view.GetScrollOffset(), 1U);
        EXPECT_EQ(RunText(fixture.view.GetRow(0), fixture.view.GetRow(0).runs[0]), "l2");
        EXPECT_EQ(RunText(fixture.view.GetRow(1), fixture.view.GetRow(1).runs[0]), "l3");
        EXPECT_EQ(RunText(fixture.view.GetRow(3), fixture.view.GetRow(3).runs[0]), "l5");

        EXPECT_EQ(fixture.Refresh(2), kRows);
        EXPECT_EQ(RunText(fixture.view.GetRow(0), fixture.view.GetRow(0).runs[0]), "l1");
        EXPECT_EQ(RunText(fixture.view.GetRow(1), fixture.view.GetRow(1).runs[0]), "l2");

        EXPECT_EQ(fixture.Refresh(2), 0U);
    }

    TEST(TerminalViewTest, TheScrollOffsetIsClampedToTheScrollback) {
        Fixture fixture;
        fixture.screen.Write("l1\r\nl2\r\nl3\r\nl4\r\nl5");
        ASSERT_EQ(fixture.screen.GetScrollbackCount(), 1U);

        fixture.Refresh(50);
        EXPECT_EQ(fixture.view.GetScrollOffset(), 1U);
        EXPECT_EQ(fixture.Refresh(1), 0U);
    }

    TEST(TerminalViewTest, TheAlternateScreenShowsNoScrollback) {
        Fixture fixture;
        fixture.screen.Write("l1\r\nl2\r\nl3\r\nl4\r\nl5\x1b[?1049h");
        ASSERT_TRUE(fixture.screen.IsAlternateScreen());
        ASSERT_GT(fixture.screen.GetScrollbackCount(), 0U);

        fixture.Refresh(1);
        EXPECT_EQ(fixture.view.GetScrollOffset(), 0U);
    }

    TEST(TerminalViewTest, TheCursorIsHiddenWhileScrolledUp) {
        Fixture fixture;
        fixture.screen.Write("l1\r\nl2\r\nl3\r\nl4\r\nl5");
        fixture.Refresh();
        EXPECT_TRUE(fixture.view.GetCursor().visible);
        EXPECT_EQ(fixture.view.GetCursor().row, 3U);
        EXPECT_EQ(fixture.view.GetCursor().col, 2U);

        fixture.Refresh(1);
        EXPECT_FALSE(fixture.view.GetCursor().visible);

        fixture.Refresh(0);
        fixture.screen.Write("\x1b[?25l");
        fixture.Refresh();
        EXPECT_FALSE(fixture.view.GetCursor().visible);
    }

    TEST(TerminalViewTest, AnotherScreenIsShownAnew) {
        Fixture first;
        Fixture second;
        first.screen.Write("aaa");
        second.screen.Write("bbb");
        first.view.Update(first.screen, 0);
        first.view.Update(second.screen, 0);

        EXPECT_EQ(first.view.GetRebuiltRowCount(), kRows);
        EXPECT_EQ(RunText(first.view.GetRow(0), first.view.GetRow(0).runs[0]), "bbb");
    }

}  // namespace BECore::Tests
