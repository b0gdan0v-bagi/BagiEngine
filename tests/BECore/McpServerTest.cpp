// The editor's MCP server over a real socket: the test thread is the main thread of the editor and drains the control service.

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/HttpTestClient.h>
#include <BECore/Mcp/McpTable.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <RemoteControl/McpServer.h>
#include <gtest/gtest.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        constexpr StringView kServerToken = "0123456789abcdef";

        constexpr const char* kTable = R"({"server":"test","instructions":"",
            "tools":[{"name":"poke","description":"","inputSchema":{"type":"object"},"run":"call","renames":{},"writes":false,"endsGroup":false},
            {"name":"put","description":"","inputSchema":{"type":"object"},"run":"call","renames":{},"writes":true,"endsGroup":false},
            {"name":"save","description":"","inputSchema":{"type":"object"},"run":"call","renames":{},"writes":false,"endsGroup":true}],
            "guide":{},"scriptGuide":"","hints":{},"deniedBuiltIns":[]})";

        constexpr const char* kPromptTable = R"({"server":"test","instructions":"",
            "tools":[{"name":"poke","description":"","inputSchema":{"type":"object"},"run":"call","renames":{},"writes":false,"endsGroup":false}],
            "guide":{},"scriptGuide":"","hints":{},"deniedBuiltIns":[],
            "recipes":[{"topic":"tools","recipe":"undo","title":"Undo","keywords":[],"text":"## Undo\n"}],
            "prompts":[{"name":"p","title":"T","description":"D","argument":{"name":"request","description":"R"},"intro":"I","reads":[{"topic":"tools","recipe":"undo"}]}]})";

        /// The table of a server that serves a job's status next to `poke`
        constexpr const char* kJobTable = R"({"server":"test","instructions":"",
            "tools":[{"name":"poke","description":"","inputSchema":{"type":"object"},"run":"call","renames":{},"writes":false,"endsGroup":false},
                     {"name":"job_status","description":"","inputSchema":{"type":"object","properties":{"id":{},"wait":{}}},"run":"call","renames":{},"writes":false,"endsGroup":false}],
            "guide":{},"scriptGuide":"","hints":{},"deniedBuiltIns":[]})";

        /// A job kind the test ends by hand
        class HandKind : public IControlJobKind {
        public:
            bool running = true;

            uint64_t GetOperation() const override {
                return 1;
            }

            bool IsRunning() const override {
                return running;
            }

            void Read(ControlJobReading& reading) override {
                reading.state = running ? ControlJobState::Running : ControlJobState::Succeeded;
            }

            ControlJobLineWindow ReadLines(uint64_t, size_t, Vector<ControlJobLine>&) override {
                return {};
            }

            void Cancel() override {}
        };

        Vector<String> SplitLines(StringView text) {
            Vector<String> lines;
            while (!text.empty()) {
                const size_t end = text.find('\n');
                lines.emplace_back(text.substr(0, end));
                text.remove_prefix(end == StringView::npos ? text.size() : end + 1);
            }
            return lines;
        }

        /// Every file of @p folder, one after the other
        String ReadJournal(const String& folder) {
            String text;
            const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView name, FileKind) {
                text += ReadTextFile(Format("{}/{}", folder, name)).value_or("");
                return true;
            });
            EXPECT_TRUE(walked.has_value());
            return text;
        }

        constexpr StringView kPoke = R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"poke"}})";
        constexpr StringView kPut = R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"put"}})";
        constexpr StringView kSave = R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"save"}})";

        class McpServerTest : public ::testing::Test {
        protected:
            /// The fakes of the edit group: they log `<method>:<client>` in the order the main thread runs them, and `history` says what _groupOpen says
            void RegisterGroupFakes() {
                for (const StringView method : {"edit_begin", "edit_commit", "put", "save"}) {
                    _service.RegisterHandler(String(method), [this, method](ControlCall& call) {
                        _log.push_back(Format("{}:{}", method, call.GetClient() != nullptr ? call.GetClient()->GetName() : String()));
                        if (method == "edit_begin") {
                            _groupOpen = true;
                            _label = GetParamString(call.Params(), "label").value_or(String());
                        } else if (method == "edit_commit") {
                            _groupOpen = false;
                        }
                        call.Reply([](JsonWriter& writer) {
                            writer.BeginObject();
                            writer.EndObject();
                        });
                    });
                }
                _service.RegisterHandler("history", [this](ControlCall& call) {
                    ++_asks;
                    call.Reply([open = _groupOpen](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.Key("group");
                        if (open) {
                            writer.BeginObject();
                            writer.Member("label", "open");
                            writer.EndObject();
                        } else {
                            writer.Null();
                        }
                        writer.EndObject();
                    });
                });
            }

            void SetUp() override {
                auto table = McpTable::Parse(kTable);
                ASSERT_TRUE(table.has_value()) << table.error().c_str();
                _table = std::move(*table);
                RegisterGroupFakes();
                _service.RegisterHandler("poke", [this](ControlCall& call) {
                    ++_pokes;
                    _caller = call.GetClient() != nullptr ? call.GetClient()->GetName() : String();
                    call.Reply([](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.Member("poked", true);
                        writer.EndObject();
                    });
                });
            }

            uint16_t Start(McpServer& server) {
                const auto port = server.Start(0);
                EXPECT_TRUE(port.has_value()) << (port ? "" : port.error().message.c_str());
                return port.value_or(0);
            }

            McpServerSettings Settings(std::chrono::milliseconds callTimeout = kWaitLimit) {
                McpServerSettings settings;
                settings.token = String(kServerToken.data(), kServerToken.size());
                settings.callTimeout = callTimeout;
                return settings;
            }

            /// Sends @p body and drains the service until the server ends the connection
            String Post(uint16_t port, StringView body, StringView token = kServerToken) {
                Socket client = ConnectLocal(port);
                EXPECT_TRUE(client.SendAll(BytesOfText(MakeMcpPost(body, token))));
                client.SetReceiveTimeout(5ms);
                String response;
                Array<uint8_t, 4096> chunk;
                EXPECT_TRUE(WaitUntil([&] {
                    _service.Drain();
                    const auto received = client.Receive(Span<uint8_t>(chunk.data(), chunk.size()));
                    if (received) {
                        response.append(reinterpret_cast<const char*>(chunk.data()), *received);
                    }
                    return !received && received.error() != SocketError::TimedOut;
                }));
                return response;
            }

            ControlService _service;
            IntrusivePtr<McpTable> _table;
            int _pokes = 0;
            String _caller;
            Vector<String> _log;
            bool _groupOpen = false;
            int _asks = 0;
            String _label;
        };

    }  // namespace

    TEST_F(McpServerTest, AToolCallRunsOnTheDrainingThreadAsTheClientMcp) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);

        const String response = Post(port, kPoke);

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kOk)) << response.c_str();
        // The result of the method is the text of the content, so it stands escaped
        EXPECT_NE(response.find(R"({\"poked\":true})"), String::npos) << response.c_str();
        EXPECT_EQ(_pokes, 1);
        EXPECT_EQ(_caller, "mcp");
    }

    TEST_F(McpServerTest, PromptsAreServedWithTheTokenAndWithNoEditorCallPosted) {
        auto table = McpTable::Parse(kPromptTable);
        ASSERT_TRUE(table.has_value()) << table.error().c_str();
        McpServer server(_service, *table, Settings());
        const uint16_t port = Start(server);
        constexpr StringView list = R"({"jsonrpc":"2.0","id":4,"method":"prompts/list"})";

        const String listed = Post(port, list);
        EXPECT_TRUE(HasHttpStatus(listed, HttpStatus::kOk)) << listed.c_str();
        EXPECT_NE(listed.find(R"("name":"p")"), String::npos) << listed.c_str();
        EXPECT_TRUE(HasHttpStatus(Post(port, list, "0123456789abcdee"), HttpStatus::kUnauthorized));
        EXPECT_EQ(_pokes, 0);
    }

    TEST_F(McpServerTest, ANotificationIsAcceptedWithNoBody) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);

        const String response = Post(port, R"({"jsonrpc":"2.0","method":"notifications/initialized"})");

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kAccepted)) << response.c_str();
        EXPECT_TRUE(StringView(response).ends_with("\r\n\r\n")) << response.c_str();
    }

    TEST_F(McpServerTest, AnotherTokenReachesNothing) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);

        const String response = Post(port, kPoke, "0123456789abcdee");

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kUnauthorized)) << response.c_str();
        _service.Drain();
        EXPECT_EQ(_pokes, 0);
    }

    TEST_F(McpServerTest, AnIssuedTokenReachesTheServerAsItsOwnClient) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto first = server.IssueClient("agent");
        const auto second = server.IssueClient("agent");

        EXPECT_EQ(first.name, "agent-1");
        EXPECT_EQ(second.name, "agent-2");
        EXPECT_NE(first.token, second.token);
        EXPECT_NE(first.token, kServerToken);

        EXPECT_TRUE(HasHttpStatus(Post(port, kPoke, first.token), HttpStatus::kOk));
        EXPECT_EQ(_caller, "agent-1");
        EXPECT_TRUE(HasHttpStatus(Post(port, kPoke, second.token), HttpStatus::kOk));
        EXPECT_EQ(_caller, "agent-2");
        EXPECT_TRUE(HasHttpStatus(Post(port, kPoke), HttpStatus::kOk));
        EXPECT_EQ(_caller, "mcp");
        EXPECT_EQ(server.GetClientNames(), (Vector<String>{"agent-1", "agent-2"}));
    }

    TEST_F(McpServerTest, ARevokedTokenIsRefusedAndTheOthersStay) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto first = server.IssueClient("agent");
        const auto second = server.IssueClient("agent");

        EXPECT_TRUE(server.RevokeClient("agent-1"));

        EXPECT_TRUE(HasHttpStatus(Post(port, kPoke, first.token), HttpStatus::kUnauthorized));
        EXPECT_EQ(_pokes, 0);
        EXPECT_TRUE(HasHttpStatus(Post(port, kPoke, second.token), HttpStatus::kOk));
        EXPECT_TRUE(HasHttpStatus(Post(port, kPoke), HttpStatus::kOk));
        EXPECT_EQ(_pokes, 2);
        EXPECT_FALSE(server.RevokeClient("agent-1"));
        // A name is never reused
        EXPECT_EQ(server.IssueClient("agent").name, "agent-3");
    }

    TEST_F(McpServerTest, TheSeventeenthIssuedTokenRevokesTheOldest) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto oldest = server.IssueClient("agent");
        for (size_t i = 1; i < McpServer::kMaxIssuedClients; ++i) {
            static_cast<void>(server.IssueClient("agent"));
        }
        ASSERT_EQ(server.GetClientNames().size(), McpServer::kMaxIssuedClients);

        const auto newest = server.IssueClient("agent");

        EXPECT_EQ(server.GetClientNames().size(), McpServer::kMaxIssuedClients);
        EXPECT_TRUE(HasHttpStatus(Post(port, kPoke, oldest.token), HttpStatus::kUnauthorized));
        EXPECT_TRUE(HasHttpStatus(Post(port, kPoke, newest.token), HttpStatus::kOk));
    }

    TEST_F(McpServerTest, EveryToolCallIsOneLineOfTheJournalAndNoTokenIsInIt) {
        TestTempFolder folder("mcp_server_journal");
        McpServerSettings settings = Settings();
        settings.journal.folder = folder.PathOf("journal");
        McpServer server(_service, _table, std::move(settings));
        const uint16_t port = Start(server);
        const auto issued = server.IssueClient("agent");

        Post(port, kPoke);
        Post(port, kPoke, issued.token);
        Post(port, R"({"jsonrpc":"2.0","id":4,"method":"tools/list"})");
        Post(port, kPoke, "0123456789abcdee");

        const String text = ReadJournal(folder.PathOf("journal"));
        const Vector<String> lines = SplitLines(text);
        ASSERT_EQ(lines.size(), 2u) << text.c_str();
        EXPECT_NE(lines[0].find(R"("client":"mcp")"), String::npos) << lines[0].c_str();
        EXPECT_NE(lines[0].find(R"("tool":"poke")"), String::npos) << lines[0].c_str();
        EXPECT_NE(lines[0].find(R"("ok":true)"), String::npos) << lines[0].c_str();
        EXPECT_NE(lines[1].find(R"("client":"agent-1")"), String::npos) << lines[1].c_str();
        EXPECT_EQ(text.find(kServerToken.data()), String::npos);
        EXPECT_EQ(text.find(issued.token), String::npos);
    }

    TEST_F(McpServerTest, TheCallsOfAnIssuedClientAreTalliedUnderItsNameWithNoJournalFolderAndNoToken) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto issued = server.IssueClient("agent");

        Post(port, kPoke, issued.token);
        Post(port, R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"no_such_tool"}})", issued.token);
        Post(port, kPoke);

        const Vector<McpClientStats> stats = server.GetClientStats();
        ASSERT_EQ(stats.size(), 2u);
        const McpClientStats& agent = At(stats, 0);
        EXPECT_EQ(agent.client, "agent-1");
        EXPECT_EQ(agent.calls, 2u);
        EXPECT_EQ(agent.errors, 1u);
        EXPECT_EQ(agent.lastTool, "no_such_tool");
        EXPECT_FALSE(agent.lastError.empty());
        EXPECT_EQ(At(stats, 1).client, "mcp");
        EXPECT_EQ(agent.lastError.find(issued.token), String::npos);
    }

    TEST_F(McpServerTest, ARevokedClientsTallyIsDropped) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto issued = server.IssueClient("agent");
        const auto other = server.IssueClient("agent");
        Post(port, kPoke, issued.token);
        Post(port, kPoke, other.token);

        EXPECT_TRUE(server.RevokeClient(issued.name));

        const Vector<McpClientStats> stats = server.GetClientStats();
        ASSERT_EQ(stats.size(), 1u);
        EXPECT_EQ(At(stats, 0).client, other.name);
    }

    TEST_F(McpServerTest, ACallThatFailsIsOkFalseInTheJournal) {
        TestTempFolder folder("mcp_server_journal_failed");
        McpServerSettings settings = Settings();
        settings.journal.folder = folder.PathOf("journal");
        McpServer server(_service, _table, std::move(settings));
        const uint16_t port = Start(server);

        Post(port, R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"no_such_tool"}})");

        const String text = ReadJournal(folder.PathOf("journal"));
        EXPECT_NE(text.find(R"("tool":"no_such_tool")"), String::npos) << text.c_str();
        EXPECT_NE(text.find(R"("ok":false)"), String::npos) << text.c_str();
        EXPECT_NE(text.find(R"("error":)"), String::npos) << text.c_str();
    }

    // The edit group of an issued client and of a turn: the fakes log what the main thread ran, `edit_begin` and `edit_commit` as the client that posted them

    TEST_F(McpServerTest, TwoWritesOfOneIssuedClientAreOneGroupAuthoredByIt) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto client = server.IssueClient("terminal");

        Post(port, kPut, client.token);
        Post(port, kPut, client.token);

        EXPECT_EQ(_log, (Vector<String>{"edit_begin:terminal-1", "put:terminal-1", "put:terminal-1"}));
        EXPECT_EQ(_label, "Agent terminal-1");
    }

    TEST_F(McpServerTest, AWriteOfAnotherIssuedClientCommitsTheGroupOfTheFirst) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto first = server.IssueClient("terminal");
        const auto second = server.IssueClient("terminal");

        Post(port, kPut, first.token);
        Post(port, kPut, second.token);

        EXPECT_EQ(_log, (Vector<String>{"edit_begin:terminal-1", "put:terminal-1", "edit_commit:terminal-1", "edit_begin:terminal-2", "put:terminal-2"}));
    }

    TEST_F(McpServerTest, AWriteOfTheLastingTokenCommitsTheGroupsOfIssuedClientsFirst) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto client = server.IssueClient("terminal");

        Post(port, kPut, client.token);
        Post(port, kPut);

        EXPECT_EQ(_log, (Vector<String>{"edit_begin:terminal-1", "put:terminal-1", "edit_commit:terminal-1", "put:mcp"}));
    }

    TEST_F(McpServerTest, AToolThatSplitsTheHistoryCommitsTheGroupBeforeIt) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto client = server.IssueClient("terminal");

        Post(port, kSave, client.token);
        Post(port, kPut, client.token);
        Post(port, kSave, client.token);
        Post(port, kSave, client.token);

        // The first save finds no group of its own to commit; the second ends the one the write opened
        EXPECT_EQ(_log, (Vector<String>{"save:terminal-1", "edit_begin:terminal-1", "put:terminal-1", "edit_commit:terminal-1", "save:terminal-1", "save:terminal-1"}));
    }

    TEST_F(McpServerTest, AToolThatNeitherWritesNorSplitsOpensNothing) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto client = server.IssueClient("terminal");

        Post(port, kPoke, client.token);

        EXPECT_EQ(_log, Vector<String>{});
        EXPECT_EQ(_asks, 0);
        EXPECT_EQ(_pokes, 1);
    }

    TEST_F(McpServerTest, AGroupThatTheEditorLostIsBegunAgain) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto client = server.IssueClient("terminal");

        Post(port, kPut, client.token);
        _groupOpen = false;  // a Play took it
        Post(port, kPut, client.token);

        EXPECT_EQ(_log, (Vector<String>{"edit_begin:terminal-1", "put:terminal-1", "edit_begin:terminal-1", "put:terminal-1"}));
    }

    TEST_F(McpServerTest, AnIdleGroupIsCommittedOnceWhenTheThresholdPasses) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto client = server.IssueClient("terminal");
        Post(port, kPut, client.token);
        const auto now = std::chrono::steady_clock::now();
        _log.clear();

        server.CommitIdleGroups(now);
        _service.Drain();
        EXPECT_EQ(_log, Vector<String>{});

        server.CommitIdleGroups(now + McpServer::kGroupIdleCommit);
        _service.Drain();
        server.CommitIdleGroups(now + McpServer::kGroupIdleCommit * 2);
        _service.Drain();
        EXPECT_EQ(_log, Vector<String>{"edit_commit:terminal-1"});
    }

    TEST_F(McpServerTest, ARevokedClientHasItsGroupCommittedAndItsTokenRefused) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto client = server.IssueClient("terminal");
        Post(port, kPut, client.token);

        EXPECT_TRUE(server.RevokeClient("terminal-1"));
        _service.Drain();

        EXPECT_EQ(_log, (Vector<String>{"edit_begin:terminal-1", "put:terminal-1", "edit_commit:terminal-1"}));
        EXPECT_TRUE(HasHttpStatus(Post(port, kPut, client.token), HttpStatus::kUnauthorized));
        EXPECT_EQ(_log.size(), 3U);
    }

    TEST_F(McpServerTest, TheEvictedClientsTallyIsDropped) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto oldest = server.IssueClient("agent");
        Post(port, kPoke, oldest.token);
        ASSERT_EQ(server.GetClientStats().size(), 1u);

        for (size_t i = 0; i < McpServer::kMaxIssuedClients; ++i) {
            static_cast<void>(server.IssueClient("agent"));
        }

        EXPECT_TRUE(server.GetClientStats().empty());
    }

    TEST_F(McpServerTest, TheEvictedClientHasItsGroupCommitted) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto oldest = server.IssueClient("terminal");
        Post(port, kPut, oldest.token);
        for (size_t i = 1; i < McpServer::kMaxIssuedClients; ++i) {
            static_cast<void>(server.IssueClient("terminal"));
        }
        _log.clear();

        static_cast<void>(server.IssueClient("terminal"));
        _service.Drain();

        EXPECT_EQ(_log, Vector<String>{"edit_commit:terminal-1"});
    }

    TEST_F(McpServerTest, TheEndOfTheServerCommitsTheGroupsOfIssuedClients) {
        UniquePtr<McpServer> server = MakeUnique<McpServer>(_service, _table, Settings());
        const uint16_t port = Start(*server);
        const auto client = server->IssueClient("terminal");
        Post(port, kPut, client.token);

        server.reset();
        _service.Drain();

        EXPECT_EQ(_log, (Vector<String>{"edit_begin:terminal-1", "put:terminal-1", "edit_commit:terminal-1"}));
    }

    TEST_F(McpServerTest, ATurnBeginsAtItsFirstWriteAndCommitsAtItsEnd) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);

        const String token = server.BeginTurn("agentchat", "Chat turn");
        Post(port, kPoke, token);
        EXPECT_EQ(_log, Vector<String>{});
        Post(port, kPut, token);
        Post(port, kPut, token);
        server.EndTurn();
        _service.Drain();

        EXPECT_EQ(_log, (Vector<String>{"edit_begin:agentchat", "put:agentchat", "put:agentchat", "edit_commit:agentchat"}));
        EXPECT_EQ(_label, "Chat turn");
        EXPECT_TRUE(HasHttpStatus(Post(port, kPut, token), HttpStatus::kUnauthorized));
    }

    TEST_F(McpServerTest, TheEndOfATurnWithNoWriteLeavesTheGroupOfAnIssuedClient) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto client = server.IssueClient("terminal");
        Post(port, kPut, client.token);

        static_cast<void>(server.BeginTurn("agentchat", "Chat turn"));
        server.EndTurn();
        _service.Drain();

        EXPECT_EQ(_log, (Vector<String>{"edit_begin:terminal-1", "put:terminal-1"}));
    }

    TEST_F(McpServerTest, AnIssuedClientNeverCommitsTheGroupOfATurn) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        const auto client = server.IssueClient("terminal");
        const String token = server.BeginTurn("agentchat", "Chat turn");
        Post(port, kPut, token);
        _log.clear();

        // The gate refuses this write while the turn's group is open; the server does not take the group away from the chat
        Post(port, kPut, client.token);
        EXPECT_EQ(_log, Vector<String>{"put:terminal-1"});

        server.EndTurn();
        _service.Drain();
        EXPECT_EQ(_log, (Vector<String>{"put:terminal-1", "edit_commit:agentchat"}));
    }

    TEST(McpSetupTextTest, IsThreeLinesOfShell) {
        EXPECT_EQ(MakeMcpSetupText(8123, "abc"), "export BAGI_MCP_URL=http://127.0.0.1:8123/mcp\n"
                                                 "export BAGI_MCP_TOKEN=abc\n"
                                                 "claude mcp add --transport http bagi-editor \"$BAGI_MCP_URL\" --header \"Authorization: Bearer $BAGI_MCP_TOKEN\"");
    }

    TEST_F(McpServerTest, ACallTheEditorDoesNotAnswerInTimeIsARefusalOfItsId) {
        McpServer server(_service, _table, Settings(50ms));
        const uint16_t port = Start(server);

        // Nobody drains until the answer is here
        Socket client = ConnectLocal(port);
        ASSERT_TRUE(client.SendAll(BytesOfText(MakeMcpPost(kPoke, kServerToken))));
        const String response = ReadToEnd(client);

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kOk)) << response.c_str();
        EXPECT_NE(response.find("\"id\":3"), String::npos) << response.c_str();
        EXPECT_NE(response.find("\"isError\":true"), String::npos) << response.c_str();
        EXPECT_NE(response.find("timeout:"), String::npos) << response.c_str();
        // It stayed queued and runs when the editor comes to it, with nobody left to tell
        _service.Drain();
        EXPECT_EQ(_pokes, 1);
    }

    TEST_F(McpServerTest, AWaitingJobStatusLeavesTheQueueFreeAndAnswersWhenTheJobEnds) {
        auto table = McpTable::Parse(kJobTable);
        ASSERT_TRUE(table.has_value()) << table.error().c_str();
        RegisterJobsControl(_service);
        HandKind kind;
        const ControlJobKindHandle handle = _service.Jobs().RegisterKind("hand", kind);
        const auto id = _service.Jobs().Adopt("hand", {}, 0);
        ASSERT_TRUE(id.has_value());
        // The wait is below the call timeout, so a waiting tool never ends in "may still run"
        McpServer server(_service, *table, Settings());
        const uint16_t port = Start(server);
        const String waiting = Format(R"({{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{{"name":"job_status","arguments":{{"id":"{}","wait":30}}}}}})", *id);
        Socket status = ConnectLocal(port);
        ASSERT_TRUE(status.SendAll(BytesOfText(MakeMcpPost(waiting, kServerToken))));
        ASSERT_TRUE(WaitUntil([&] { return _service.HasQueuedRequests(); }));
        // The status is parked at this drain: it holds no barrier
        _service.Drain();
        _service.EndFrame();

        // A call behind it is answered at once, while the status is still waiting
        const String poked = Post(port, kPoke);
        EXPECT_NE(poked.find(R"({\"poked\":true})"), String::npos) << poked.c_str();
        EXPECT_TRUE(_service.HasPendingCall());

        kind.running = false;
        status.SetReceiveTimeout(5ms);
        String response;
        Array<uint8_t, 4096> chunk;
        EXPECT_TRUE(WaitUntil([&] {
            _service.Drain();
            _service.EndFrame();
            const auto received = status.Receive(Span<uint8_t>(chunk.data(), chunk.size()));
            if (received) {
                response.append(reinterpret_cast<const char*>(chunk.data()), *received);
            }
            return !received && received.error() != SocketError::TimedOut;
        }));
        EXPECT_NE(response.find(R"(\"state\":\"succeeded\")"), String::npos) << response.c_str();
        EXPECT_NE(response.find("\"id\":7"), String::npos) << response.c_str();
    }

    TEST_F(McpServerTest, StopEndsACallThatWaitsForTheStoppingThread) {
        UniquePtr<McpServer> server = MakeUnique<McpServer>(_service, _table, Settings());
        const uint16_t port = Start(*server);
        Socket client = ConnectLocal(port);
        ASSERT_TRUE(client.SendAll(BytesOfText(MakeMcpPost(kPoke, kServerToken))));
        ASSERT_TRUE(WaitUntil([&] { return _service.HasQueuedRequests(); }));

        const auto began = std::chrono::steady_clock::now();
        server->Stop();

        EXPECT_LT(std::chrono::steady_clock::now() - began, kWaitLimit);
        // The queued call answers after the server is gone
        server.reset();
        _service.Drain();
        EXPECT_EQ(_pokes, 1);
        _service.Shutdown();
    }

    TEST_F(McpServerTest, AStoppedServerServesAgain) {
        McpServer server(_service, _table, Settings());
        Start(server);
        server.Stop();

        const String response = Post(Start(server), kPoke);

        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kOk)) << response.c_str();
        EXPECT_EQ(_pokes, 1);
    }

    TEST_F(McpServerTest, ARestoredTokenIsServedUnderItsNameAndNoNameIsUsedAgain) {
        McpHandover handover;
        {
            McpServer old(_service, _table, Settings());
            static_cast<void>(old.IssueClient("agent"));
            static_cast<void>(old.IssueClient("agent"));
            EXPECT_TRUE(old.RevokeClient("agent-2"));
            handover = old.ExportHandover();
        }
        ASSERT_EQ(handover.clients.size(), 1u);
        EXPECT_EQ(handover.token, kServerToken);
        McpServer server(_service, _table, Settings());
        handover.clients.push_back({"agent-9", "not a token"});

        server.RestoreClients(handover);
        const uint16_t port = Start(server);

        EXPECT_TRUE(HasHttpStatus(Post(port, kPoke, handover.clients.front().token), HttpStatus::kOk));
        EXPECT_EQ(_caller, "agent-1");
        EXPECT_EQ(server.GetClientNames(), (Vector<String>{"agent-1"}));
        EXPECT_EQ(server.IssueClient("agent").name, "agent-3");
    }

    TEST_F(McpServerTest, AHandoverLeavesOutTheClientsThatEndWithTheEditor) {
        McpServer server(_service, _table, Settings());
        static_cast<void>(server.IssueClient("agent"));
        static_cast<void>(server.IssueClient("terminal", McpClientLifetime::EndsWithEditor));

        const McpHandover handover = server.ExportHandover();

        ASSERT_EQ(handover.clients.size(), 1u);
        EXPECT_EQ(handover.clients.front().name, "agent-1");
        EXPECT_EQ(handover.lastIssued, 2u);
        // A relaunch that fails goes on with the same server, so the chat keeps its token
        EXPECT_EQ(server.GetClientNames(), (Vector<String>{"agent-1", "terminal-2"}));
    }

    TEST_F(McpServerTest, ACallAnsweredJustBeforeStopReachesItsClient) {
        McpServer server(_service, _table, Settings());
        const uint16_t port = Start(server);
        Socket client = ConnectLocal(port);
        ASSERT_TRUE(client.SendAll(BytesOfText(MakeMcpPost(kPoke, kServerToken))));
        ASSERT_TRUE(WaitUntil([&] { return _service.HasQueuedRequests(); }));
        _service.Drain();
        ASSERT_EQ(_pokes, 1);

        server.Stop();

        const String response = ReadToEnd(client);
        EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kOk)) << response.c_str();
        EXPECT_NE(response.find(R"({\"poked\":true})"), String::npos) << response.c_str();
    }

    TEST(McpTokenTest, TheTokenOfTheReplacedEditorIsKeptWhereTheFileHoldsNone) {
        TestTempFolder folder("mcp_token_handover");
        const String file = folder.PathOf("mcp-token");
        const String replaced = LoadOrCreateMcpToken(folder.PathOf("other/mcp-token"));

        EXPECT_EQ(LoadOrCreateMcpToken(file, replaced), replaced);
        EXPECT_EQ(LoadOrCreateMcpToken(file), replaced);
        // The file is the truth, and only a token is taken over
        EXPECT_EQ(LoadOrCreateMcpToken(file, String(replaced.size(), '0')), replaced);
        EXPECT_NE(LoadOrCreateMcpToken(folder.PathOf("third"), "guessable"), "guessable");
    }

    TEST(McpTokenTest, IsMadeOnceAndKeptForTheUserAlone) {
        TestTempFolder folder("mcp_token");
        const String file = folder.PathOf("editor/mcp-token");

        const String token = LoadOrCreateMcpToken(file);
        const String again = LoadOrCreateMcpToken(file);

        EXPECT_EQ(token.size(), 64u);
        EXPECT_EQ(again, token);
#ifndef _WIN32
        struct stat status{};
        ASSERT_EQ(::stat(file.c_str(), &status), 0);
        EXPECT_EQ(status.st_mode & (S_IRWXG | S_IRWXO), 0u);
#endif
    }

#ifndef _WIN32
    TEST(McpTokenTest, ATokenOthersCanReadIsReplaced) {
        TestTempFolder folder("mcp_open_token");
        const String file = folder.PathOf("mcp-token");
        const String token = LoadOrCreateMcpToken(file);
        ASSERT_EQ(::chmod(file.c_str(), S_IRUSR | S_IWUSR | S_IRGRP), 0);

        const String next = LoadOrCreateMcpToken(file);

        EXPECT_NE(next, token);
        EXPECT_EQ(ReadTextFile(file).value_or(""), next);
        struct stat status{};
        ASSERT_EQ(::stat(file.c_str(), &status), 0);
        EXPECT_EQ(status.st_mode & (S_IRWXG | S_IRWXO), 0u);
    }
#endif

    TEST(McpTokenTest, AFileThatHoldsNoTokenGetsOne) {
        TestTempFolder folder("mcp_bad_token");
        const String file = folder.Write("mcp-token", "letmein\n");

        const String token = LoadOrCreateMcpToken(file);

        EXPECT_EQ(token.size(), 64u);
        EXPECT_EQ(ReadTextFile(file).value_or(""), token);
    }

    TEST(McpTokenTest, WithoutAFileEveryRunHasItsOwn) {
        const String first = LoadOrCreateMcpToken("");

        EXPECT_EQ(first.size(), 64u);
        EXPECT_NE(LoadOrCreateMcpToken(""), first);
    }

}  // namespace BECore::Tests
