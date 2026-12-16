// The chat's agent inside the editor, a turn end to end: the runner starts a fake program in place of `claude` (a CMake script that prints a canned stream),
// the test plays the program's MCP client with the file the runner wrote for it, and the test thread is the main thread of the editor.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/HttpTestClient.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Utils/ChildProcess.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Events/SubscriptionHolder.h>
#include <RemoteControl/McpServer.h>
#include <Widgets/AgentChat/AgentChatPanelModel.h>
#include <Widgets/AgentChat/AgentChatRunner.h>
#include <Widgets/AgentChat/AgentChatSession.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace std::chrono_literals;

        constexpr StringView kServerToken = "0123456789abcdef";
        constexpr const char* kScenes = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Board"/></nodes></scene></scenes></SceneManager>)";

        /// Stands in for `claude`: writes its arguments down, prints `first.jsonl`, waits while there is a `hold` file and prints `last.jsonl`
        constexpr const char* kProgram = R"cmake(set(here "${CMAKE_CURRENT_LIST_DIR}")
set(index 0)
set(arguments "")
while(index LESS CMAKE_ARGC)
    string(APPEND arguments "${CMAKE_ARGV${index}}\n")
    math(EXPR index "${index} + 1")
endwhile()
file(WRITE "${here}/arguments.txt" "${arguments}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E cat "${here}/first.jsonl")
while(EXISTS "${here}/hold")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 0.02)
endwhile()
execute_process(COMMAND "${CMAKE_COMMAND}" -E cat "${here}/last.jsonl")
)cmake";

        constexpr const char* kFirstLines = R"json({"type":"system","subtype":"init","session_id":"s-1"}
{"type":"stream_event","event":{"type":"message_start","message":{"id":"m1"}}}
{"type":"stream_event","event":{"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}}
{"type":"stream_event","event":{"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"Hello"}}}
)json";

        constexpr const char* kSuccess =
            R"json({"type":"result","subtype":"success","is_error":false,"result":"Hello","session_id":"s-1","total_cost_usd":0.5,"usage":{"input_tokens":10,"output_tokens":4}}
)json";

        class ToastTexts : public SubscriptionHolder {
        public:
            ToastTexts() {
                Subscribe<EditorToastEvent, &ToastTexts::OnToast>(this);
            }

            void OnToast(const EditorToastEvent& event) {
                texts.push_back(event.text);
            }

            Vector<String> texts;
        };

        class AgentChatRunnerTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                auto table = McpTable::LoadEngine(CoreManager::GetFileSystem());
                ASSERT_TRUE(table.has_value()) << table.error().c_str();

                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenes));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                _manager->Initialize();

                // The run mode of a test is not the editor's, where a client may only name what the pool holds
                for (const PoolString name : {PoolString("First"_intern), PoolString("Second"_intern), PoolString("Late"_intern)}) {
                    ASSERT_FALSE(name.Empty());
                }

                RegisterControlBuiltins(_service);
                const auto scene = [this] { return _manager->GetActiveScene(); };
                RegisterSceneControl(_service, scene, {}, &_history);
                RegisterSceneStructureControl(_service, scene, [] { return false; }, _history);
                RegisterSceneUndoControl(_service, scene, _history);
                RegisterSceneGroupControl(_service, scene, _history);
                _service.RegisterHandler("scene_save", [this](ControlCall& call) {
                    ++_saves;
                    call.Reply([](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.EndObject();
                    });
                });

                McpServerSettings settings;
                settings.token = String(kServerToken.data(), kServerToken.size());
                _server = MakeUnique<McpServer>(_service, std::move(*table), std::move(settings));
                const auto port = _server->Start(0);
                ASSERT_TRUE(port.has_value());
                _port = *port;

                _folder.Write("program.cmake", kProgram);
                SetStream(kFirstLines, kSuccess);

                _runner = MakeUnique<AgentChatRunner>(AgentChatRunnerSetup{.session = &_session, .workingDirectory = _folder.PathOf("work"), .configDirectory = _folder.PathOf("config")});
                _runner->SetServer(_server.get());
                _runner->Connect(Settings());
            }

            void TearDown() override {
                _runner.reset();
                _server.reset();
                _history.Clear();
                _manager.Reset();
                _service.Shutdown();
            }

            AgentChatSettings Settings() const {
                const Optional<String> cmake = FindProgram("cmake");
                AgentChatSettings settings;
                settings.command = {Require(cmake), String("-P"), _folder.PathOf("program.cmake"), String("--")};
                return settings;
            }

            void SetStream(const char* first, const char* last) {
                _folder.Write("first.jsonl", first);
                _folder.Write("last.jsonl", last);
            }

            void Hold() {
                _folder.Write("hold", "1");
            }

            void Release() {
                RemoveFileIfPresent(Path(_folder.PathOf("hold")));
            }

            /// One turn of the main thread's loop
            void Pump() {
                _service.Drain();
                _runner->Update();
            }

            template <typename TDone>
            [[nodiscard]] bool PumpUntil(TDone done) {
                return WaitUntil([&] {
                    Pump();
                    return done();
                });
            }

            void Send(StringView text) {
                ASSERT_TRUE(_session.Send(text));
            }

            [[nodiscard]] bool PumpToTheEnd() {
                return PumpUntil([this] { return !_session.IsTurnInWork(); });
            }

            /// The program of the turn has started and printed its first lines
            [[nodiscard]] bool PumpToTheFirstText() {
                return PumpUntil([this] { return !_session.GetMessages().empty() && _session.GetMessages().back().text == "Hello"; });
            }

            [[nodiscard]] Vector<String> ConfigFiles() const {
                Vector<String> files;
                const auto walked = WalkDirectory(StringView(_folder.PathOf("config")), WalkMode::Tree, [&](StringView path, FileKind) {
                    files.emplace_back(path.data(), path.size());
                    return true;
                });
                EXPECT_TRUE(walked);
                return files;
            }

            /// The token of the settings file the runner wrote for the program of the running turn
            [[nodiscard]] String TurnToken() {
                const Vector<String> files = ConfigFiles();
                EXPECT_EQ(files.size(), 1u);
                if (files.empty()) {
                    return {};
                }
                const String text = ReadFile(Path(_folder.PathOf("config")) / files.front());
                constexpr StringView kBearer = "Bearer ";
                const size_t at = text.find(kBearer.data(), 0, kBearer.size());
                EXPECT_NE(at, String::npos) << text.c_str();
                const size_t end = text.find('"', at);
                return text.substr(at + kBearer.size(), end - at - kBearer.size());
            }

            /// The whole HTTP response to a tools/call with @p token, the main thread running meanwhile
            String CallTool(StringView token, StringView name, StringView arguments) {
                const String body = Format(R"({{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{{"name":"{}","arguments":{}}}}})", name, arguments);
                Socket client = ConnectLocal(_port);
                EXPECT_TRUE(client.SendAll(BytesOfText(MakeMcpPost(body, token))));
                client.SetReceiveTimeout(5ms);
                String response;
                Array<uint8_t, 4096> chunk;
                EXPECT_TRUE(PumpUntil([&] {
                    const auto received = client.Receive(Span<uint8_t>(chunk.data(), chunk.size()));
                    if (received) {
                        response.append(reinterpret_cast<const char*>(chunk.data()), *received);
                    }
                    return !received && received.error() != SocketError::TimedOut;
                }));
                return response;
            }

            void AddNode(StringView token, StringView name) {
                const String response = CallTool(token, "scene_add_node", Format(R"({{"name":"{}"}})", name));
                EXPECT_TRUE(HasHttpStatus(response, HttpStatus::kOk)) << response.c_str();
                EXPECT_EQ(response.find("\"isError\":true"), String::npos) << response.c_str();
            }

            /// What the editor's frame does once the issued clients have been quiet for long enough
            void CommitIdleGroups() {
                _server->CommitIdleGroups(std::chrono::steady_clock::now() + McpServer::kGroupIdleCommit);
                _service.Drain();
            }

            /// `author: label` of every step of the scene's history, oldest first
            Vector<String> Steps() {
                const ControlReply reply = CallControlText(_service, ++_nextCall, "history", "{}");
                Vector<String> steps;
                for (const JsonView step : MemberOf(reply.Result(), "steps").Items()) {
                    steps.push_back(Format("{}: {}", StringOf(step, "author"), StringOf(step, "label")));
                }
                return steps;
            }

            /// The token of the line `export BAGI_MCP_TOKEN=<token>` of a setup text
            static String TokenOf(const String& setup) {
                constexpr StringView kKey = "BAGI_MCP_TOKEN=";
                const size_t at = setup.find(kKey.data(), 0, kKey.size());
                if (at == String::npos) {
                    return {};
                }
                const size_t begin = at + kKey.size();
                const size_t end = setup.find('\n', begin);
                return setup.substr(begin, end == String::npos ? String::npos : end - begin);
            }

            String Arguments() const {
                return ReadFile(Path(_folder.PathOf("arguments.txt")));
            }

            TestTempFolder _folder{"agent_chat_runner"};
            SceneEditHistory _history;  // before the service: its handlers hold it
            IntrusivePtr<SceneManager> _manager;
            ControlService _service;
            AgentChatSession _session;
            UniquePtr<McpServer> _server;
            UniquePtr<AgentChatRunner> _runner;
            uint16_t _port = 0;
            int _saves = 0;
            int64_t _nextCall = 0;
        };

    }  // namespace

    TEST_F(AgentChatRunnerTest, AnAnswerReachesTheTranscriptAndTheNextMessageGoesOnUntilClear) {
        EXPECT_EQ(_session.GetSidecar().state, AgentChatSidecarState::Ready);
        EXPECT_TRUE(_session.IsServiceConnected());

        Send("first");
        ASSERT_TRUE(PumpToTheEnd());
        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Done) << _session.GetTurn().error.c_str();
        EXPECT_EQ(_session.GetMessages().back().text, "Hello");
        EXPECT_EQ(_session.GetTurn().usage.inputTokens, 10u);
        EXPECT_TRUE(ConfigFiles().empty()) << "the file with the token is gone with the turn";
        EXPECT_NE(Arguments().find("\n--\nfirst\n"), String::npos) << Arguments().c_str();
        EXPECT_EQ(Arguments().find("--resume"), String::npos);

        Send("second");
        ASSERT_TRUE(PumpToTheEnd());
        EXPECT_NE(Arguments().find("\n--resume\ns-1\n"), String::npos) << Arguments().c_str();

        ASSERT_TRUE(_session.Clear());
        Send("third");
        ASSERT_TRUE(PumpToTheEnd());
        EXPECT_EQ(Arguments().find("--resume"), String::npos) << "Clear forgets the conversation";
    }

    TEST_F(AgentChatRunnerTest, AFailureSaysWhyWhetherTheProgramToldItOrJustEnded) {
        SetStream("", R"json({"type":"result","subtype":"success","is_error":true,"result":"Not logged in"}
)json");
        Send("hi");
        ASSERT_TRUE(PumpToTheEnd());
        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Failed);
        EXPECT_EQ(_session.GetTurn().error, "Not logged in");
        EXPECT_EQ(_session.GetSidecar().state, AgentChatSidecarState::Ready);

        SetStream("something went wrong\n", "");
        Send("again");
        ASSERT_TRUE(PumpToTheEnd());
        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Failed);
        EXPECT_NE(_session.GetTurn().error.find("ended with code 0 and no result"), String::npos) << _session.GetTurn().error.c_str();
        EXPECT_NE(_session.GetTurn().error.find("something went wrong"), String::npos) << _session.GetTurn().error.c_str();
    }

    TEST_F(AgentChatRunnerTest, AMissingProgramIsNotConfiguredAndSaysWhatToDo) {
        AgentChatSettings settings;
        settings.command = {String("no-such-program-of-the-test")};
        _runner->Connect(settings);
        EXPECT_EQ(_session.GetSidecar().state, AgentChatSidecarState::NotConfigured);
        EXPECT_NE(_session.GetSidecar().reason.find("agent.json"), String::npos);

        Send("hi");
        ASSERT_TRUE(PumpToTheEnd());
        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Failed);
        EXPECT_NE(_session.GetTurn().error.find("no-such-program-of-the-test"), String::npos);
    }

    TEST_F(AgentChatRunnerTest, StopCancelsTheTurnAndKillsItsTokenAtOnce) {
        Hold();
        Send("hi");
        ASSERT_TRUE(PumpToTheFirstText());
        EXPECT_EQ(_session.GetSidecar().state, AgentChatSidecarState::Busy);
        const String token = TurnToken();

        ASSERT_TRUE(_session.Stop());
        Pump();
        const String refused = CallTool(token, "scene_add_node", R"({"name":"Late"})");
        EXPECT_TRUE(HasHttpStatus(refused, HttpStatus::kUnauthorized)) << refused.c_str();
        ASSERT_TRUE(PumpToTheEnd());
        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Cancelled);
        EXPECT_TRUE(ConfigFiles().empty());

        Release();
        Send("go on");
        ASSERT_TRUE(PumpToTheEnd());
        EXPECT_NE(Arguments().find("\n--resume\ns-1\n"), String::npos) << "a stopped turn that had answered can be gone on with";
    }

    TEST_F(AgentChatRunnerTest, TheCallsOfATurnAreOneStepOfTheAgentAndItsTokenDiesWithIt) {
        Hold();
        Send("add two nodes\nplease");
        ASSERT_TRUE(PumpToTheFirstText());
        const String token = TurnToken();
        AddNode(token, "First");
        AddNode(token, "Second");
        Release();
        ASSERT_TRUE(PumpToTheEnd());
        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Done) << _session.GetTurn().error.c_str();

        EXPECT_EQ(Steps(), Vector<String>{String("agentchat: agent: add two nodes")});
        const String late = CallTool(token, "scene_add_node", R"({"name":"Late"})");
        EXPECT_TRUE(HasHttpStatus(late, HttpStatus::kUnauthorized)) << late.c_str();
    }

    TEST_F(AgentChatRunnerTest, ASaveInATurnSplitsItsStep) {
        Hold();
        Send("add, save, add");
        ASSERT_TRUE(PumpToTheFirstText());
        const String token = TurnToken();
        AddNode(token, "First");
        const String saved = CallTool(token, "scene_save", "{}");
        EXPECT_EQ(saved.find("\"isError\":true"), String::npos) << saved.c_str();
        EXPECT_EQ(_saves, 1);
        AddNode(token, "Second");
        Release();
        ASSERT_TRUE(PumpToTheEnd());

        const String step = "agentchat: agent: add, save, add";
        EXPECT_EQ(Steps(), (Vector<String>{step, step}));
    }

    TEST_F(AgentChatRunnerTest, DisconnectFailsTheTurnAndCommitsWhatItDid) {
        Hold();
        Send("add");
        ASSERT_TRUE(PumpToTheFirstText());
        AddNode(TurnToken(), "First");

        _runner->Disconnect();
        _service.Drain();

        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Failed);
        EXPECT_FALSE(_session.IsServiceConnected());
        EXPECT_TRUE(ConfigFiles().empty());
        EXPECT_EQ(Steps(), Vector<String>{String("agentchat: agent: add")});
    }

    TEST_F(AgentChatRunnerTest, TheSetupHoldsATokenOfANewClientEachTimeAndItReachesTheServerAsThatClient) {
        const Optional<String> first = _runner->IssueSetup();
        const Optional<String> second = _runner->IssueSetup();
        ASSERT_TRUE(first && second);
        EXPECT_EQ(first->find(kServerToken.data(), 0, kServerToken.size()), String::npos) << "the lasting token is not handed out";

        const String firstToken = TokenOf(*first);
        const String secondToken = TokenOf(*second);
        ASSERT_FALSE(firstToken.empty());
        EXPECT_NE(firstToken, secondToken);
        EXPECT_NE(first->find(Format("export BAGI_MCP_URL=http://127.0.0.1:{}/mcp", _port).c_str()), String::npos) << first->c_str();

        AddNode(StringView(firstToken), "First");
        AddNode(StringView(secondToken), "Second");
        // A client's burst is one step named for it, which the idle pass ends
        CommitIdleGroups();
        EXPECT_EQ(Steps(), (Vector<String>{String("agent-1: Agent agent-1"), String("agent-2: Agent agent-2")}));
    }

    TEST_F(AgentChatRunnerTest, TheSetupGoesToTheClipboardAndToNothingElse) {
        AgentChatPanelModel model;
        Vector<String> copied;
        AgentChatPanelServices services;
        services.session = &_session;
        services.control = &_service;
        services.runner = _runner.get();
        services.mcpStatus = [this] { return ControlServerStatus{.listening = true, .port = _port}; };
        services.copyText = [&copied](StringView text) {
            copied.emplace_back(text.data(), text.size());
            return true;
        };
        model.SetServices(std::move(services));
        ToastTexts toasts;

        const PoolString command = EditorCommandIds::kAgentChatCopySetup;
        ASSERT_TRUE(model.RunCommand(command.ToStringView(), {}));

        ASSERT_EQ(copied.size(), 1u);
        const String token = TokenOf(copied[0]);
        ASSERT_FALSE(token.empty());
        ASSERT_EQ(toasts.texts.size(), 1u);
        EXPECT_EQ(toasts.texts[0].find(token.c_str()), String::npos);
        for (const AgentChatMessage& message : _session.GetMessages()) {
            EXPECT_EQ(message.text.find(token.c_str()), String::npos);
        }
    }

    TEST_F(AgentChatRunnerTest, ATerminalEnvironmentHoldsTheAddressAndATokenThatReachesTheServerAsATerminalClient) {
        const Optional<AgentChatTerminalEnvironment> environment = _runner->IssueTerminalEnvironment();
        ASSERT_TRUE(environment);
        EXPECT_EQ(environment->url, Format("http://127.0.0.1:{}/mcp", _port));
        ASSERT_FALSE(environment->token.empty());
        EXPECT_NE(environment->token, StringView(kServerToken)) << "the lasting token is not handed out";

        AddNode(StringView(environment->token), "First");
        CommitIdleGroups();
        EXPECT_EQ(Steps(), Vector<String>{String("terminal-1: Agent terminal-1")});
    }

    TEST_F(AgentChatRunnerTest, ATerminalEnvironmentNamesItsClientAndRevokingThatNameEndsTheToken) {
        const Optional<AgentChatTerminalEnvironment> environment = _runner->IssueTerminalEnvironment();
        ASSERT_TRUE(environment);
        EXPECT_EQ(environment->clientName, "terminal-1");
        EXPECT_EQ(environment->clientName.find(environment->token.c_str()), String::npos) << "the name is not the secret";
        AddNode(StringView(environment->token), "First");

        EXPECT_TRUE(_runner->RevokeTerminalClient(environment->clientName));

        const String refused = CallTool(StringView(environment->token), "scene_add_node", R"({"name":"Late"})");
        EXPECT_TRUE(HasHttpStatus(refused, HttpStatus::kUnauthorized)) << refused.c_str();
        EXPECT_FALSE(_runner->RevokeTerminalClient(environment->clientName)) << "a second revoke has nothing to end";
    }

    TEST_F(AgentChatRunnerTest, TheTerminalCannotRevokeAnotherClient) {
        const String setup = *_runner->IssueSetup();
        const String token = TokenOf(setup);
        ASSERT_FALSE(token.empty());

        EXPECT_FALSE(_runner->RevokeTerminalClient("agent-1"));
        EXPECT_FALSE(_runner->RevokeTerminalClient("terminals-1"));
        EXPECT_FALSE(_runner->RevokeTerminalClient("terminal"));
        EXPECT_FALSE(_runner->RevokeTerminalClient(""));
        AddNode(StringView(token), "First");
    }

    TEST_F(AgentChatRunnerTest, ThereIsNoSetupWithoutAServer) {
        _runner->SetServer(nullptr);
        EXPECT_FALSE(_runner->IssueSetup());
        EXPECT_FALSE(_runner->IssueTerminalEnvironment());
        EXPECT_FALSE(_runner->RevokeTerminalClient("terminal-1"));
        EXPECT_FALSE(_runner->IsConnected()) << "the turns had nowhere to go";
    }

    TEST(AgentChatGroupLabelTest, IsTheFirstLineThatShowsSomethingCutAtACharacter) {
        EXPECT_EQ(AgentChatGroupLabel("move the coin\nand the board"), "agent: move the coin");
        EXPECT_EQ(AgentChatGroupLabel("  \n\t\n  move \t  it  "), "agent: move it");
        EXPECT_EQ(AgentChatGroupLabel("\xE2\x80\x8B\n\x01"), "agent turn");

        String cyrillic;
        for (int i = 0; i < 60; ++i) {
            cyrillic.append("\xD0\xB6");
        }
        const String label = AgentChatGroupLabel(StringView(cyrillic));
        EXPECT_LE(label.size(), 100u);
        EXPECT_TRUE(StringView(label).ends_with("\xD0\xB6\xE2\x80\xA6")) << label.c_str();
    }

}  // namespace BECore::Tests
