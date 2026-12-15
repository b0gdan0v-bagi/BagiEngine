#include <Common/Printers.h>
#include <Widgets/Console/ConsoleLogView.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTime = "12:34:56.789";
        constexpr StringView kChessFile = "a/src/Chess/Game/X.cpp";
        constexpr StringView kVulkanFile = "a/src/Modules/Vulkan/src/X.cpp";

        void AddLine(LogHistory& history, LogLevel level, StringView message, StringView file = {}) {
            const LogSite site{file.empty() ? nullptr : file.data(), file.empty() ? 0U : 1U};
            history.Add(level, message, site, kTime);
        }

        /// The messages of the rows, joined by '|'
        String Rows(const LogHistory& history, const ConsoleLogView& view) {
            String text;
            for (const uint32_t row : view.GetRows()) {
                if (!text.empty()) {
                    text += "|";
                }
                text += history.At(row).message;
            }
            return text;
        }

        uint16_t CategoryOf(const LogHistory& history, StringView name) {
            for (size_t i = 0; i < history.GetCategoryCount(); ++i) {
                if (history.GetCategoryName(i) == name) {
                    return static_cast<uint16_t>(i);
                }
            }
            return kMaxLogCategories;
        }

        String Title(const LogHistory& history) {
            String title;
            FormatConsoleTitle(history, title);
            return title;
        }

        /// What a view that has seen nothing before lists
        String FreshRows(const LogHistory& history, const ConsoleLogFilter& filter) {
            ConsoleLogView fresh;
            fresh.Update(history, filter, false);
            return Rows(history, fresh);
        }

        LogHistory MakeHistory() {
            LogHistory history(16);
            AddLine(history, LogLevel::Debug, "Texture loaded", kVulkanFile);
            AddLine(history, LogLevel::Info, "Move played", kChessFile);
            AddLine(history, LogLevel::Warning, "texture missing", kVulkanFile);
            AddLine(history, LogLevel::Error, "Bad move", kChessFile);
            return history;
        }

    }  // namespace

    TEST(ConsoleLogViewTest, AnEmptyFilterListsEveryLine) {
        const LogHistory history = MakeHistory();
        ConsoleLogView view;
        view.Update(history, ConsoleLogFilter{}, false);
        EXPECT_EQ(Rows(history, view), "Texture loaded|Move played|texture missing|Bad move");
    }

    TEST(ConsoleLogViewTest, TheLevelMaskHidesTheLevelsThatAreOff) {
        const LogHistory history = MakeHistory();
        ConsoleLogFilter filter;
        filter.levelMask = LogLevelBit(LogLevel::Warning) | LogLevelBit(LogLevel::Error);
        ConsoleLogView view;
        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "texture missing|Bad move");

        filter.levelMask = 0;
        ++filter.revision;
        view.Update(history, filter, false);
        EXPECT_TRUE(view.GetRows().empty());
    }

    TEST(ConsoleLogViewTest, TheCategoryKeepsOnlyItsLines) {
        const LogHistory history = MakeHistory();
        ConsoleLogFilter filter;
        filter.category = CategoryOf(history, "Chess");
        ConsoleLogView view;
        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "Move played|Bad move");
    }

    TEST(ConsoleLogViewTest, TheLinesOfTheAgentJournalHaveTheirCategoryAndTheTextFindsAClient) {
        LogHistory history = MakeHistory();
        AddLine(history, LogLevel::Info, "[agent-1] poke ok 7 ms: done", "a/src/Modules/Agent/McpJournal");
        AddLine(history, LogLevel::Error, "[agent-2] poke failed 3 ms: no", "a/src/Modules/Agent/McpJournal");
        ConsoleLogFilter filter;
        filter.category = CategoryOf(history, "Agent");
        ConsoleLogView view;
        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "[agent-1] poke ok 7 ms: done|[agent-2] poke failed 3 ms: no");

        filter.category.reset();
        filter.text = "[agent-1]";
        ++filter.revision;
        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "[agent-1] poke ok 7 ms: done");
    }

    TEST(ConsoleLogViewTest, TheTextIsACaseInsensitiveSubstring) {
        const LogHistory history = MakeHistory();
        ConsoleLogFilter filter;
        filter.text = "TEXTURE";
        ConsoleLogView view;
        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "Texture loaded|texture missing");

        filter.text = "no such text";
        ++filter.revision;
        view.Update(history, filter, false);
        EXPECT_TRUE(view.GetRows().empty());

        filter.text = "a text longer than any message of this history";
        ++filter.revision;
        view.Update(history, filter, false);
        EXPECT_TRUE(view.GetRows().empty());
    }

    TEST(ConsoleLogViewTest, TheThreeFiltersTogetherAllHaveToMatch) {
        const LogHistory history = MakeHistory();
        ConsoleLogFilter filter;
        filter.levelMask = LogLevelBit(LogLevel::Debug) | LogLevelBit(LogLevel::Warning);
        filter.category = CategoryOf(history, "Vulkan");
        filter.text = "missing";
        ConsoleLogView view;
        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "texture missing");

        filter.text = "move";
        ++filter.revision;
        view.Update(history, filter, false);
        EXPECT_TRUE(view.GetRows().empty());
    }

    TEST(ConsoleLogViewTest, AnUpdateWithoutAChangeDoesNotRebuild) {
        LogHistory history = MakeHistory();
        ConsoleLogFilter filter;
        ConsoleLogView view;
        view.Update(history, filter, false);
        view.Update(history, filter, false);
        EXPECT_EQ(view.GetRebuildCount(), 1U);

        AddLine(history, LogLevel::Info, "more");
        view.Update(history, filter, false);
        EXPECT_EQ(view.GetRebuildCount(), 1U);

        ++filter.revision;
        view.Update(history, filter, false);
        EXPECT_EQ(view.GetRebuildCount(), 2U);

        view.Update(history, filter, true);
        EXPECT_EQ(view.GetRebuildCount(), 3U);
        view.Update(history, filter, true);
        EXPECT_EQ(view.GetRebuildCount(), 3U);
    }

    TEST(ConsoleLogViewTest, FollowingTheRingListsWhatAFreshViewLists) {
        LogHistory history(5);
        ConsoleLogFilter filter;
        filter.levelMask = LogLevelBit(LogLevel::Info) | LogLevelBit(LogLevel::Error);
        filter.text = "keep";
        ConsoleLogView view;
        view.Update(history, filter, false);

        // Steps below, at and above the capacity, so an Update meets a ring that grew, wrapped or was replaced whole
        int line = 0;
        for (const int added : {2, 3, 1, 1, 4, 5, 12, 1}) {
            for (int i = 0; i < added; ++i, ++line) {
                const LogLevel level = line % 3 == 0 ? LogLevel::Debug : (line % 3 == 1 ? LogLevel::Info : LogLevel::Error);
                AddLine(history, level, Format("{} {}", line % 4 == 0 ? "drop" : "keep", line));
            }
            view.Update(history, filter, false);
            EXPECT_EQ(Rows(history, view), FreshRows(history, filter)) << "after line " << line;
        }

        history.Clear();
        view.Update(history, filter, false);
        EXPECT_TRUE(view.GetRows().empty());

        AddLine(history, LogLevel::Info, "keep after");
        history.Clear();
        AddLine(history, LogLevel::Info, "keep after two clears");
        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "keep after two clears");
        EXPECT_EQ(view.GetRebuildCount(), 1U);
    }

    TEST(ConsoleLogViewTest, APausedViewLosesWhatTheRingOverwritesAndListsNothingNew) {
        LogHistory history(4);
        ConsoleLogFilter filter;
        filter.text = "keep";
        ConsoleLogView view;
        AddLine(history, LogLevel::Info, "keep 1");
        AddLine(history, LogLevel::Info, "drop 2");
        AddLine(history, LogLevel::Info, "keep 3");
        view.Update(history, filter, true);

        AddLine(history, LogLevel::Info, "keep 4");
        AddLine(history, LogLevel::Info, "keep 5");
        view.Update(history, filter, true);
        EXPECT_EQ(Rows(history, view), "keep 3");

        for (int i = 6; i <= 11; ++i) {
            AddLine(history, LogLevel::Info, Format("keep {}", i));
        }
        view.Update(history, filter, true);
        EXPECT_TRUE(view.GetRows().empty());
        EXPECT_EQ(view.GetRebuildCount(), 1U);

        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "keep 8|keep 9|keep 10|keep 11");
    }

    TEST(ConsoleLogViewTest, AnotherHistoryIsListedFromItsStart) {
        LogHistory first(4);
        LogHistory second(4);
        AddLine(first, LogLevel::Info, "first");
        AddLine(second, LogLevel::Info, "second");
        const ConsoleLogFilter filter;
        ConsoleLogView view;
        view.Update(first, filter, false);
        view.Update(second, filter, false);
        EXPECT_EQ(Rows(second, view), "second");
    }

    TEST(ConsoleLogViewTest, APauseFreezesTheViewAndResumingShowsTheNewLines) {
        LogHistory history = MakeHistory();
        const ConsoleLogFilter filter;
        ConsoleLogView view;
        view.Update(history, filter, false);
        ASSERT_EQ(view.GetRows().size(), 4U);

        view.Update(history, filter, true);
        AddLine(history, LogLevel::Error, "while paused");
        view.Update(history, filter, true);
        EXPECT_EQ(Rows(history, view), "Texture loaded|Move played|texture missing|Bad move");

        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "Texture loaded|Move played|texture missing|Bad move|while paused");
    }

    TEST(ConsoleLogViewTest, AFilterChangeWhilePausedStaysInsideTheFrozenLines) {
        LogHistory history = MakeHistory();
        ConsoleLogFilter filter;
        ConsoleLogView view;
        view.Update(history, filter, true);
        AddLine(history, LogLevel::Error, "while paused");

        filter.levelMask = LogLevelBit(LogLevel::Error);
        ++filter.revision;
        view.Update(history, filter, true);
        EXPECT_EQ(Rows(history, view), "Bad move");
    }

    TEST(ConsoleLogViewTest, ClearingTheHistoryEmptiesTheRows) {
        LogHistory history = MakeHistory();
        const ConsoleLogFilter filter;
        ConsoleLogView view;
        view.Update(history, filter, false);
        ASSERT_FALSE(view.GetRows().empty());

        history.Clear();
        view.Update(history, filter, false);
        EXPECT_TRUE(view.GetRows().empty());

        view.Update(history, filter, true);
        AddLine(history, LogLevel::Info, "after the clear");
        view.Update(history, filter, true);
        EXPECT_TRUE(view.GetRows().empty());
    }

    TEST(ConsoleLogViewTest, TheRowsFollowAHistoryThatDroppedItsOldest) {
        LogHistory history(3);
        const ConsoleLogFilter filter;
        ConsoleLogView view;
        AddLine(history, LogLevel::Info, "one");
        AddLine(history, LogLevel::Info, "two");
        AddLine(history, LogLevel::Info, "three");
        view.Update(history, filter, false);
        AddLine(history, LogLevel::Info, "four");
        AddLine(history, LogLevel::Info, "five");
        view.Update(history, filter, false);
        EXPECT_EQ(Rows(history, view), "three|four|five");
        ASSERT_EQ(view.GetRows().size(), 3U);
        EXPECT_EQ(view.GetRows().front(), 0U);
        EXPECT_EQ(view.GetRows().back(), 2U);

        view.Update(history, filter, true);
        AddLine(history, LogLevel::Info, "six");
        view.Update(history, filter, true);
        EXPECT_EQ(Rows(history, view), "four|five");
    }

    TEST(ConsoleLogViewTest, TheTitleCountsErrorsAndWarnings) {
        LogHistory history(16);
        EXPECT_EQ(Title(history), "Console");

        AddLine(history, LogLevel::Info, "info");
        AddLine(history, LogLevel::Debug, "debug");
        EXPECT_EQ(Title(history), "Console");

        AddLine(history, LogLevel::Error, "e1");
        EXPECT_EQ(Title(history), "Console (1 error)");
        AddLine(history, LogLevel::Error, "e2");
        AddLine(history, LogLevel::Error, "e3");
        EXPECT_EQ(Title(history), "Console (3 errors)");

        for (int i = 0; i < 5; ++i) {
            AddLine(history, LogLevel::Warning, "w");
        }
        EXPECT_EQ(Title(history), "Console (3 errors, 5 warnings)");
    }

    TEST(ConsoleLogViewTest, TheTitleLeavesOutALevelWithNoLinesAndCountsFatalAsAnError) {
        LogHistory history(16);
        AddLine(history, LogLevel::Warning, "w");
        EXPECT_EQ(Title(history), "Console (1 warning)");

        AddLine(history, LogLevel::Fatal, "f");
        AddLine(history, LogLevel::Error, "e");
        EXPECT_EQ(Title(history), "Console (2 errors, 1 warning)");
    }

    TEST(ConsoleLogViewTest, CompileTimeChecks) {
        static_assert(LogLevelBit(LogLevel::Debug) == 1U);
        static_assert((kAllLogLevels & LogLevelBit(LogLevel::Fatal)) != 0U);
        static_assert((kAllLogLevels >> EnumUtils<LogLevel>::Count()) == 0U);
    }

}  // namespace BECore::Tests
