// The Terminal panel's tab list: one session and one MCP client per tab, and every way a client's token ends.

#include <Common/Printers.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/Terminal/TerminalTabs.h>
#include <gtest/gtest.h>

#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)

namespace BECore::Tests {

    namespace {

        constexpr StringView kUrl = "http://127.0.0.1:1234/mcp";
        constexpr uint32_t kShortGraceMs = 300;
        /// Prints what the tab was given and stays until the PTY hangs up
        constexpr StringView kShowEnvironment = "echo \"URL=$BAGI_MCP_URL TOKEN=$BAGI_MCP_TOKEN\"; read x";
        constexpr StringView kEndsAtOnce = "echo gone";

        Vector<String> Script(StringView script) {
            return {"/bin/sh", "-c", String(script)};
        }

        String ViewText(const TerminalView& view) {
            String text;
            for (uint16_t row = 0; row < view.GetRowCount(); ++row) {
                const TerminalRowView line = view.GetRow(row);
                for (const TerminalRun& run : line.runs) {
                    text.append(line.text.data() + run.textOffset, run.textBytes);
                    text.push_back(' ');
                }
            }
            return text;
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        /// The tab list over fake MCP clients (`terminal-<n>`, token `token-<n>`) and a sink that writes the revoked names down
        class TerminalTabsTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _tabs.SetWorkingDirectory("/tmp");
                _tabs.SetKillGraceMs(kShortGraceMs);
                _tabs.SetProgram(Script(kShowEnvironment));
                _tabs.SetEnvironmentSource([this]() -> Optional<AgentChatTerminalEnvironment> {
                    ++_issued;
                    return AgentChatTerminalEnvironment{String(kUrl), Format("token-{}", _issued), Format("terminal-{}", _issued)};
                });
                _tabs.SetRevokeSink([this](StringView name) { _revoked.emplace_back(name); });
                _tabs.SetProgramFinder([this](StringView name) -> Optional<String> { return _hasAgents ? Optional<String>(Format("/usr/bin/{}", name)) : std::nullopt; });
            }

            TerminalTabId AddShell() {
                const std::expected<TerminalTabId, String> added = _tabs.Add(TerminalLauncherKind::Shell);
                EXPECT_TRUE(added);
                return added ? *added : 0;
            }

            bool WaitForText(TerminalTabId id, StringView needle) {
                return WaitUntil([&] {
                    _tabs.Update();
                    return Contains(ViewText(_tabs.GetSession(id)->GetView()), needle);
                });
            }

            bool WaitForPhase(TerminalTabId id, TerminalSessionPhase phase) {
                return WaitUntil([&] {
                    _tabs.Update();
                    return _tabs.FindView(id)->phase == phase;
                });
            }

            [[nodiscard]] size_t RevokedCount(StringView name) const {
                size_t count = 0;
                for (const String& revoked : _revoked) {
                    count += revoked == name ? 1 : 0;
                }
                return count;
            }

            // The seams capture these, and the destructor of the tabs calls the sink: the tabs are destroyed first
            Vector<String> _revoked;
            int _issued = 0;
            bool _hasAgents = false;
            TerminalTabs _tabs;
        };

        TEST_F(TerminalTabsTest, EachTabHoldsAClientOfItsOwnAndItsProgramSeesThatToken) {
            const TerminalTabId first = AddShell();
            const TerminalTabId second = AddShell();
            ASSERT_TRUE(WaitForText(first, "TOKEN=token-1"));
            ASSERT_TRUE(WaitForText(second, "TOKEN=token-2"));

            EXPECT_EQ(_tabs.FindView(first)->clientName, "terminal-1");
            EXPECT_EQ(_tabs.FindView(second)->clientName, "terminal-2");
            EXPECT_TRUE(Contains(ViewText(_tabs.GetSession(first)->GetView()), "URL=http://127.0.0.1:1234/mcp"));
            EXPECT_FALSE(Contains(ViewText(_tabs.GetSession(second)->GetView()), "token-1"));
            EXPECT_FALSE(_tabs.FindView(first)->mcpOff);
            EXPECT_TRUE(_revoked.empty());
        }

        TEST_F(TerminalTabsTest, ATabNeverShowsTheToken) {
            const TerminalTabId id = AddShell();
            ASSERT_TRUE(WaitForText(id, "TOKEN=token-1"));
            const TerminalTabView& view = *_tabs.FindView(id);
            EXPECT_FALSE(Contains(view.title, "token-1"));
            EXPECT_FALSE(Contains(view.clientName, "token-1"));
            EXPECT_FALSE(Contains(view.message, "token-1"));
        }

        TEST_F(TerminalTabsTest, WithoutAnEnvironmentTheProgramGetsNoVariablesAndTheTabSaysSo) {
            _tabs.SetEnvironmentSource([]() -> Optional<AgentChatTerminalEnvironment> { return std::nullopt; });
            _tabs.SetProgram(Script("echo \"U=[$BAGI_MCP_URL] T=[$BAGI_MCP_TOKEN]\"; read x"));
            const TerminalTabId id = AddShell();
            ASSERT_TRUE(WaitForText(id, "U=[] T=[]"));

            EXPECT_TRUE(_tabs.FindView(id)->mcpOff);
            EXPECT_TRUE(_tabs.FindView(id)->clientName.empty());
            EXPECT_TRUE(_tabs.Close(id));
            EXPECT_TRUE(_revoked.empty());
        }

        TEST_F(TerminalTabsTest, ClosingATabRevokesItsClientAndOnlyThatOne) {
            const TerminalTabId first = AddShell();
            const TerminalTabId second = AddShell();

            EXPECT_TRUE(_tabs.Close(first));

            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            EXPECT_EQ(_tabs.FindView(first), nullptr);
            EXPECT_NE(_tabs.FindView(second), nullptr);
            EXPECT_FALSE(_tabs.Close(first)) << "a tab that is gone closes nothing";
        }

        TEST_F(TerminalTabsTest, RestartRevokesTheOldClientAndStartsANewOne) {
            const TerminalTabId id = AddShell();
            ASSERT_TRUE(WaitForText(id, "TOKEN=token-1"));
            ASSERT_TRUE(_tabs.Rename(id, "mine"));

            EXPECT_TRUE(_tabs.Restart(id));

            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            EXPECT_EQ(_tabs.FindView(id)->clientName, "terminal-2");
            EXPECT_EQ(_tabs.FindView(id)->title, "mine");
            ASSERT_TRUE(WaitForText(id, "TOKEN=token-2"));
            EXPECT_EQ(_tabs.GetCount(), 1u);
        }

        TEST_F(TerminalTabsTest, AProgramThatEndsRevokesOnceHoweverManyUpdatesFollow) {
            _tabs.SetProgram(Script(kEndsAtOnce));
            const TerminalTabId id = AddShell();
            ASSERT_TRUE(WaitForPhase(id, TerminalSessionPhase::Exited));
            for (int i = 0; i < 5; ++i) {
                _tabs.Update();
            }

            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            EXPECT_TRUE(_tabs.Close(id));
            EXPECT_EQ(RevokedCount("terminal-1"), 1u) << "the close of an ended tab revokes nothing more";
        }

        TEST_F(TerminalTabsTest, AProgramThatDidNotStartRevokesAtOnce) {
            _tabs.SetProgram({String("/bagi-no-such-program")});
            const TerminalTabId id = AddShell();

            EXPECT_EQ(_tabs.FindView(id)->phase, TerminalSessionPhase::Failed);
            EXPECT_FALSE(_tabs.FindView(id)->message.empty());
            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            _tabs.Update();
            EXPECT_EQ(RevokedCount("terminal-1"), 1u);
        }

        TEST_F(TerminalTabsTest, TheDestructorRevokesWhatIsStillHeldAndNothingTwice) {
            {
                TerminalTabs tabs;
                tabs.SetWorkingDirectory("/tmp");
                tabs.SetKillGraceMs(kShortGraceMs);
                tabs.SetProgram(Script(kShowEnvironment));
                int issued = 0;
                tabs.SetEnvironmentSource([&issued]() -> Optional<AgentChatTerminalEnvironment> {
                    ++issued;
                    return AgentChatTerminalEnvironment{String(kUrl), "t", Format("terminal-{}", issued)};
                });
                tabs.SetRevokeSink([this](StringView name) { _revoked.emplace_back(name); });
                const std::expected<TerminalTabId, String> closed = tabs.Add(TerminalLauncherKind::Shell);
                ASSERT_TRUE(closed);
                ASSERT_TRUE(tabs.Add(TerminalLauncherKind::Shell));
                ASSERT_TRUE(tabs.Close(*closed));
                EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            }
            EXPECT_EQ(_revoked, (Vector<String>{String("terminal-1"), String("terminal-2")}));
        }

        TEST_F(TerminalTabsTest, ThereAreAtMostEightTabs) {
            for (size_t i = 0; i < kMaxTerminalTabs; ++i) {
                AddShell();
            }
            const std::expected<TerminalTabId, String> ninth = _tabs.Add(TerminalLauncherKind::Shell);

            EXPECT_FALSE(ninth);
            EXPECT_EQ(_tabs.GetCount(), kMaxTerminalTabs);
            EXPECT_EQ(_issued, static_cast<int>(kMaxTerminalTabs)) << "a refused tab issues no client";
        }

        TEST_F(TerminalTabsTest, ALauncherWhoseProgramIsMissingIsRefusedWithTheReasonAndIssuesNothing) {
            const std::expected<TerminalTabId, String> refused = _tabs.Add(TerminalLauncherKind::Claude);

            ASSERT_FALSE(refused);
            EXPECT_EQ(refused.error(), "claude was not found on PATH");
            EXPECT_EQ(_tabs.GetCount(), 0u);
            EXPECT_EQ(_issued, 0);

            _hasAgents = true;
            const std::expected<TerminalTabId, String> allowed = _tabs.Add(TerminalLauncherKind::Claude);
            ASSERT_TRUE(allowed);
            EXPECT_EQ(_tabs.FindView(*allowed)->kind, TerminalLauncherKind::Claude);
            EXPECT_EQ(_tabs.FindView(*allowed)->title, "Claude");
        }

        TEST_F(TerminalTabsTest, TheIdsOfClosedTabsAreNeverReused) {
            const TerminalTabId first = AddShell();
            ASSERT_TRUE(_tabs.Close(first));
            const TerminalTabId second = AddShell();
            EXPECT_GT(second, first);
        }

        TEST_F(TerminalTabsTest, ClosingTheActiveTabActivatesTheRightNeighbourThenTheLeftThenNone) {
            const TerminalTabId a = AddShell();
            const TerminalTabId b = AddShell();
            const TerminalTabId c = AddShell();
            const TerminalTabId d = AddShell();
            EXPECT_EQ(_tabs.GetActive(), d) << "a new tab is the active one";

            ASSERT_TRUE(_tabs.Select(b));
            ASSERT_TRUE(_tabs.Close(b));
            EXPECT_EQ(_tabs.GetActive(), c);

            ASSERT_TRUE(_tabs.Select(d));
            ASSERT_TRUE(_tabs.Close(d));
            EXPECT_EQ(_tabs.GetActive(), c) << "the last one has no right neighbour";

            ASSERT_TRUE(_tabs.Select(a));
            ASSERT_TRUE(_tabs.Close(c));
            EXPECT_EQ(_tabs.GetActive(), a) << "closing a tab that is not the active one leaves the active one";

            ASSERT_TRUE(_tabs.Close(a));
            EXPECT_FALSE(_tabs.GetActive());
            EXPECT_EQ(_tabs.GetActiveSession(), nullptr);
            EXPECT_FALSE(_tabs.Select(a));
        }

        TEST_F(TerminalTabsTest, ARenamedTitleIsCleanedCutAtACharacterAndEmptyGoesBackToTheProgramsName) {
            const TerminalTabId id = AddShell();
            const String programName = _tabs.FindView(id)->title;
            EXPECT_EQ(programName, "sh");

            ASSERT_TRUE(_tabs.Rename(id, "my\x1b[31m tab\n"));
            EXPECT_EQ(_tabs.FindView(id)->title, "my[31m tab");

            String long65;
            for (int i = 0; i < 31; ++i) {
                long65.append("\xD0\xB6");
            }
            long65.append("ab");
            ASSERT_TRUE(_tabs.Rename(id, StringView(long65)));
            EXPECT_LE(_tabs.FindView(id)->title.size(), kMaxTerminalTabTitleBytes);
            EXPECT_EQ(_tabs.FindView(id)->title.size(), 64u);

            String cut;
            for (int i = 0; i < 33; ++i) {
                cut.append("\xD0\xB6");
            }
            ASSERT_TRUE(_tabs.Rename(id, StringView(cut)));
            EXPECT_EQ(_tabs.FindView(id)->title.size(), 64u) << "32 two-byte characters fit, the 33rd is dropped whole";

            ASSERT_TRUE(_tabs.Rename(id, "\x01\x7f"));
            EXPECT_EQ(_tabs.FindView(id)->title, programName);
            EXPECT_FALSE(_tabs.Rename(9999, "x"));
        }

        TEST_F(TerminalTabsTest, AnEmptyNameAfterANameGoesBackToTheProgramsAndARestartKeepsWhicheverIsSet) {
            const TerminalTabId id = AddShell();
            const String programName = _tabs.FindView(id)->title;

            ASSERT_TRUE(_tabs.Rename(id, "mine"));
            ASSERT_TRUE(_tabs.Restart(id));
            EXPECT_EQ(_tabs.FindView(id)->title, "mine");

            ASSERT_TRUE(_tabs.Rename(id, ""));
            EXPECT_EQ(_tabs.FindView(id)->title, programName);
            ASSERT_TRUE(_tabs.Restart(id));
            EXPECT_EQ(_tabs.FindView(id)->title, programName);
        }

        TEST_F(TerminalTabsTest, AnInactiveTabKeepsDrainingAndItsEndIsSeen) {
            _tabs.SetProgram(Script(kEndsAtOnce));
            const TerminalTabId first = AddShell();
            _tabs.SetProgram(Script(kShowEnvironment));
            const TerminalTabId second = AddShell();
            ASSERT_EQ(_tabs.GetActive(), second);

            ASSERT_TRUE(WaitForPhase(first, TerminalSessionPhase::Exited));
            EXPECT_EQ(_tabs.FindView(first)->exitCode, 0);
            EXPECT_EQ(_tabs.FindView(second)->phase, TerminalSessionPhase::Running);
            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            EXPECT_TRUE(Contains(ViewText(_tabs.GetSession(first)->GetView()), "gone"));
        }

        TEST_F(TerminalTabsTest, ACloseRequestOfARunningTabWaitsForAnAnswerAndAnEndedTabClosesAtOnce) {
            const TerminalTabId running = AddShell();
            _tabs.SetProgram(Script(kEndsAtOnce));
            const TerminalTabId ended = AddShell();
            ASSERT_TRUE(WaitForPhase(ended, TerminalSessionPhase::Exited));

            _tabs.RequestClose(ended);
            EXPECT_EQ(_tabs.GetCount(), 2u) << "nothing is destroyed inside the call: a draw may still hold the session";
            _tabs.Update();
            EXPECT_EQ(_tabs.GetCount(), 1u);
            EXPECT_FALSE(_tabs.GetPendingClose());

            _tabs.RequestClose(running);
            _tabs.Update();
            EXPECT_EQ(_tabs.GetPendingClose(), running);
            EXPECT_EQ(_tabs.GetCount(), 1u);
            EXPECT_EQ(RevokedCount("terminal-1"), 0u);

            _tabs.CancelClose();
            EXPECT_FALSE(_tabs.GetPendingClose());
            EXPECT_EQ(_tabs.GetCount(), 1u);

            _tabs.RequestClose(running);
            _tabs.Update();
            EXPECT_TRUE(_tabs.ConfirmClose());
            EXPECT_EQ(_tabs.GetCount(), 0u);
            EXPECT_EQ(RevokedCount("terminal-1"), 1u);
            EXPECT_FALSE(_tabs.ConfirmClose());
        }

        TEST_F(TerminalTabsTest, ClosingATabEndsTheFlowsThatNamedIt) {
            const TerminalTabId id = AddShell();
            _tabs.BeginRename(id);
            _tabs.RequestClose(id);
            _tabs.Update();
            ASSERT_EQ(_tabs.GetPendingClose(), id);
            ASSERT_EQ(_tabs.GetRenaming(), id);

            ASSERT_TRUE(_tabs.Close(id));
            EXPECT_FALSE(_tabs.GetPendingClose());
            EXPECT_FALSE(_tabs.GetRenaming());
            _tabs.BeginRename(id);
            EXPECT_FALSE(_tabs.GetRenaming()) << "a tab that is gone cannot be renamed";
        }

    }  // namespace

}  // namespace BECore::Tests

#endif
