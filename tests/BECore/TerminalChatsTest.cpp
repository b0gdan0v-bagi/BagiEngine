// The Terminal's chat list: one session and one MCP client per chat, the MCP gate on a start, and every way a client's token ends.

#include <BECore/TerminalViewText.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestShell.h>
#include <Common/TestText.h>
#include <Common/Wait.h>
#include <SDL3/SDL_stdinc.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kUrl = "http://127.0.0.1:1234/mcp";
        constexpr uint32_t kShortGraceMs = 300;
        /// Prints what the chat was given and stays until the PTY hangs up
        constexpr StringView kShowEnvironment = "echo \"URL=$BAGI_MCP_URL TOKEN=$BAGI_MCP_TOKEN\"; read x";
        constexpr StringView kEndsAtOnce = "echo gone";

        /// The chat list over fake MCP clients (`terminal-<n>`, token `token-<n>`), a server that can be switched off and a sink that writes the
        /// revoked names down
        class TerminalChatsTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _chats.SetWorkingDirectory(_folder.PathOf("."));
                _chats.SetKillGraceMs(kShortGraceMs);
                _chats.SetProgram(TestShellArguments(kShowEnvironment));
                _chats.SetEnvironmentSource([this]() -> Optional<McpTerminalEnvironment> {
                    ++_issued;
                    return McpTerminalEnvironment{String(kUrl), Format("token-{}", _issued), Format("terminal-{}", _issued), _generation};
                });
                _chats.SetServerState([this] { return McpServerState{_listening, _generation}; });
                _chats.SetRevokeSink([this](StringView name) { _revoked.emplace_back(name); });
                _chats.SetProgramFinder([this](StringView name) -> Optional<String> { return _hasAgents ? Optional<String>(Format("/usr/bin/{}", name)) : std::nullopt; });
                if (TestShell().empty()) {
                    GTEST_SKIP() << "no POSIX shell for the scripts";
                }
            }

            TerminalChatId AddShell() {
                const std::expected<TerminalChatId, String> added = _chats.Add(EditorAgentKeys::shell);
                EXPECT_TRUE(added);
                return added ? *added : 0;
            }

            TerminalChatId AddBegunShell() {
                const TerminalChatId id = AddShell();
                EXPECT_EQ(_chats.Begin(id), TerminalBeginResult::Started);
                return id;
            }

            bool WaitForText(TerminalChatId id, StringView needle) {
                return WaitUntil([&] {
                    _chats.Update();
                    return Contains(RunsText(_chats.GetSession(id)->GetView()), needle);
                });
            }

            bool WaitForPhase(TerminalChatId id, TerminalSessionPhase phase) {
                return WaitUntil([&] {
                    _chats.Update();
                    return _chats.Find(id)->phase == phase;
                });
            }

            [[nodiscard]] size_t RevokedCount(StringView name) const {
                size_t count = 0;
                for (const String& revoked : _revoked) {
                    count += revoked == name ? 1 : 0;
                }
                return count;
            }

            // The seams capture these, and the destructor of the chats calls the sink: the chats are destroyed first. Their programs sit in the
            // folder, which goes after them
            TestTempFolder _folder{"terminal_chats"};
            Vector<String> _revoked;
            int _issued = 0;
            bool _hasAgents = false;
            bool _listening = true;
            uint32_t _generation = 1;
            TerminalChats _chats;
        };

        TEST_F(TerminalChatsTest, AddStartsNothingAndIssuesNoClient) {
            const TerminalChatId id = AddShell();

            EXPECT_EQ(_chats.Find(id)->phase, TerminalSessionPhase::NotStarted);
            EXPECT_TRUE(_chats.Find(id)->clientName.empty());
            EXPECT_EQ(_issued, 0);
            EXPECT_TRUE(_revoked.empty());
        }

        TEST_F(TerminalChatsTest, BeginWithTheServerOffChangesNothing) {
            const TerminalChatId id = AddShell();
            _listening = false;

            EXPECT_EQ(_chats.Begin(id), TerminalBeginResult::NeedsMcp);

            EXPECT_EQ(_chats.Find(id)->phase, TerminalSessionPhase::NotStarted);
            EXPECT_EQ(_issued, 0) << "no client is issued for a start that does not happen";
        }

        TEST_F(TerminalChatsTest, BeginWaitingForTheServerSearchesNoPath) {
            const TerminalChatId id = AddShell();
            size_t searches = 0;
            _chats.SetProgramFinder([&searches](StringView) -> Optional<String> {
                ++searches;
                return String("/usr/bin/found");
            });
            _listening = false;

            EXPECT_EQ(_chats.Begin(id), TerminalBeginResult::NeedsMcp);
            EXPECT_EQ(searches, 0u) << "a chat that waits for the server retries every frame";
        }

        TEST_F(TerminalChatsTest, BeginOfARunningChatWithTheServerOffKeepsItRunningAndItsToken) {
            const TerminalChatId id = AddBegunShell();
            ASSERT_TRUE(WaitForText(id, "TOKEN=token-1"));
            _listening = false;

            EXPECT_EQ(_chats.Begin(id), TerminalBeginResult::NeedsMcp);

            EXPECT_EQ(_chats.Find(id)->phase, TerminalSessionPhase::Running);
            EXPECT_EQ(_chats.Find(id)->clientName, "terminal-1");
            EXPECT_TRUE(_revoked.empty());
        }

        TEST_F(TerminalChatsTest, BeginStartsTheProgramWithTheTwoVariablesAndAClientOfItsOwn) {
            const TerminalChatId first = AddBegunShell();
            const TerminalChatId second = AddBegunShell();
            ASSERT_TRUE(WaitForText(first, "TOKEN=token-1"));
            ASSERT_TRUE(WaitForText(second, "TOKEN=token-2"));

            EXPECT_EQ(_chats.Find(first)->clientName, "terminal-1");
            EXPECT_EQ(_chats.Find(second)->clientName, "terminal-2");
            EXPECT_EQ(_chats.Find(first)->serverGeneration, 1u);
            EXPECT_TRUE(Contains(RunsText(_chats.GetSession(first)->GetView()), "URL=http://127.0.0.1:1234/mcp"));
            EXPECT_FALSE(Contains(RunsText(_chats.GetSession(second)->GetView()), "token-1"));
            EXPECT_TRUE(_revoked.empty());
        }

        /// Sets a variable of this process for the case and puts back what it was: a run from an IDE's terminal has real values for these
        class ScopedVariable {
        public:
            ScopedVariable(const char* name, const char* value) : _name(name) {
                if (const char* previous = SDL_getenv(name)) {
                    _previous = String(previous);
                }
                SDL_setenv_unsafe(name, value, 1);
            }

            ~ScopedVariable() {
                if (_previous) {
                    SDL_setenv_unsafe(_name, _previous->c_str(), 1);
                } else {
                    SDL_unsetenv_unsafe(_name);
                }
            }

            ScopedVariable(const ScopedVariable&) = delete;
            ScopedVariable& operator=(const ScopedVariable&) = delete;

        private:
            const char* _name;
            Optional<String> _previous;
        };

        TEST_F(TerminalChatsTest, AnOuterIdesVariablesDoNotReachTheChat) {
            // As when the editor was started from VS Code's terminal: with them claude would attach to VS Code
            const ScopedVariable port("CLAUDE_CODE_SSE_PORT", "1");
            const ScopedVariable family("VSCODE_BAGI_TEST", "1");
            const ScopedVariable program("TERM_PROGRAM", "vscode");
            _chats.SetProgram(TestShellArguments("echo \"IDE=${CLAUDE_CODE_SSE_PORT-none}:${VSCODE_BAGI_TEST-none}:${TERM_PROGRAM-none} URL=$BAGI_MCP_URL\"; read x"));
            const TerminalChatId id = AddBegunShell();
            EXPECT_TRUE(WaitForText(id, "IDE=none:none:none URL=http://127.0.0.1:1234/mcp"));
        }

        TEST_F(TerminalChatsTest, AChatNeverShowsTheToken) {
            const TerminalChatId id = AddBegunShell();
            ASSERT_TRUE(WaitForText(id, "TOKEN=token-1"));
            const TerminalChatView& view = *_chats.Find(id);
            EXPECT_FALSE(Contains(view.title, "token-1"));
            EXPECT_FALSE(Contains(view.clientName, "token-1"));
            EXPECT_FALSE(Contains(view.message, "token-1"));
        }

        TEST_F(TerminalChatsTest, ASecondBeginRevokesTheFirstTokenOnceAndStartsANewClient) {
            const TerminalChatId id = AddBegunShell();
            ASSERT_TRUE(WaitForText(id, "TOKEN=token-1"));

            EXPECT_EQ(_chats.Begin(id), TerminalBeginResult::Started);

            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            EXPECT_EQ(_chats.Find(id)->clientName, "terminal-2");
            ASSERT_TRUE(WaitForText(id, "TOKEN=token-2"));
            _chats.Update();
            EXPECT_EQ(RevokedCount("terminal-1"), 1u);
            EXPECT_EQ(_chats.GetCount(), 1u);
        }

        TEST_F(TerminalChatsTest, BeginOfAnUnknownChatIsRefused) {
            EXPECT_EQ(_chats.Begin(77), TerminalBeginResult::NoSuchChat);
        }

        TEST_F(TerminalChatsTest, ClosingAChatRevokesItsClientAndOnlyThatOne) {
            const TerminalChatId first = AddBegunShell();
            const TerminalChatId second = AddBegunShell();

            EXPECT_TRUE(_chats.Close(first));

            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            EXPECT_EQ(_chats.Find(first), nullptr);
            EXPECT_NE(_chats.Find(second), nullptr);
            EXPECT_FALSE(_chats.Close(first)) << "a chat that is gone closes nothing";
        }

        TEST_F(TerminalChatsTest, ClosingAChatThatNeverBeganRevokesNothing) {
            const TerminalChatId id = AddShell();

            EXPECT_TRUE(_chats.Close(id));

            EXPECT_TRUE(_revoked.empty());
        }

        TEST_F(TerminalChatsTest, AProgramThatEndsRevokesOnceHoweverManyUpdatesFollow) {
            _chats.SetProgram(TestShellArguments(kEndsAtOnce));
            const TerminalChatId id = AddBegunShell();
            ASSERT_TRUE(WaitForPhase(id, TerminalSessionPhase::Exited));
            for (int i = 0; i < 5; ++i) {
                _chats.Update();
            }

            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            EXPECT_TRUE(_chats.Close(id));
            EXPECT_EQ(RevokedCount("terminal-1"), 1u) << "the close of an ended chat revokes nothing more";
        }

        TEST_F(TerminalChatsTest, AProgramThatDidNotStartRevokesAtOnce) {
            _chats.SetProgram({String("/bagi-no-such-program")});
            const TerminalChatId id = AddBegunShell();

            EXPECT_EQ(_chats.Find(id)->phase, TerminalSessionPhase::Failed);
            EXPECT_FALSE(_chats.Find(id)->message.empty());
            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            _chats.Update();
            EXPECT_EQ(RevokedCount("terminal-1"), 1u);
        }

        TEST_F(TerminalChatsTest, TheDestructorRevokesWhatIsStillHeldAndNothingTwice) {
            {
                TerminalChats chats;
                chats.SetWorkingDirectory(_folder.PathOf("."));
                chats.SetKillGraceMs(kShortGraceMs);
                chats.SetProgram(TestShellArguments(kShowEnvironment));
                int issued = 0;
                chats.SetEnvironmentSource([&issued]() -> Optional<McpTerminalEnvironment> {
                    ++issued;
                    return McpTerminalEnvironment{String(kUrl), "t", Format("terminal-{}", issued), 1};
                });
                chats.SetServerState([] { return McpServerState{true, 1}; });
                chats.SetRevokeSink([this](StringView name) { _revoked.emplace_back(name); });
                const std::expected<TerminalChatId, String> closed = chats.Add(EditorAgentKeys::shell);
                const std::expected<TerminalChatId, String> kept = chats.Add(EditorAgentKeys::shell);
                ASSERT_TRUE(closed);
                ASSERT_TRUE(kept);
                ASSERT_EQ(chats.Begin(*closed), TerminalBeginResult::Started);
                ASSERT_EQ(chats.Begin(*kept), TerminalBeginResult::Started);
                ASSERT_TRUE(chats.Close(*closed));
                EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            }
            EXPECT_EQ(_revoked, (Vector<String>{String("terminal-1"), String("terminal-2")}));
        }

        TEST_F(TerminalChatsTest, ThereAreAtMostEightChats) {
            for (size_t i = 0; i < kMaxTerminalChats; ++i) {
                AddBegunShell();
            }
            const std::expected<TerminalChatId, String> ninth = _chats.Add(EditorAgentKeys::shell);

            EXPECT_FALSE(ninth);
            EXPECT_EQ(_chats.GetCount(), kMaxTerminalChats);
            EXPECT_EQ(_issued, static_cast<int>(kMaxTerminalChats)) << "a refused chat issues no client";
        }

        TEST_F(TerminalChatsTest, ALauncherWhoseProgramIsMissingIsRefusedWithTheReasonAndIssuesNothing) {
            const std::expected<TerminalChatId, String> refused = _chats.Add("claude"_intern);

            ASSERT_FALSE(refused);
            EXPECT_EQ(refused.error(), "claude was not found on PATH");
            EXPECT_EQ(_chats.GetCount(), 0u);
            EXPECT_EQ(_issued, 0);

            _hasAgents = true;
            const std::expected<TerminalChatId, String> allowed = _chats.Add("claude"_intern);
            ASSERT_TRUE(allowed);
            EXPECT_EQ(_chats.Find(*allowed)->kind, "claude"_intern);
            EXPECT_EQ(_chats.Find(*allowed)->title, "Claude 1");
        }

        TEST_F(TerminalChatsTest, BeginSaysUnavailableWhenTheProgramWentMissingAndStartsNothing) {
            _hasAgents = true;
            const std::expected<TerminalChatId, String> added = _chats.Add("claude"_intern);
            ASSERT_TRUE(added);
            _hasAgents = false;

            EXPECT_EQ(_chats.Begin(*added), TerminalBeginResult::Unavailable);

            EXPECT_EQ(_chats.Find(*added)->message, "claude was not found on PATH");
            EXPECT_EQ(_chats.Find(*added)->phase, TerminalSessionPhase::NotStarted);
            EXPECT_EQ(_issued, 0);
        }

        TEST_F(TerminalChatsTest, TitlesCountPerKindOneAboveTheHighestInTheList) {
            _hasAgents = true;
            const TerminalChatId shell1 = AddShell();
            const std::expected<TerminalChatId, String> claude1 = _chats.Add("claude"_intern);
            const TerminalChatId shell2 = AddShell();
            ASSERT_TRUE(claude1);
            const std::expected<TerminalChatId, String> claude2 = _chats.Add("claude"_intern);
            ASSERT_TRUE(claude2);

            EXPECT_EQ(_chats.Find(shell1)->title, "Shell 1");
            EXPECT_EQ(_chats.Find(shell2)->title, "Shell 2");
            EXPECT_EQ(_chats.Find(*claude1)->title, "Claude 1");
            EXPECT_EQ(_chats.Find(*claude2)->title, "Claude 2");

            ASSERT_TRUE(_chats.Close(shell1));
            EXPECT_EQ(_chats.Find(*_chats.Add(EditorAgentKeys::shell))->title, "Shell 3") << "the highest stays, a gap below it is not refilled";
        }

        TEST_F(TerminalChatsTest, TheIdsOfClosedChatsAreNeverReused) {
            const TerminalChatId first = AddShell();
            ASSERT_TRUE(_chats.Close(first));
            const TerminalChatId second = AddShell();
            EXPECT_GT(second, first);
        }

        TEST_F(TerminalChatsTest, AnInactiveChatKeepsDrainingAndItsEndIsSeen) {
            _chats.SetProgram(TestShellArguments(kEndsAtOnce));
            const TerminalChatId first = AddBegunShell();
            _chats.SetProgram(TestShellArguments(kShowEnvironment));
            const TerminalChatId second = AddBegunShell();

            ASSERT_TRUE(WaitForPhase(first, TerminalSessionPhase::Exited));
            EXPECT_EQ(_chats.Find(first)->exitCode, 0);
            EXPECT_EQ(_chats.Find(second)->phase, TerminalSessionPhase::Running);
            EXPECT_EQ(_revoked, Vector<String>{String("terminal-1")});
            EXPECT_TRUE(Contains(RunsText(_chats.GetSession(first)->GetView()), "gone"));
        }

        TEST_F(TerminalChatsTest, ACloseRequestOfARunningChatWaitsForAnAnswerAndOneThatIsNotRunningClosesAtOnce) {
            const TerminalChatId running = AddBegunShell();
            _chats.SetProgram(TestShellArguments(kEndsAtOnce));
            const TerminalChatId ended = AddBegunShell();
            ASSERT_TRUE(WaitForPhase(ended, TerminalSessionPhase::Exited));
            const TerminalChatId idle = AddShell();

            _chats.RequestClose(ended);
            EXPECT_EQ(_chats.GetCount(), 3u) << "nothing is destroyed inside the call: a draw may still hold the session";
            _chats.Update();
            EXPECT_EQ(_chats.GetCount(), 2u);
            _chats.RequestClose(idle);
            _chats.Update();
            EXPECT_EQ(_chats.GetCount(), 1u);
            EXPECT_FALSE(_chats.GetPendingClose());

            _chats.RequestClose(running);
            _chats.Update();
            EXPECT_EQ(_chats.GetPendingClose(), running);
            EXPECT_EQ(_chats.GetCount(), 1u);
            EXPECT_EQ(RevokedCount("terminal-1"), 0u);

            _chats.CancelClose();
            EXPECT_FALSE(_chats.GetPendingClose());
            EXPECT_EQ(_chats.GetCount(), 1u);

            _chats.RequestClose(running);
            _chats.Update();
            EXPECT_TRUE(_chats.ConfirmClose());
            EXPECT_EQ(_chats.GetCount(), 0u);
            EXPECT_EQ(RevokedCount("terminal-1"), 1u);
            EXPECT_FALSE(_chats.ConfirmClose());
        }

        TEST_F(TerminalChatsTest, ClosingAChatEndsTheFlowThatNamedIt) {
            const TerminalChatId id = AddBegunShell();
            _chats.RequestClose(id);
            _chats.Update();
            ASSERT_EQ(_chats.GetPendingClose(), id);

            ASSERT_TRUE(_chats.Close(id));
            EXPECT_FALSE(_chats.GetPendingClose());
        }

        TEST_F(TerminalChatsTest, TheVersionMovesWithAddCloseAndRestoreOnly) {
            const uint32_t start = _chats.GetVersion();
            const TerminalChatId id = AddShell();
            EXPECT_GT(_chats.GetVersion(), start);

            const uint32_t added = _chats.GetVersion();
            ASSERT_EQ(_chats.Begin(id), TerminalBeginResult::Started);
            _chats.Update();
            EXPECT_EQ(_chats.GetVersion(), added);

            ASSERT_TRUE(_chats.Close(id));
            EXPECT_GT(_chats.GetVersion(), added);
        }

        TEST_F(TerminalChatsTest, RestoreBringsTheChatsBackNotBegunAndStartsNothing) {
            _hasAgents = true;
            const Vector<TerminalRestoredChat> saved = {{3, "claude"_intern, "Claude 2"}, {5, EditorAgentKeys::shell, "Shell 1"}};

            _chats.Restore(saved, 9);

            ASSERT_EQ(_chats.GetCount(), 2u);
            EXPECT_EQ(_chats.GetView(0).id, 3u);
            EXPECT_EQ(_chats.GetView(0).title, "Claude 2");
            EXPECT_EQ(_chats.GetView(1).title, "Shell 1");
            EXPECT_EQ(_chats.GetView(0).phase, TerminalSessionPhase::NotStarted);
            EXPECT_EQ(_issued, 0);
            EXPECT_GT(_chats.GetVersion(), 0u);
            EXPECT_EQ(_chats.Snapshot().nextChatId, 9u);
            EXPECT_EQ(_chats.Snapshot().chats.size(), 2u);
            EXPECT_EQ(_chats.Snapshot().chats[0].title, "Claude 2");
            EXPECT_EQ(_chats.Find(*_chats.Add("claude"_intern))->title, "Claude 3") << "a restored title counts for the next one";
        }

        TEST_F(TerminalChatsTest, RestoreDropsABadKindAZeroAndARepeatedIdAndCleansTheTitle) {
            const Vector<TerminalRestoredChat> saved = {
                {1, PoolString(), "Bad"}, {0, EditorAgentKeys::shell, "Zero"}, {2, EditorAgentKeys::shell, "My\x1b[31m shell\n"}, {2, EditorAgentKeys::shell, "Again"}, {4, EditorAgentKeys::shell, ""},
            };

            _chats.Restore(saved, 0);

            ASSERT_EQ(_chats.GetCount(), 2u);
            EXPECT_EQ(_chats.GetView(0).title, "My[31m shell");
            EXPECT_EQ(_chats.GetView(1).id, 4u);
            EXPECT_EQ(_chats.GetView(1).title, "Shell 1") << "an empty title is made as Add makes it";
        }

        TEST_F(TerminalChatsTest, RestoreStopsAtTheCapAndNeverReusesAnIdItSaw) {
            Vector<TerminalRestoredChat> saved;
            for (uint32_t id = 1; id <= kMaxTerminalChats + 3; ++id) {
                saved.push_back({id * 10, EditorAgentKeys::shell, Format("Shell {}", id)});
            }

            _chats.Restore(saved, 2);

            EXPECT_EQ(_chats.GetCount(), kMaxTerminalChats);
            EXPECT_FALSE(_chats.Add(EditorAgentKeys::shell));
            ASSERT_TRUE(_chats.Close(10));
            const TerminalChatId next = AddShell();
            EXPECT_GT(next, kMaxTerminalChats * 10u) << "above every id restored, a lower stored counter does not matter";
        }

        TEST_F(TerminalChatsTest, ARestoredChatWhoseProgramIsMissingIsKeptAndBeginSaysWhy) {
            const Vector<TerminalRestoredChat> saved = {{1, "gemini"_intern, "Gemini 1"}};

            _chats.Restore(saved, 0);

            ASSERT_EQ(_chats.GetCount(), 1u);
            EXPECT_EQ(_chats.Begin(1), TerminalBeginResult::Unavailable);
            EXPECT_EQ(_chats.Find(1)->message, "gemini was not found on PATH");
        }

        TEST_F(TerminalChatsTest, AKeyWithNoAgentIsRefusedByAdd) {
            _hasAgents = true;

            const std::expected<TerminalChatId, String> refused = _chats.Add("my-agent"_intern);

            ASSERT_FALSE(refused);
            EXPECT_EQ(refused.error(), "No agent \"my-agent\" in the list");
            EXPECT_EQ(_chats.GetCount(), 0u);
        }

        TEST_F(TerminalChatsTest, ARestoredChatOfAKeyTheListLacksSaysSoAndBeginsOnceTheUserFileNamesIt) {
            _hasAgents = true;
            const Path userFile(_folder.PathOf(kEditorAgentsFileName.data()));
            _chats.SetAgentsFile(userFile);
            const Vector<TerminalRestoredChat> saved = {{1, "my-agent"_intern, "Mine 2"}};

            _chats.Restore(saved, 0);

            ASSERT_EQ(_chats.GetCount(), 1u);
            EXPECT_EQ(_chats.GetView(0).title, "Mine 2");
            EXPECT_EQ(_chats.Begin(1), TerminalBeginResult::Unavailable);
            EXPECT_EQ(_chats.Find(1)->message, "No agent \"my-agent\" in the list");
            EXPECT_EQ(_issued, 0);

            _folder.Write(kEditorAgentsFileName.data(), R"(<root><agent key="my-agent" label="Mine" program="mine"/></root>)");

            EXPECT_EQ(_chats.Begin(1), TerminalBeginResult::Started);
            const std::expected<TerminalChatId, String> next = _chats.Add("my-agent"_intern);
            ASSERT_TRUE(next);
            EXPECT_EQ(_chats.Find(*next)->title, "Mine 3") << "the title read while the key was gone counts";
        }

        TEST_F(TerminalChatsTest, AChatsClientRemembersTheGenerationOfTheServerThatIssuedIt) {
            const TerminalChatId id = AddShell();
            _generation = 4;

            ASSERT_EQ(_chats.Begin(id), TerminalBeginResult::Started);

            EXPECT_EQ(_chats.Find(id)->serverGeneration, 4u);
            _generation = 5;
            EXPECT_EQ(_chats.GetServerState().generation, 5u);
            EXPECT_EQ(_chats.Find(id)->serverGeneration, 4u) << "the view keeps the issuing generation, the caller compares";
        }

    }  // namespace

    TEST(TerminalChatFolderTest, AnOpenProjectIsTheFolder) {
        EXPECT_EQ(ChooseTerminalChatFolder(Path("/p"), {Path("/e"), Path("/g")}, false, "/home"), "/p");
    }

    TEST(TerminalChatFolderTest, AGameRootInsideTheEnginesCheckoutGivesTheCheckout) {
        EXPECT_EQ(ChooseTerminalChatFolder(Path(), {Path("/e"), Path("/e/tools/demo")}, false, "/home"), "/e");
    }

    TEST(TerminalChatFolderTest, AGameRepositoryOfItsOwnIsTheFolder) {
        EXPECT_EQ(ChooseTerminalChatFolder(Path(), {Path("/g/engine"), Path("/g")}, false, "/home"), "/g");
        EXPECT_EQ(ChooseTerminalChatFolder(Path(), {Path("/e"), Path("/elsewhere/g")}, false, "/home"), "/elsewhere/g");
    }

    TEST(TerminalChatFolderTest, ASealedPackageOrNoRootsGivesHome) {
        EXPECT_EQ(ChooseTerminalChatFolder(Path(), {Path("/App/content/engine"), Path("/App/content/app")}, true, "/home"), "/home");
        EXPECT_EQ(ChooseTerminalChatFolder(Path(), {}, false, "/home"), "/home");
    }

    TEST(TerminalAgentHintTest, ADevelopersChatKeepsTheNeutralHint) {
        EXPECT_EQ(ChooseTerminalAgentHint(Path(), false, false, true), TerminalAgentHint::Neutral);
    }

    TEST(TerminalAgentHintTest, AnEditorWithNoProjectsInASealedPackageGetsNoProjectWhateverTheGameSays) {
        EXPECT_EQ(ChooseTerminalAgentHint(Path(), true, false, false), TerminalAgentHint::NoProject);
        EXPECT_EQ(ChooseTerminalAgentHint(Path(), true, true, false), TerminalAgentHint::NoProject);
    }

    TEST(TerminalAgentHintTest, AnOpenProjectIsContentEvenWhereTheEditorOffersNoProjects) {
        EXPECT_EQ(ChooseTerminalAgentHint(Path("/e"), true, false, false), TerminalAgentHint::Content);
        EXPECT_EQ(ChooseTerminalAgentHint(Path("/e"), true, true, false), TerminalAgentHint::Content);
    }

    TEST(TerminalAgentHintTest, WithoutASealedPackageMissingProjectsChangeNothing) {
        EXPECT_EQ(ChooseTerminalAgentHint(Path(), false, false, false), TerminalAgentHint::Neutral);
        EXPECT_EQ(ChooseTerminalAgentHint(Path(), false, true, false), TerminalAgentHint::Content);
    }

    TEST(TerminalAgentHintTest, EveryCombinationWithAFactIsContent) {
        for (int mask = 1; mask < 8; ++mask) {
            const Path project = (mask & 1) != 0 ? Path("/e") : Path();
            EXPECT_EQ(ChooseTerminalAgentHint(project, (mask & 2) != 0, (mask & 4) != 0, true), TerminalAgentHint::Content) << mask;
        }
    }

}  // namespace BECore::Tests
