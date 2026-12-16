// The Agent Chat panel's model over a session and a control service of its own: the service line, the buttons' state, the commands.

#include <BECore/AgentEditTestScene.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FakeControlEndpoint.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AgentChat/AgentChatLaunch.h>
#include <Widgets/AgentChat/AgentChatPanelModel.h>
#include <Widgets/AgentChat/AgentChatRunner.h>
#include <Widgets/AgentChat/AgentChatSession.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/RemoteEditor/RemoteSession.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteadyFrames = 10;
        constexpr StringView kReadyPoll = R"({"backend":"fake","state":"ready"})";
        constexpr uint16_t kPort = 8765;
        constexpr StringView kRemoteAddress = "ws://127.0.0.1:8765";
        constexpr StringView kBoxScene = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Box"><components>
            <component type="TransformComponent" x="300" y="300"/><component type="RectComponent" width="200" height="200"/>
            <component type="QuadRendererComponent"/></components></node></nodes></scene></scenes></SceneManager>)";

        class ScopedEditorLayout {
        public:
            explicit ScopedEditorLayout(EditorLayoutKind kind) : _previous(GetActiveEditorLayout()) {
                SetActiveEditorLayout(kind);
            }

            ~ScopedEditorLayout() {
                SetActiveEditorLayout(_previous);
            }

            ScopedEditorLayout(const ScopedEditorLayout&) = delete;
            ScopedEditorLayout& operator=(const ScopedEditorLayout&) = delete;

        private:
            EditorLayoutKind _previous;
        };

        class ToastRecorder : public SubscriptionHolder {
        public:
            ToastRecorder() {
                Subscribe<EditorToastEvent, &ToastRecorder::OnToast>(this);
            }

            void OnToast(const EditorToastEvent& event) {
                texts.push_back(event.text);
            }

            Vector<String> texts;
        };

        /// The panel's model over a session, a control service, a runner and a clock of its own; what Start does outside them is faked. `agent.json` asks
        /// for the sidecar unless a case says otherwise
        class AgentChatPanelModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            AgentChatPanelModelTest() : session([this] { return now; }), runner({.session = &session}) {
                settings.agent = AgentChatAgentKind::Sidecar;
            }

            AgentChatPanelServices MakeServices() {
                AgentChatPanelServices services;
                services.session = &session;
                services.control = &service;
                services.controlStatus = [this] { return control; };
                services.clock = [this] { return now; };
                services.launchBridge = [this](uint16_t port, String& error) {
                    launchedPorts.push_back(port);
                    error = launchError;
                    return launchError.empty();
                };
                services.startControl = [this] { ++controlStarts; };
                services.runner = &runner;
                services.mcpStatus = [this] { return mcp; };
                services.startMcp = [this] { ++mcpStarts; };
                services.stopMcp = [this] { ++mcpStops; };
                services.loadSettings = [this]() -> std::expected<AgentChatSettings, String> {
                    if (!settingsError.empty()) {
                        return std::unexpected(settingsError);
                    }
                    return settings;
                };
                services.copyText = [this](StringView text) {
                    copied.emplace_back(text.data(), text.size());
                    return true;
                };
                return services;
            }

            void SetUp() override {
                model.SetServices(MakeServices());
                model.Initialize();
            }

            void Listen() {
                control.listening = true;
                control.port = kPort;
            }

            /// A node selected in the Scene Editor, as its host reads it
            static SceneSelectedNode Node(uint64_t id, StringView path) {
                SceneSelectedNode node;
                node.id = id;
                node.path = path;
                return node;
            }

            void Select(Vector<SceneSelectedNode> nodes, size_t count = 0) {
                host.SelectOne("x");
                host.selection.count = count != 0 ? count : nodes.size();
                host.selection.nodes = std::move(nodes);
            }

            ControlReply Call(StringView method, StringView params = "{}") {
                return CallControlText(service, ++_nextId, method, params);
            }

            void Run(const PoolString& command) {
                model.RunCommand(command.ToStringView(), {});
            }

            bool RunService(StringView argument) {
                const PoolString command = EditorCommandIds::kAgentChatService;
                return model.RunCommand(command.ToStringView(), argument);
            }

            /// What the asset's input does: writes the bound field of the view
            void Type(StringView text) {
                const_cast<AgentChatPanelView&>(model.GetView()).input.assign(text.data(), text.size());
            }

            const AgentChatPanelView& View() const {
                return model.GetView();
            }

            /// A tap on the viewport picked @p nodes, which the host now reads, and the frame after it ran
            void Pick(Vector<SceneSelectedNode> nodes, size_t count = 0) {
                Select(std::move(nodes), count);
                ViewportEditClickEvent::Emit(1.0f, 1.0f, 0);
                model.Update();
            }

            /// The text of the last message of the conversation
            String LastMessage() const {
                return session.GetMessages().empty() ? String() : session.GetMessages().back().text;
            }

            double now = 100.0;
            ControlServerStatus control;
            Vector<uint16_t> launchedPorts;
            String launchError;
            int controlStarts = 0;
            ControlServerStatus mcp;
            int mcpStarts = 0;
            int mcpStops = 0;
            AgentChatSettings settings;
            String settingsError;
            Vector<String> copied;
            ProbeSceneEditorHost host;
            SceneEditorHostHandle hostHandle;
            ToastRecorder toasts;
            ControlService service;
            AgentChatSession session;
            AgentChatRunner runner;
            AgentChatPanelModel model;

        private:
            int64_t _nextId = 0;
        };

    }  // namespace

    TEST_F(AgentChatPanelModelTest, TheMethodsExistBeforeAnyPanelIsOpen) {
        EXPECT_TRUE(Call("agentchat_state").IsOk());
    }

    TEST_F(AgentChatPanelModelTest, TheServiceLineFollowsThePolls) {
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected);

        Call("agentchat_poll", kReadyPoll);
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::Ready);

        Call("agentchat_poll", R"({"state":"busy"})");
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::Busy);

        Call("agentchat_poll", R"({"reason":"no API key","state":"not_configured"})");
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConfigured);
        EXPECT_NE(View().serviceText.find("no API key"), String::npos);

        now += AgentChatSession::kServiceTimeoutSeconds + 1.0;
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected);
    }

    TEST_F(AgentChatPanelModelTest, SendTakesTheTypedTextAndEmptiesTheInput) {
        model.Update();
        EXPECT_FALSE(View().canSend);

        Type("  ");
        model.Update();
        EXPECT_FALSE(View().canSend) << "spaces are no message";

        Type("move the coin");
        model.Update();
        EXPECT_TRUE(View().canSend);

        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_TRUE(View().input.empty());
        ASSERT_EQ(session.GetMessages().size(), 1u);
        EXPECT_EQ(session.GetMessages()[0].text, "move the coin");
    }

    TEST_F(AgentChatPanelModelTest, AMessageWithNoSidecarIsQueuedAndTheViewSaysSo) {
        Type("hello");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_TRUE(View().queued);
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected);
        EXPECT_FALSE(View().canSend);
        EXPECT_TRUE(View().canStop);

        Call("agentchat_poll", kReadyPoll);
        model.Update();
        EXPECT_FALSE(View().queued);
        EXPECT_TRUE(View().canStop);
    }

    TEST_F(AgentChatPanelModelTest, StopIsOfferedOnlyWhileATurnIsInWorkAndClearOnlyWhenItIsNot) {
        model.Update();
        EXPECT_FALSE(View().canStop);
        EXPECT_FALSE(View().canClear);

        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_TRUE(View().hasMessages);
        EXPECT_FALSE(View().canClear);

        Run(EditorCommandIds::kAgentChatStop);
        EXPECT_FALSE(View().canStop);
        EXPECT_TRUE(View().canClear);

        Run(EditorCommandIds::kAgentChatClear);
        EXPECT_FALSE(View().hasMessages);
        EXPECT_TRUE(session.GetMessages().empty());
    }

    TEST_F(AgentChatPanelModelTest, TheTranscriptVersionMovesOnlyWithTheSessions) {
        model.Update();
        const uint64_t before = View().version;
        model.Update();
        EXPECT_EQ(View().version, before);

        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_GT(View().version, before);
        EXPECT_EQ(View().version, session.GetVersion());
    }

    TEST_F(AgentChatPanelModelTest, RevertTurnIsOffWithNoSceneAndWithNoStep) {
        model.Update();
        EXPECT_FALSE(View().canRevert);

        AgentEditTestScene scene;
        model.Update();
        EXPECT_FALSE(View().canRevert) << "an empty history";
    }

    TEST_F(AgentChatPanelModelTest, RevertTurnTakesTheAgentsNewestStepBackAndRedoBringsItBack) {
        AgentEditTestScene scene;
        scene.AddStep("Coin", "agentchat");
        model.Update();
        ASSERT_TRUE(View().canRevert);
        ASSERT_NE(scene.Find("Coin"), nullptr);

        Run(EditorCommandIds::kAgentChatRevert);

        EXPECT_EQ(scene.Find("Coin"), nullptr);
        ASSERT_EQ(toasts.texts.size(), 1u);
        EXPECT_NE(toasts.texts[0].find("Reverted the agent's turn: Add Coin"), String::npos) << toasts.texts[0].c_str();
        EXPECT_FALSE(View().canRevert) << "the history is at its start";

        ASSERT_EQ(AgentEditTestScene::History().Redo(scene.GetScene()), EditResult::Applied);
        EXPECT_NE(scene.Find("Coin"), nullptr);
        model.Update();
        EXPECT_TRUE(View().canRevert);
    }

    TEST_F(AgentChatPanelModelTest, APersonsStepOnTopOfTheAgentsLeavesBothAlone) {
        AgentEditTestScene scene;
        scene.AddStep("Coin", "agentchat");
        scene.AddStep("Mine", "editor");
        model.Update();
        EXPECT_FALSE(View().canRevert);

        Run(EditorCommandIds::kAgentChatRevert);

        EXPECT_NE(scene.Find("Coin"), nullptr);
        EXPECT_NE(scene.Find("Mine"), nullptr);
        EXPECT_EQ(AgentEditTestScene::History().GetSteps().GetPosition(), 2u);
        EXPECT_EQ(toasts.texts.size(), 1u) << "a warning says why nothing happened";
    }

    TEST_F(AgentChatPanelModelTest, APersonsStepThatCameSinceTheLastFrameIsNotUndone) {
        AgentEditTestScene scene;
        scene.AddStep("Coin", "agentchat");
        model.Update();
        ASSERT_TRUE(View().canRevert);
        scene.AddStep("Mine", "editor");

        Run(EditorCommandIds::kAgentChatRevert);

        EXPECT_NE(scene.Find("Mine"), nullptr);
        EXPECT_NE(scene.Find("Coin"), nullptr);
        EXPECT_FALSE(View().canRevert);
    }

    TEST_F(AgentChatPanelModelTest, RevertTurnIsOffWhileATurnIsInWorkOrAGroupIsOpen) {
        AgentEditTestScene scene;
        scene.AddStep("Coin", "agentchat");
        Type("go");
        Run(EditorCommandIds::kAgentChatSend);
        ASSERT_TRUE(session.IsTurnInWork());
        EXPECT_FALSE(View().canRevert);
        Run(EditorCommandIds::kAgentChatRevert);
        EXPECT_NE(scene.Find("Coin"), nullptr);

        Run(EditorCommandIds::kAgentChatStop);
        EXPECT_TRUE(View().canRevert);

        AgentEditTestScene::History().BeginGroup(scene.GetScene(), "group");
        model.Update();
        EXPECT_FALSE(View().canRevert);
        AgentEditTestScene::History().EndGroup();
        model.Update();
        EXPECT_TRUE(View().canRevert);
    }

    TEST_F(AgentChatPanelModelTest, RevertTurnIsOffInRemoteMode) {
        AgentEditTestScene scene;
        scene.AddStep("Coin", "agentchat");
        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession remote(endpoint.Factory());
        const RemoteSessionHandle handle = RemoteSessionRegistry::GetInstance().Register(remote);
        ASSERT_TRUE(remote.Attach(kRemoteAddress).has_value());
        model.Update();
        EXPECT_FALSE(View().canRevert);

        Run(EditorCommandIds::kAgentChatRevert);
        EXPECT_NE(scene.Find("Coin"), nullptr);

        remote.Detach();
        model.Update();
        EXPECT_TRUE(View().canRevert);
    }

    TEST_F(AgentChatPanelModelTest, TheRevertCommandIsARowOfTheTableThatIsNotRebindable) {
        const PoolString id = EditorCommandIds::kAgentChatRevert;
        const Span<const EditorCommand> table = GetEditorCommands();
        const auto row = eastl::find_if(table.begin(), table.end(), [&](const EditorCommand& command) { return command.id == id; });
        ASSERT_NE(row, table.end());
        EXPECT_FALSE(row->rebindable);
        EXPECT_FALSE(row->defaultChord.has_value());
    }

    TEST_F(AgentChatPanelModelTest, UnknownCommandsAreNotTaken) {
        EXPECT_FALSE(model.RunCommand("activity.clear", {}));
    }

    TEST_F(AgentChatPanelModelTest, ASteadyFrameAllocatesNothing) {
        Call("agentchat_poll", kReadyPoll);
        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        Call("agentchat_poll", kReadyPoll);
        model.Update();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                model.Update();
            }
        });
    }

    TEST_F(AgentChatPanelModelTest, TheUsageLineNamesTheMembersTheSidecarReported) {
        Call("agentchat_poll", kReadyPoll);
        EXPECT_FALSE(View().hasUsage);
        EXPECT_TRUE(View().usageText.empty());

        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        Call("agentchat_poll", kReadyPoll);
        const uint32_t turn = session.GetTurn().id;
        Call("agentchat_done", Format(R"({{"turn":{},"status":"ok","usage":{{"inputTokens":120,"outputTokens":34,"costUsd":0.0123}}}})", turn));
        model.Update();
        EXPECT_TRUE(View().hasUsage);
        EXPECT_EQ(View().usageText, "Last turn: 120 tokens in, 34 out, $0.0123");

        Type("again");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_FALSE(View().hasUsage) << "a new turn drops the last one's numbers";
        EXPECT_TRUE(View().usageText.empty());
    }

    TEST_F(AgentChatPanelModelTest, TheUsageLineSaysOnlyWhatWasReported) {
        const auto finishWith = [&](StringView usage) {
            Call("agentchat_poll", kReadyPoll);
            Type("go");
            Run(EditorCommandIds::kAgentChatSend);
            Call("agentchat_poll", kReadyPoll);
            Call("agentchat_done", Format(R"({{"turn":{},"status":"ok","usage":{}}})", session.GetTurn().id, usage));
            model.Update();
        };

        finishWith(R"({"outputTokens":5})");
        EXPECT_EQ(View().usageText, "Last turn: 5 tokens out");
        finishWith(R"({"inputTokens":7})");
        EXPECT_EQ(View().usageText, "Last turn: 7 tokens in");
        finishWith(R"({"costUsd":0.5})");
        EXPECT_EQ(View().usageText, "Last turn: $0.5000");
        finishWith("{}");
        EXPECT_FALSE(View().hasUsage);
    }

    TEST_F(AgentChatPanelModelTest, AFrameWithUsageShownAllocatesNothing) {
        Call("agentchat_poll", kReadyPoll);
        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        Call("agentchat_poll", kReadyPoll);
        Call("agentchat_done", Format(R"({{"turn":{},"status":"ok","usage":{{"inputTokens":1,"outputTokens":2,"costUsd":0.25}}}})", session.GetTurn().id));
        model.Update();
        ASSERT_TRUE(View().hasUsage);

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                model.Update();
            }
        });
    }

    TEST_F(AgentChatPanelModelTest, ABrowserPageOffersNoStartAndNoCommandLine) {
        const ScopedEditorHost browser(EditorHostKind::Browser);
        Listen();
        launchError = "no interpreter";
        model.Update();
        EXPECT_FALSE(model.GetView().canStart);

        ASSERT_TRUE(RunService("start"));
        model.Update();

        EXPECT_FALSE(model.GetView().canStart);
        EXPECT_FALSE(model.GetView().hasByHand);
    }

    TEST_F(AgentChatPanelModelTest, StartWithTheControlApiOffTurnsItOnAndStartsTheSidecarOnceItListens) {
        EXPECT_TRUE(View().canStart);
        EXPECT_FALSE(View().canDisconnect);

        EXPECT_TRUE(RunService(AgentChatPanelArgs::kStart));
        EXPECT_EQ(controlStarts, 1);
        EXPECT_TRUE(launchedPorts.empty());
        EXPECT_TRUE(View().startFailed) << "the control API is still off: the panel says it did not start";
        EXPECT_NE(View().startFailedText.find("control API"), String::npos);

        Listen();
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::Starting);
        ASSERT_EQ(launchedPorts.size(), 1u);
        EXPECT_EQ(launchedPorts[0], kPort);
        EXPECT_FALSE(View().canStart);
        EXPECT_FALSE(View().startFailed);
        model.Update();
        EXPECT_EQ(launchedPorts.size(), 1u) << "the sidecar starts once";
    }

    TEST_F(AgentChatPanelModelTest, StartWithTheControlApiOnStartsTheSidecarAtOnce) {
        Listen();
        RunService(AgentChatPanelArgs::kStart);
        EXPECT_EQ(controlStarts, 0);
        EXPECT_EQ(launchedPorts.size(), 1u);
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::Starting);
        EXPECT_FALSE(View().hasByHand);
    }

    TEST_F(AgentChatPanelModelTest, ASidecarThatPollsEndsTheStartAndOffersDisconnect) {
        Listen();
        RunService(AgentChatPanelArgs::kStart);
        Call("agentchat_poll", kReadyPoll);
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::Ready);
        EXPECT_FALSE(View().canStart);
        EXPECT_TRUE(View().canDisconnect);

        now += AgentChatSession::kServiceTimeoutSeconds + 1.0;
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected) << "a sidecar that stopped polling is gone, and the start window is over";
        EXPECT_TRUE(View().canStart);
        EXPECT_FALSE(View().hasByHand);
    }

    TEST_F(AgentChatPanelModelTest, ASidecarThatDoesNotPollInTimeSaysWhereItsLogIs) {
        Listen();
        RunService(AgentChatPanelArgs::kStart);
        now += AgentChatPanelModel::kBridgeStartSeconds;
        model.Update();
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected);
        EXPECT_TRUE(View().canStart);
        EXPECT_TRUE(View().hasByHand);
        EXPECT_NE(View().byHandText.find("It did not connect"), String::npos);
        EXPECT_NE(View().byHandText.find("agentchat-bridge.log"), String::npos);
        EXPECT_NE(View().byHandText.find(Format("--port {}", kPort)), String::npos);
    }

    TEST_F(AgentChatPanelModelTest, ASidecarThatCannotStartShowsWhyAndIsNotStarting) {
        Listen();
        launchError = "no python";
        RunService(AgentChatPanelArgs::kStart);
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected);
        EXPECT_TRUE(View().canStart);
        EXPECT_TRUE(View().hasBridgeError);
        EXPECT_EQ(View().bridgeError, "no python");
        EXPECT_TRUE(View().hasByHand);
        EXPECT_EQ(View().byHandText.find("It did not connect"), String::npos);
    }

    TEST_F(AgentChatPanelModelTest, DisconnectAsksTheSidecarToStopAndAFailedTurnSaysSo) {
        Call("agentchat_poll", kReadyPoll);
        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        Call("agentchat_poll", kReadyPoll);
        ASSERT_EQ(session.GetTurn().state, AgentChatTurnState::Running);

        EXPECT_TRUE(RunService(AgentChatPanelArgs::kDisconnect));
        EXPECT_TRUE(BoolOf(Call("agentchat_poll", kReadyPoll).Result(), "shutdown").value_or(false));
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Failed);
    }

    TEST_F(AgentChatPanelModelTest, AnUnknownServiceArgumentDoesNothing) {
        Listen();
        EXPECT_TRUE(RunService("restart"));
        EXPECT_TRUE(RunService({}));
        EXPECT_TRUE(launchedPorts.empty());
        EXPECT_EQ(controlStarts, 0);
    }

    TEST_F(AgentChatPanelModelTest, StartTurnsTheMcpServerOnAndConnectsTheRunnerOnceItListens) {
        settings = AgentChatSettings{};
        settings.command = {String("no-such-program-of-the-test")};

        EXPECT_TRUE(RunService(AgentChatPanelArgs::kStart));
        EXPECT_EQ(mcpStarts, 1);
        EXPECT_EQ(controlStarts, 0) << "the agent in the editor needs no control API";
        EXPECT_TRUE(launchedPorts.empty());
        EXPECT_FALSE(runner.IsConnected());
        EXPECT_TRUE(View().startFailed);
        EXPECT_NE(View().startFailedText.find("MCP server"), String::npos);

        mcp.listening = true;
        model.Update();
        EXPECT_TRUE(runner.IsConnected());
        EXPECT_FALSE(View().startFailed);
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConfigured);
        EXPECT_NE(View().serviceText.find("no-such-program-of-the-test"), String::npos);
        EXPECT_TRUE(View().canDisconnect);
        EXPECT_FALSE(View().canStart);

        EXPECT_TRUE(RunService(AgentChatPanelArgs::kDisconnect));
        EXPECT_FALSE(runner.IsConnected());
        EXPECT_EQ(View().serviceLine, AgentChatServiceLine::NotConnected);
        EXPECT_TRUE(View().canStart);
    }

    TEST_F(AgentChatPanelModelTest, ABadSettingsFileIsShownAndNothingStarts) {
        settingsError = "agent.json: 'agent' is \"claude\" or \"sidecar\"";
        RunService(AgentChatPanelArgs::kStart);
        EXPECT_TRUE(View().hasBridgeError);
        EXPECT_EQ(View().bridgeError, settingsError);
        EXPECT_EQ(mcpStarts, 0);
        EXPECT_EQ(controlStarts, 0);
        EXPECT_TRUE(launchedPorts.empty());
    }

    TEST_F(AgentChatPanelModelTest, ANewModelOnTheSameSessionDoesNotConnectAgain) {
        settings = AgentChatSettings{};
        settings.command = {String("no-such-program-of-the-test")};
        mcp.listening = true;
        ASSERT_TRUE(RunService(AgentChatPanelArgs::kStart));
        model.Update();
        ASSERT_TRUE(runner.IsConnected());

        AgentChatPanelModel second;
        second.SetServices(MakeServices());
        second.Initialize();
        runner.Disconnect();
        mcp.listening = false;
        second.Update();
        second.Update();

        EXPECT_EQ(mcpStarts, 0);
        EXPECT_FALSE(runner.IsConnected());
    }

    TEST_F(AgentChatPanelModelTest, AfterDisconnectTheAgentStaysOffUntilTheButtonIsPressed) {
        settings = AgentChatSettings{};
        settings.command = {String("no-such-program-of-the-test")};
        mcp.listening = true;
        ASSERT_TRUE(RunService(AgentChatPanelArgs::kStart));
        model.Update();
        ASSERT_TRUE(runner.IsConnected());
        ASSERT_TRUE(RunService(AgentChatPanelArgs::kDisconnect));

        model.Update();
        model.Update();

        EXPECT_FALSE(runner.IsConnected());
        EXPECT_TRUE(View().canStart);
    }

    TEST_F(AgentChatPanelModelTest, TheSetupWithNoServerIsAWarningAndCopiesNothingAndStartsNothing) {
        const PoolString copySetup = EditorCommandIds::kAgentChatCopySetup;
        EXPECT_TRUE(model.RunCommand(copySetup.ToStringView(), {}));
        EXPECT_EQ(mcpStarts, 0) << "Copy setup no longer turns the server on";
        EXPECT_TRUE(copied.empty());
        ASSERT_EQ(toasts.texts.size(), 1u);
        EXPECT_NE(toasts.texts[0].find("Start MCP first"), String::npos);
    }

    TEST_F(AgentChatPanelModelTest, UpdateNeverAsksForAServerOrConnectsTheAgentByItself) {
        mcp.listening = true;
        mcp.port = 4242;
        for (int frame = 0; frame < 3; ++frame) {
            model.Update();
        }
        EXPECT_EQ(mcpStarts, 0);
        EXPECT_EQ(mcpStops, 0);
        EXPECT_EQ(controlStarts, 0);
        EXPECT_TRUE(launchedPorts.empty());
        EXPECT_FALSE(runner.IsConnected());
        EXPECT_TRUE(View().canStart);
    }

    TEST_F(AgentChatPanelModelTest, StartMcpAndStopMcpAskOnceEachThroughTheServices) {
        EXPECT_EQ(View().mcpText, "MCP: off");
        EXPECT_TRUE(View().canStartMcp);
        EXPECT_FALSE(View().canStopMcp);

        EXPECT_TRUE(RunService(AgentChatPanelArgs::kStartMcp));
        EXPECT_EQ(mcpStarts, 1);
        EXPECT_EQ(mcpStops, 0);

        mcp.listening = true;
        mcp.port = 4242;
        model.Update();
        EXPECT_EQ(View().mcpText, "MCP: listening on 127.0.0.1:4242");
        EXPECT_FALSE(View().canStartMcp);
        EXPECT_TRUE(View().canStopMcp);
        EXPECT_TRUE(View().mcpListening);

        EXPECT_TRUE(RunService(AgentChatPanelArgs::kStopMcp));
        EXPECT_EQ(mcpStops, 1);
        EXPECT_EQ(mcpStarts, 1);

        mcp = {};
        model.Update();
        EXPECT_EQ(View().mcpText, "MCP: off");
        EXPECT_TRUE(View().canStartMcp);
    }

    TEST_F(AgentChatPanelModelTest, TheMcpTextFollowsThePortOfARestartedServer) {
        mcp.listening = true;
        mcp.port = 4242;
        model.Update();
        mcp.port = 4243;
        model.Update();
        EXPECT_EQ(View().mcpText, "MCP: listening on 127.0.0.1:4243");
    }

    TEST_F(AgentChatPanelModelTest, StopMcpEndsTheWaitOfAStartThatHasNotSeenTheServerYet) {
        settings = AgentChatSettings{};
        settings.command = {String("no-such-program-of-the-test")};
        ASSERT_TRUE(RunService(AgentChatPanelArgs::kStart));
        ASSERT_TRUE(RunService(AgentChatPanelArgs::kStopMcp));

        mcp.listening = true;
        model.Update();
        EXPECT_FALSE(runner.IsConnected()) << "a server started later is not the one the Start waited for";
    }

    TEST_F(AgentChatPanelModelTest, ABrowserPageOffersNoMcpButtons) {
        const ScopedEditorHost browser(EditorHostKind::Browser);
        mcp.listening = true;
        model.Update();
        EXPECT_FALSE(View().canStopMcp);
        EXPECT_FALSE(View().canCopySetup);

        mcp.listening = false;
        model.Update();
        EXPECT_FALSE(View().canStartMcp);
    }

    TEST_F(AgentChatPanelModelTest, AttachAppendsTheSelectedPathsToTheTypedText) {
        hostHandle = SceneEditorHostRegistry::GetInstance().Register(host);
        Select({Node(4, "Board"), Node(9, "Board/Cell[1]")});
        Type("move");
        model.Update();
        EXPECT_TRUE(View().canAttach);

        Run(EditorCommandIds::kAgentChatAttachSelection);
        EXPECT_EQ(View().input, "move [selected: Board/Cell[1], Board]") << "the primary, the last selected, comes first";
    }

    TEST_F(AgentChatPanelModelTest, AttachNamesAtMostEightPathsAndCountsTheRest) {
        hostHandle = SceneEditorHostRegistry::GetInstance().Register(host);
        Vector<SceneSelectedNode> nodes;
        for (uint64_t id = 1; id <= 12; ++id) {
            nodes.push_back(Node(id, Format("N{}", id)));
        }
        Select(std::move(nodes));

        Run(EditorCommandIds::kAgentChatAttachSelection);
        EXPECT_EQ(View().input, " [selected: N12, N11, N10, N9, N8, N7, N6, N5 (+4 more)]");
    }

    TEST_F(AgentChatPanelModelTest, AttachCountsNodesPastTheHostsListAndNamesAPathlessNodeByItsId) {
        hostHandle = SceneEditorHostRegistry::GetInstance().Register(host);
        Select({Node(4, ""), Node(9, "Deep")}, 40);

        Run(EditorCommandIds::kAgentChatAttachSelection);
        EXPECT_EQ(View().input, " [selected: Deep, id 4 (+38 more)]");
    }

    TEST_F(AgentChatPanelModelTest, AttachNeverMakesTheTextLongerThanAMessageMayBe) {
        hostHandle = SceneEditorHostRegistry::GetInstance().Register(host);
        Select({Node(9, String(200, 'p')), Node(4, "Board")});
        Type(String(AgentChatSession::kMaxMessageBytes - 100, 'a'));

        Run(EditorCommandIds::kAgentChatAttachSelection);
        EXPECT_LE(View().input.size(), AgentChatSession::kMaxMessageBytes);
        EXPECT_NE(View().input.find("Board"), String::npos);
        EXPECT_EQ(View().input.find(String(200, 'p')), String::npos) << "the path that does not fit is counted, not cut";
        EXPECT_NE(View().input.find("(+1 more)"), String::npos);
    }

    TEST_F(AgentChatPanelModelTest, AttachWithNothingSelectedOrNoHostWarnsAndLeavesTheInput) {
        Type("hello");
        Run(EditorCommandIds::kAgentChatAttachSelection);
        EXPECT_EQ(View().input, "hello");
        EXPECT_EQ(toasts.texts.size(), 1u) << "no host";

        hostHandle = SceneEditorHostRegistry::GetInstance().Register(host);
        Run(EditorCommandIds::kAgentChatAttachSelection);
        EXPECT_EQ(View().input, "hello");
        EXPECT_EQ(toasts.texts.size(), 2u) << "a host with nothing selected";
        EXPECT_FALSE(View().canAttach);
    }

    TEST_F(AgentChatPanelModelTest, AttachIsOfferedOnlyWhileNoTurnIsInWork) {
        hostHandle = SceneEditorHostRegistry::GetInstance().Register(host);
        Select({Node(4, "Board")});
        model.Update();
        EXPECT_TRUE(View().canAttach);

        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_FALSE(View().canAttach);
    }

    /// The citation of a pick, in the Chat layout
    class AgentChatCitationTest : public AgentChatPanelModelTest {
    protected:
        void SetUp() override {
            AgentChatPanelModelTest::SetUp();
            hostHandle = SceneEditorHostRegistry::GetInstance().Register(host);
        }

        ScopedEditorLayout chat{EditorLayoutKind::Chat};
    };

    TEST_F(AgentChatCitationTest, ThePickIsShownAndGoesWithTheNextMessageOnce) {
        Pick({Node(4, "Board")});
        EXPECT_TRUE(View().hasCitation);
        EXPECT_EQ(View().citationText, "About: Board");

        Type("bigger");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_EQ(LastMessage(), "bigger [selected: Board]");
        EXPECT_FALSE(View().hasCitation);
        EXPECT_EQ(View().input, "");
    }

    TEST_F(AgentChatCitationTest, ThePickIsReadOnceAndOnlyInTheFrameAfterIt) {
        Select({Node(4, "Board")});
        ViewportEditClickEvent::Emit(1.0f, 1.0f, 0);
        EXPECT_EQ(host.selectionReads, 0u) << "not inside the event: the Scene Editor picks in its own handler of it";

        model.Update();
        model.Update();
        EXPECT_EQ(host.selectionReads, 1u);
    }

    TEST_F(AgentChatCitationTest, ARightClickCitesNothing) {
        Select({Node(4, "Board")});
        ViewportEditClickEvent::Emit(1.0f, 1.0f, 1);
        model.Update();
        EXPECT_FALSE(View().hasCitation);
    }

    TEST_F(AgentChatCitationTest, AUiElementAndTheOtherNodesAreNamedAfterThePrimary) {
        host.selection.hasUIElement = true;
        host.selection.uiName = "Ok";
        Pick({Node(4, "Board"), Node(9, "Canvas")});
        EXPECT_EQ(View().citationText, "About: Canvas (element Ok) +1 more");

        Type("move");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_EQ(LastMessage(), "move [selected: Canvas (element Ok), Board]");
    }

    TEST_F(AgentChatCitationTest, ATapOnEmptySpaceDropsIt) {
        Pick({Node(4, "Board")});
        Pick({});
        EXPECT_FALSE(View().hasCitation);

        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_EQ(LastMessage(), "hi");
    }

    TEST_F(AgentChatCitationTest, ItsButtonAndClearDropIt) {
        Pick({Node(4, "Board")});
        Run(EditorCommandIds::kAgentChatDropCitation);
        EXPECT_FALSE(View().hasCitation);

        Call("agentchat_poll", kReadyPoll);
        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        Call("agentchat_poll", kReadyPoll);
        Call("agentchat_done", Format(R"({{"turn":{},"status":"ok"}})", session.GetTurn().id));
        Pick({Node(4, "Board")});
        ASSERT_TRUE(View().hasCitation);
        Run(EditorCommandIds::kAgentChatClear);
        EXPECT_FALSE(View().hasCitation);
    }

    TEST_F(AgentChatCitationTest, ANodeThatIsGoneDropsIt) {
        Pick({Node(4, "Board"), Node(9, "Coin")});
        host.gone.push_back(4);
        model.Update();
        EXPECT_FALSE(View().hasCitation);
    }

    TEST_F(AgentChatCitationTest, AMessageSentDuringATurnIsRefusedAndKeepsIt) {
        Type("first");
        Run(EditorCommandIds::kAgentChatSend);
        Pick({Node(4, "Board")});
        Type("second");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_TRUE(View().hasCitation);
        EXPECT_EQ(View().input, "second");
    }

    TEST_F(AgentChatCitationTest, AMessageWithNoRoomForItIsNotSentAndKeepsBoth) {
        Pick({Node(4, "Board")});
        const String full(AgentChatSession::kMaxMessageBytes, 'a');
        Type(full);
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_TRUE(session.GetMessages().empty());
        EXPECT_EQ(View().input, full);
        EXPECT_TRUE(View().hasCitation);
        EXPECT_EQ(toasts.texts.size(), 1u);
    }

    TEST_F(AgentChatCitationTest, OutsideTheChatLayoutAPickCitesNothingAndLeavingItDropsTheCitation) {
        Pick({Node(4, "Board")});
        SetActiveEditorLayout(EditorLayoutKind::Desktop);
        Type("hi");
        Run(EditorCommandIds::kAgentChatSend);
        EXPECT_EQ(LastMessage(), "hi");
        EXPECT_FALSE(View().hasCitation);

        Pick({Node(4, "Board")});
        EXPECT_FALSE(View().hasCitation);
        EXPECT_EQ(host.selectionReads, 1u);
    }

    TEST_F(AgentChatCitationTest, ASteadyFrameWithACitationAllocatesNothing) {
        Pick({Node(4, "Board")});
        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                model.Update();
            }
        });
    }

    TEST_F(AgentChatPanelModelTest, ATapOnANodeOfARealSceneIsCitedInTheSentMessageUntilTheNodeIsRemoved) {
        const ScopedEditorLayout chat(EditorLayoutKind::Chat);
        // The Scene Editor asks ImGui for the active item
        ImGui::CreateContext();
        {
            AgentEditTestScene scene(kBoxScene);
            ControlService editorService;
            const IntrusivePtr<SceneEditorWidget> editor = New<SceneEditorWidget>();
            editor->SetControlService(editorService);
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(editor->Initialize(widgetConfig));
            editor->Update();
            const auto tap = [this, &editor] {
                ViewportEditClickEvent::Emit(350.0f, 350.0f, 0);
                editor->Update();
                model.Update();
            };

            tap();
            EXPECT_EQ(View().citationText, "About: Box");
            Type("bigger");
            Run(EditorCommandIds::kAgentChatSend);
            EXPECT_EQ(LastMessage(), "bigger [selected: Box]");

            tap();
            ASSERT_TRUE(View().hasCitation);
            ASSERT_TRUE(AgentEditTestScene::History().RemoveNode(scene.GetScene(), Require(scene.Find("Box"))));
            model.Update();
            EXPECT_FALSE(View().hasCitation);
        }
        ImGui::DestroyContext();
    }

}  // namespace BECore::Tests
