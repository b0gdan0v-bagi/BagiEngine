// The shipped `AgentChatPanel.xml` hosted by a real `AssetPanelWidget` in an ImGui context with no backend, over a session and a control service of its
// own; the sidecar is played by the test's calls to the service.

#include <BECore/AgentChatTestModel.h>
#include <BECore/AgentEditTestScene.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/AgentChatTestModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorLayoutSource.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 8;
        constexpr StringView kPanelConfigName = "AgentChatPanel";
        constexpr StringView kShippedModel = "model=\"AgentChatPanelModel\"";
        constexpr StringView kTestModel = "model=\"AgentChatTestModel\"";
        constexpr StringView kReadyPoll = R"({"backend":"fake","state":"ready"})";
        constexpr StringView kSendButton = " Send";
        constexpr StringView kStopButton = " Stop";
        constexpr StringView kInputField = "##input";
        constexpr StringView kStartButton = "Start the agent";
        constexpr StringView kDisconnectButton = " Disconnect";
        constexpr StringView kCopySetupButton = " Copy setup";
        constexpr StringView kStartMcpButton = " Start MCP";
        constexpr StringView kStopMcpButton = " Stop MCP";
        constexpr StringView kAttachButton = " Attach selection";
        constexpr StringView kRevertButton = " Revert turn";
        constexpr StringView kDropCitationButton = "##dropCitation";

        Path ShippedAssetFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "AgentChatPanel.xml";
        }

        String& Clipboard() {
            static String text;
            return text;
        }

    }  // namespace

    class AgentChatAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        AgentChatAssetTest() : _session([this] { return _now; }) {}

        void SetUp() override {
            _dir = TestTempDirectory("agent_chat_asset_panel");
            MakeEmptyDirectory(_dir);
            String asset = ReadFile(ShippedAssetFile());
            const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
            ASSERT_NE(at, String::npos);
            asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
            WriteFile(_dir / "AgentChatPanel.xml", asset);
            ASSERT_TRUE(_configFiles.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            AgentChatTestModel::session = &_session;
            AgentChatTestModel::service = &_service;
            AgentChatTestModel::controlStatus = ControlServerStatus{};
            AgentChatTestModel::launchedPorts.clear();
            AgentChatTestModel::controlStarts = 0;
            AgentChatTestModel::mcpStatus = ControlServerStatus{};
            AgentChatTestModel::mcpStarts = 0;
            AgentChatTestModel::mcpStops = 0;

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            ImGui::GetPlatformIO().Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) { Clipboard() = text; };
            Clipboard().clear();
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kPanelConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            ASSERT_TRUE(_widget->GetHolder().Issues().empty());
            Settle();
        }

        void TearDown() override {
            _widget.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            AgentChatTestModel::session = nullptr;
            AgentChatTestModel::service = nullptr;
            RemoveDirectory(_dir);
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The text the panel's window draws in one frame
        String DrawnText() {
            Clipboard().clear();
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            // The log ends with the first window that ends, which is the panel's
            ImGui::LogToClipboard();
            _widget->Update();
            ImGui::Render();
            return Clipboard();
        }

        void Open() {
            EditorCommandEvent::Emit(EditorCommandIds::kViewAgentChat);
            Settle();
        }

        /// What the sidecar's bridge does
        ControlReply Call(StringView method, StringView params = "{}") {
            ControlReply reply = CallControlText(_service, ++_nextId, method, params);
            Settle();
            return reply;
        }

        const ImGuiItemRecord* Find(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        void Click(StringView part) {
            const ImGuiItemRecord* item = Find(part);
            ASSERT_NE(item, nullptr) << String(part).c_str();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            Frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            Settle();
        }

        void Type(const char* text) {
            ASSERT_NO_FATAL_FAILURE(Click(kInputField));
            ImGui::GetIO().AddInputCharactersUTF8(text);
            Settle();
        }

        void PressEnter() {
            ImGuiIO& io = ImGui::GetIO();
            io.AddKeyEvent(ImGuiKey_Enter, true);
            Frame();
            io.AddKeyEvent(ImGuiKey_Enter, false);
            Settle();
        }

        double _now = 100.0;
        Path _dir;
        FileSystem _configFiles;
        ConfigManager _manager{_configFiles};
        ControlService _service;
        AgentChatSession _session;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _widget;
        int64_t _nextId = 0;
    };

    TEST_F(AgentChatAssetTest, ItIsHiddenUntilItsCommandAndSaysThatThereIsNothingYet) {
        EXPECT_EQ(Find(kSendButton), nullptr);

        Open();

        EXPECT_NE(Find(kSendButton), nullptr);
        const String text = DrawnText();
        EXPECT_NE(text.find("Type a message"), String::npos) << text.c_str();
        EXPECT_NE(text.find("Agent not connected"), String::npos) << text.c_str();
        EXPECT_EQ(text.find("agentchat_bridge.py"), String::npos) << "no command to type: " << text.c_str();
        EXPECT_NE(Find(kStartButton), nullptr);
        EXPECT_NE(Find(kCopySetupButton), nullptr);
        EXPECT_EQ(Find(kDisconnectButton), nullptr);
    }

    TEST_F(AgentChatAssetTest, StartMcpAndStopMcpShowTheServerAndAskTheApplication) {
        Open();
        EXPECT_NE(DrawnText().find("MCP: off"), String::npos);
        EXPECT_EQ(Find(kStopMcpButton), nullptr);
        ASSERT_NO_FATAL_FAILURE(Click(kStartMcpButton));
        EXPECT_EQ(AgentChatTestModel::mcpStarts, 1);

        AgentChatTestModel::mcpStatus.listening = true;
        AgentChatTestModel::mcpStatus.port = 4242;
        Settle();
        EXPECT_NE(DrawnText().find("MCP: listening on 127.0.0.1:4242"), String::npos);
        EXPECT_EQ(Find(kStartMcpButton), nullptr);
        ASSERT_NO_FATAL_FAILURE(Click(kStopMcpButton));
        EXPECT_EQ(AgentChatTestModel::mcpStops, 1);
    }

    TEST_F(AgentChatAssetTest, CopySetupIsDisabledWhileTheMcpServerIsOff) {
        Open();
        ASSERT_NO_FATAL_FAILURE(Click(kCopySetupButton));
        EXPECT_TRUE(Clipboard().empty());
        EXPECT_EQ(AgentChatTestModel::mcpStarts, 0);
    }

    TEST_F(AgentChatAssetTest, StartTurnsTheControlApiOnThenRunsTheSidecarAndDisconnectStopsIt) {
        Open();
        ASSERT_NO_FATAL_FAILURE(Click(kStartButton));
        EXPECT_EQ(AgentChatTestModel::controlStarts, 1);
        EXPECT_NE(DrawnText().find("control API did not start"), String::npos) << "still off";

        AgentChatTestModel::controlStatus.listening = true;
        AgentChatTestModel::controlStatus.port = 8765;
        Settle();
        ASSERT_EQ(AgentChatTestModel::launchedPorts.size(), 1u);
        const String starting = DrawnText();
        EXPECT_NE(starting.find("Starting the agent"), String::npos) << starting.c_str();
        EXPECT_EQ(Find(kStartButton), nullptr);

        Call("agentchat_poll", kReadyPoll);
        EXPECT_NE(Find(kDisconnectButton), nullptr);
        EXPECT_EQ(Find(kStartButton), nullptr);
        ASSERT_NO_FATAL_FAILURE(Click(kDisconnectButton));
        EXPECT_TRUE(BoolOf(Call("agentchat_poll", kReadyPoll).Result(), "shutdown").value_or(false));
    }

    TEST_F(AgentChatAssetTest, AttachSelectionIsEnabledWithASelectionAndPutsItInTheInput) {
        ProbeSceneEditorHost host;
        const SceneEditorHostHandle handle = SceneEditorHostRegistry::GetInstance().Register(host);
        Open();
        ASSERT_NO_FATAL_FAILURE(Click(kAttachButton));
        EXPECT_EQ(host.selectionReads, 0u) << "nothing is selected: the button is disabled";
        host.SelectOne("Board");
        host.selection.count = 1;
        host.selection.nodes.push_back(SceneSelectedNode{4, "Board", "Board", {}});
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click(kAttachButton));
        EXPECT_EQ(host.selectionReads, 1u);
        ASSERT_NO_FATAL_FAILURE(Click(kSendButton));
        ASSERT_EQ(_session.GetMessages().size(), 1u);
        EXPECT_EQ(_session.GetMessages()[0].text, " [selected: Board]");
    }

    TEST_F(AgentChatAssetTest, ATypedMessageIsSentByEnterAndAScriptedReplyAppearsInTheTranscript) {
        Open();
        ASSERT_NO_FATAL_FAILURE(Type("100%s ##x"));

        PressEnter();

        ASSERT_EQ(_session.GetMessages().size(), 1u);
        EXPECT_EQ(_session.GetMessages()[0].text, "100%s ##x") << "the client's text is neither a format string nor an ImGui label";
        const String queued = DrawnText();
        EXPECT_NE(queued.find("100%s ##x"), String::npos) << queued.c_str();
        EXPECT_NE(queued.find("Waiting for the agent"), String::npos) << "queued, no sidecar yet: " << queued.c_str();
        EXPECT_EQ(queued.find("Type a message"), String::npos);

        const ControlReply poll = Call("agentchat_poll", kReadyPoll);
        ASSERT_TRUE(poll.IsOk());
        const uint32_t turn = _session.GetTurn().id;
        const String turnText = Format("{}", turn);
        Call("agentchat_delta", Format(R"({{"turn":{},"text":"I will move "}})", turnText));
        Call("agentchat_delta", Format(R"({{"turn":{},"text":"the coin"}})", turnText));

        const String reply = DrawnText();
        EXPECT_NE(reply.find("I will move the coin"), String::npos) << reply.c_str();
    }

    TEST_F(AgentChatAssetTest, ARunningToolRowShowsItsStateAndItsEndMovesIt) {
        Open();
        ASSERT_NO_FATAL_FAILURE(Type("go"));
        PressEnter();
        Call("agentchat_poll", kReadyPoll);
        const String turn = Format("{}", _session.GetTurn().id);

        Call("agentchat_tool", Format(R"({{"turn":{},"call":"c1","name":"scene_spawn","state":"running"}})", turn));
        const String running = DrawnText();
        EXPECT_NE(running.find("scene_spawn"), String::npos) << running.c_str();
        EXPECT_NE(running.find("running"), String::npos) << running.c_str();

        Call("agentchat_tool", Format(R"({{"turn":{},"call":"c1","name":"scene_spawn","state":"done","summary":"node 7"}})", turn));
        const String done = DrawnText();
        EXPECT_EQ(done.find("running"), String::npos) << done.c_str();
        EXPECT_NE(done.find("done"), String::npos) << done.c_str();
        EXPECT_NE(done.find("node 7"), String::npos) << done.c_str();
    }

    TEST_F(AgentChatAssetTest, TheUsageLineIsDrawnOnlyAfterATurnThatReportedIt) {
        Open();
        ASSERT_NO_FATAL_FAILURE(Type("go"));
        PressEnter();
        Call("agentchat_poll", kReadyPoll);
        const String turn = Format("{}", _session.GetTurn().id);
        EXPECT_EQ(DrawnText().find("Last turn"), String::npos);

        Call("agentchat_done", Format(R"({{"turn":{},"status":"ok","usage":{{"inputTokens":120,"outputTokens":34}}}})", turn));
        const String shown = DrawnText();
        EXPECT_NE(shown.find("Last turn: 120 tokens in, 34 out"), String::npos) << shown.c_str();

        ASSERT_NO_FATAL_FAILURE(Type("more"));
        PressEnter();
        EXPECT_EQ(DrawnText().find("Last turn"), String::npos) << "the next turn drops it";
    }

    TEST_F(AgentChatAssetTest, TheButtonRowStaysInsideTheWindowWhileTheUsageLineIsShown) {
        Open();
        ASSERT_NO_FATAL_FAILURE(Type("go"));
        PressEnter();
        Call("agentchat_poll", kReadyPoll);
        const String turn = Format("{}", _session.GetTurn().id);
        Call("agentchat_delta", Format(R"({{"turn":{},"text":"a reply"}})", turn));
        Call("agentchat_done", Format(R"({{"turn":{},"status":"ok","usage":{{"inputTokens":120,"outputTokens":34}}}})", turn));
        Settle();

        const ImGuiItemRecord* const revert = Find(kRevertButton);
        ASSERT_NE(revert, nullptr);
        const ImGuiItemRecord* window = nullptr;
        for (const ImGuiItemRecord& candidate : _index.Windows()) {
            if (candidate.label == revert->window) {
                window = &candidate;
            }
        }
        ASSERT_NE(window, nullptr);
        EXPECT_LE(revert->maxY, window->maxY) << "the buttons are pushed past the bottom edge";
    }

    TEST_F(AgentChatAssetTest, RevertTurnIsDrawnAndUndoesTheAgentsStepOnlyWhileItIsTheNewestOne) {
        AgentEditTestScene scene;
        Open();
        ASSERT_NE(Find(kRevertButton), nullptr);

        scene.AddStep("Coin", "agentchat");
        scene.AddStep("Mine", "editor");
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kRevertButton));
        EXPECT_NE(scene.Find("Mine"), nullptr) << "a person's step is on top: the button is disabled";
        EXPECT_NE(scene.Find("Coin"), nullptr);

        ASSERT_EQ(AgentEditTestScene::History().Undo(scene.GetScene()), EditResult::Applied);
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(kRevertButton));
        EXPECT_EQ(scene.Find("Coin"), nullptr) << "the agent's step is the newest applied one";
    }

    TEST_F(AgentChatAssetTest, SendIsClickableOnlyWithTextAndStopOnlyWhileATurnIsInWork) {
        Open();

        ASSERT_NO_FATAL_FAILURE(Click(kSendButton));
        EXPECT_TRUE(_session.GetMessages().empty()) << "no text, no message";
        ASSERT_NO_FATAL_FAILURE(Click(kStopButton));
        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Idle);

        ASSERT_NO_FATAL_FAILURE(Type("hello"));
        ASSERT_NO_FATAL_FAILURE(Click(kSendButton));
        ASSERT_EQ(_session.GetMessages().size(), 1u);
        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Queued);

        ASSERT_NO_FATAL_FAILURE(Type("second"));
        ASSERT_NO_FATAL_FAILURE(Click(kSendButton));
        EXPECT_EQ(_session.GetMessages().size(), 1u) << "a turn is in work";

        ASSERT_NO_FATAL_FAILURE(Click(kStopButton));
        EXPECT_EQ(_session.GetTurn().state, AgentChatTurnState::Cancelled) << "a queued turn is cancelled at once";
    }

    TEST_F(AgentChatAssetTest, AFrameOverAStandingConversationAllocatesNothing) {
        Open();
        ASSERT_NO_FATAL_FAILURE(Type("hi"));
        PressEnter();
        Call("agentchat_poll", kReadyPoll);
        const String turn = Format("{}", _session.GetTurn().id);
        Call("agentchat_delta", Format(R"({{"turn":{},"text":"a reply that is long enough to wrap in a narrow window, at least a little"}})", turn));
        Call("agentchat_tool", Format(R"({{"turn":{},"call":"c1","name":"scene_get","state":"done","summary":"ok"}})", turn));
        _index.Disarm();
        for (int i = 0; i < kSteadyFrames; ++i) {
            Frame();
        }

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    /// The panel made in a browser page: the host is set before the model exists, which reads it once
    class AgentChatBrowserAssetTest : public AgentChatAssetTest {
    protected:
        ScopedEditorHost _browser{EditorHostKind::Browser};
    };

    TEST_F(AgentChatBrowserAssetTest, ThereIsNoStartAndAConnectedSidecarCanStillBeDisconnected) {
        Open();
        EXPECT_EQ(Find(kStartButton), nullptr);
        EXPECT_EQ(Find(kCopySetupButton), nullptr) << "a page serves no agent";
        EXPECT_EQ(Find(kStartMcpButton), nullptr);
        EXPECT_EQ(Find(kStopMcpButton), nullptr);

        Call("agentchat_poll", kReadyPoll);
        EXPECT_NE(Find(kDisconnectButton), nullptr);
    }

    TEST_F(AgentChatAssetTest, InTheChatLayoutOfA360UnitScreenNothingScrollsSidewaysAndAttachSelectionIsNotOffered) {
        constexpr ImVec2 kPhoneDisplay{360.0f, 640.0f};
        const EditorLayoutKind previous = GetActiveEditorLayout();
        SetActiveEditorLayout(EditorLayoutKind::Chat);
        EditorLayoutSource layout;
        layout.Set(EditorLayoutKind::Chat);
        ImGui::GetIO().DisplaySize = kPhoneDisplay;
        ImGuiStyle& style = ImGui::GetStyle();
        ApplyImGuiTheme(style, 1.0f, ImGuiSizeProfile::Touch);
        style.FontScaleDpi = GetImGuiFontFactor(ImGuiSizeProfile::Touch);

        AgentChatTestModel::mcpStatus = ControlServerStatus{.listening = true, .port = 65535};
        Open();
        // The widest state: the MCP server on, an agent that answers, a turn in work with a message and a tool
        Call("agentchat_poll", kReadyPoll);
        Call("agentchat_send", R"({"text":"Make the board larger and move the score under it, then add a button that starts a new game"})");
        Call("agentchat_poll", kReadyPoll);
        Call("agentchat_tool", R"({"turn":1,"call":"c1","name":"scene_set_node_with_a_long_name","state":"running","summary":"Board/Cells/Cell with a long summary of what is being changed"})");

        const ImGuiWindow* const window = ImGui::FindWindowByName("Chat###AgentChat");
        ASSERT_NE(window, nullptr);
        EXPECT_EQ(window->Size.x, kPhoneDisplay.x);
        EXPECT_EQ(window->ScrollMax.x, 0.0f);
        EXPECT_EQ(Find(kAttachButton), nullptr);
        // A pick is cited by a long path, which wraps beside its button
        ProbeSceneEditorHost host;
        const SceneEditorHostHandle hostHandle = SceneEditorHostRegistry::GetInstance().Register(host);
        SceneSelectedNode node;
        node.path = "Board/Cells/Row with a long name/Column with a long name/Cell with a long name of its own/Coin";
        host.selection.count = 1;
        host.selection.nodes.push_back(node);
        ViewportEditClickEvent::Emit(1.0f, 1.0f, 0);
        Settle();

        EXPECT_EQ(window->ScrollMax.x, 0.0f);
        EXPECT_EQ(window->ScrollMax.y, 0.0f) << "the transcript gives the citation its room";
        for (const StringView button : {kSendButton, kStopButton, kRevertButton, kInputField, kDisconnectButton, kDropCitationButton, kStopMcpButton, kCopySetupButton}) {
            const ImGuiItemRecord* item = Find(button);
            ASSERT_NE(item, nullptr) << String(button).c_str();
            EXPECT_GE(item->minX, 0.0f) << String(button).c_str();
            EXPECT_LE(item->maxX, kPhoneDisplay.x) << String(button).c_str();
            EXPECT_LE(item->maxY, kPhoneDisplay.y) << String(button).c_str();
        }

        Click(kDropCitationButton);
        EXPECT_EQ(Find(kDropCitationButton), nullptr);
        SetActiveEditorLayout(previous);
    }

}  // namespace BECore::Tests
