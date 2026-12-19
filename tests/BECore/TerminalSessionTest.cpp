#include <BECore/Text/Utf8.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/Terminal/TerminalSession.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kShell = "/bin/sh";
        constexpr uint16_t kStartRows = 24;
        constexpr uint16_t kStartCols = 80;
        constexpr uint32_t kShortGraceMs = 300;
        constexpr int kExitCode = 5;
        constexpr int kLinesBeforeScroll = 100;
        constexpr int kScrolledLines = 3;
        constexpr size_t kFloodBytes = 500 * 1024;

        TerminalSessionOptions ShellOptions(StringView script) {
            TerminalSessionOptions options;
            options.arguments = {String(kShell), "-c", String(script)};
            options.rows = kStartRows;
            options.cols = kStartCols;
            options.killGraceMs = kShortGraceMs;
            return options;
        }

        /// What the view shows, a row per line with the gaps between runs as spaces, so a test looks for the text the program printed
        String ViewText(const TerminalView& view) {
            String text;
            for (uint16_t row = 0; row < view.GetRowCount(); ++row) {
                const TerminalRowView line = view.GetRow(row);
                uint16_t col = 0;
                for (const TerminalRun& run : line.runs) {
                    text.append(run.col > col ? run.col - col : 0, ' ');
                    text.append(line.text.data() + run.textOffset, run.textBytes);
                    col = static_cast<uint16_t>(run.col + run.cellCount);
                }
                text.push_back('\n');
            }
            return text;
        }

        bool ShowsText(const TerminalSession& session, StringView needle) {
            return ViewText(session.GetView()).find(needle.data(), 0, needle.size()) != String::npos;
        }

        bool WaitForText(TerminalSession& session, StringView needle) {
            return WaitUntil([&] {
                session.Update();
                return ShowsText(session, needle);
            });
        }

        bool WaitForExit(TerminalSession& session) {
            return WaitUntil([&] {
                session.Update();
                return session.GetState().phase == TerminalSessionPhase::Exited;
            });
        }

        TEST(TerminalSessionTest, UpdateBeforeAnyStartDoesNothing) {
            TerminalSession session;
            session.Update();
            session.SendText("x");
            session.SendKey(TerminalKey::Enter);
            session.Paste("x");
            session.Resize(30, 100);
            session.Scroll(1);

            EXPECT_EQ(session.GetState().phase, TerminalSessionPhase::NotStarted);
            EXPECT_EQ(session.GetView().GetRowCount(), 0U);
            EXPECT_EQ(session.GetScreen(), nullptr);
        }

        TEST(TerminalSessionTest, AFailedStartIsFailedWithTheMessage) {
            TerminalSession session;
            TerminalSessionOptions options;
            options.arguments = {"/bagi-no-such-program"};
            session.Start(std::move(options));

            EXPECT_EQ(session.GetState().phase, TerminalSessionPhase::Failed);
            EXPECT_FALSE(session.GetState().message.empty());
            session.Update();
            session.SendText("x");
            EXPECT_EQ(session.GetState().phase, TerminalSessionPhase::Failed);
        }

#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)

        TEST(TerminalSessionTest, TheProgramsOutputIsInTheCells) {
            TerminalSession session;
            session.Start(ShellOptions("echo hello-from-session"));
            ASSERT_EQ(session.GetState().phase, TerminalSessionPhase::Running);
            EXPECT_TRUE(WaitForText(session, "hello-from-session"));
        }

        TEST(TerminalSessionTest, TheMouseIsTheProgramsOnlyWhileItRuns) {
            TerminalSession session;
            session.Start(ShellOptions("printf '\\033[?1000h'; echo ready; read line"));
            ASSERT_TRUE(WaitForText(session, "ready"));
            EXPECT_EQ(session.GetMouseMode(), TerminalMouseMode::Click);
            EXPECT_TRUE(session.SendMouseButton(0, 0, TerminalMouseButton::WheelUp, true));

            session.SendKey(TerminalKey::Enter);
            ASSERT_TRUE(WaitForExit(session));
            EXPECT_EQ(session.GetMouseMode(), TerminalMouseMode::Off);
            EXPECT_FALSE(session.SendMouseButton(0, 0, TerminalMouseButton::WheelUp, true));
        }

        TEST(TerminalSessionTest, TermAndColorTermAreSetUnlessTheCallerNamesThem) {
            TerminalSession session;
            TerminalSessionOptions options = ShellOptions("echo t:$TERM:$COLORTERM");
            options.environment = {{"COLORTERM", "24bit"}};
            session.Start(std::move(options));
            EXPECT_TRUE(WaitForText(session, "t:xterm-256color:24bit"));
        }

        TEST(TerminalSessionTest, TypedTextAndEnterReachTheProgram) {
            TerminalSession session;
            session.Start(ShellOptions("read line; echo got:$line"));
            session.SendText("hello");
            session.SendKey(TerminalKey::Enter);
            EXPECT_TRUE(WaitForText(session, "got:hello"));
        }

        TEST(TerminalSessionTest, AResizeReachesTheProgramAsSigwinch) {
            TerminalSession session;
            session.Start(ShellOptions("trap 'stty size' WINCH; echo ready; while :; do sleep 0.05; done"));
            ASSERT_TRUE(WaitForText(session, "ready"));

            session.Resize(30, 90);
            EXPECT_EQ(session.GetScreen()->GetRows(), 30U);
            EXPECT_EQ(session.GetScreen()->GetCols(), 90U);
            EXPECT_TRUE(WaitForText(session, "30 90"));
        }

        TEST(TerminalSessionTest, APasteIsBracketedOnlyAfterTheProgramAsked) {
            TerminalSession asking;
            asking.Start(ShellOptions("stty -echo; printf '\\033[?2004h'; echo ready; cat -v"));
            ASSERT_TRUE(WaitForText(asking, "ready"));
            asking.Paste("one");
            asking.SendKey(TerminalKey::Enter);
            EXPECT_TRUE(WaitForText(asking, "^[[200~one^[[201~"));

            TerminalSession plain;
            plain.Start(ShellOptions("stty -echo; echo ready; cat -v"));
            ASSERT_TRUE(WaitForText(plain, "ready"));
            plain.Paste("two");
            plain.SendKey(TerminalKey::Enter);
            EXPECT_TRUE(WaitForText(plain, "two"));
            EXPECT_FALSE(ShowsText(plain, "200~"));
        }

        TEST(TerminalSessionTest, AnExitedProgramKeepsItsLastPictureAndItsCode) {
            TerminalSession session;
            session.Start(ShellOptions("echo last-picture; exit 5"));
            ASSERT_TRUE(WaitForExit(session));

            EXPECT_EQ(session.GetState().exitCode, kExitCode);
            EXPECT_TRUE(ShowsText(session, "last-picture"));
            session.SendText("ignored");
            session.Update();
            EXPECT_EQ(session.GetState().phase, TerminalSessionPhase::Exited);
            EXPECT_TRUE(ShowsText(session, "last-picture"));
        }

        TEST(TerminalSessionTest, AFloodIsTakenOverSeveralUpdatesAndItsEndArrives) {
            TerminalSession session;
            session.Start(ShellOptions(Format("head -c {} /dev/zero | tr '\\0' 'a'; echo; echo flood-end", kFloodBytes)));
            ASSERT_GT(kFloodBytes, kTerminalFrameOutputBytes);
            EXPECT_TRUE(WaitForText(session, "flood-end"));
            EXPECT_TRUE(WaitForExit(session));
        }

        TEST(TerminalSessionTest, ScrollMovesTheViewBackAndTypingBringsItHome) {
            TerminalSession session;
            session.Start(ShellOptions(Format("seq 1 {}; echo seq-done; stty -echo; cat", kLinesBeforeScroll)));
            ASSERT_TRUE(WaitForText(session, "seq-done"));
            EXPECT_EQ(session.GetView().GetScrollOffset(), 0U);

            session.Scroll(kScrolledLines);
            session.Update();
            EXPECT_EQ(session.GetView().GetScrollOffset(), static_cast<uint32_t>(kScrolledLines));
            EXPECT_FALSE(ShowsText(session, "seq-done"));

            session.Scroll(-1);
            session.Update();
            EXPECT_EQ(session.GetView().GetScrollOffset(), static_cast<uint32_t>(kScrolledLines - 1));

            session.SendText("x");
            session.Update();
            EXPECT_EQ(session.GetView().GetScrollOffset(), 0U);
            EXPECT_TRUE(ShowsText(session, "seq-done"));
        }

        TEST(TerminalSessionTest, StartingAgainReplacesTheProgramAndTheScreen) {
            TerminalSession session;
            session.Start(ShellOptions("echo first-run; sleep 60"));
            ASSERT_TRUE(WaitForText(session, "first-run"));

            session.Start(ShellOptions("echo second-run"));
            EXPECT_TRUE(WaitForText(session, "second-run"));
            EXPECT_FALSE(ShowsText(session, "first-run"));
        }

#endif

    }  // namespace

}  // namespace BECore::Tests
