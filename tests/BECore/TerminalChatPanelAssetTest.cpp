#include <BECore/AgentEditTestScene.h>
#include <BECore/FakeControlEndpoint.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/TerminalViewText.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Common/EngineEnvironment.h>
#include <Common/FakeEditorPanel.h>
#include <Common/PanelTreeHelpers.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestShell.h>
#include <Common/Wait.h>
#include <Events/ApplicationEvents.h>
#include <Events/SubscriptionHolder.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/Feedback/AgentChangesView.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <Widgets/PanelAssets/PanelSlots.h>
#include <Widgets/RemoteEditor/RemoteSession.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <Widgets/Terminal/TerminalChatModel.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <Widgets/Terminal/TerminalInsert.h>
#include <Widgets/Terminal/TerminalSlots.h>
#include <Widgets/Todo/TodoEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{900.0f, 500.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr uint32_t kShortGraceMs = 300;
        constexpr StringView kUrl = "http://127.0.0.1:1234/mcp";
        constexpr StringView kToken = "secret-token";
        constexpr StringView kBegin = "Begin";
        constexpr StringView kStartMcp = "Start MCP and begin";
        constexpr StringView kRestartWithMcp = "Restart with MCP";
        constexpr StringView kRestart = "Restart";
        constexpr StringView kEchoProgram = "stty -echo -icanon; echo ready; exec cat -v";

        Path TerminalChatPanelFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "TerminalChatPanel.xml";
        }

        bool IsKnownCommand(StringView name) {
            return FindEditorCommand(name) != nullptr;
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        /// The part of an ImGui label that the person reads: before the first `##`
        StringView ShownLabel(StringView label) {
            const size_t id = label.find("##");
            return id == StringView::npos ? label : label.substr(0, id);
        }

        /// The commands and toasts the window's buttons send, and the MCP server's start requests, which `answer` can grant
        class Recorder : public SubscriptionHolder {
        public:
            Recorder() {
                Subscribe<EditorCommandEvent, &Recorder::OnCommand>(this);
                Subscribe<EditorToastEvent, &Recorder::OnToast>(this);
                Subscribe<TodoNewEntryRequestEvent, &Recorder::OnNewEntry>(this);
                Subscribe<ApplicationEvents::StartMcpServerRequestEvent, &Recorder::OnStartRequest>(this);
            }

            void OnNewEntry(const TodoNewEntryRequestEvent& event) {
                newEntries.push_back(Format("{}|{}", event.tabTitle, event.program));
            }

            void OnCommand(const EditorCommandEvent& event) {
                commands.push_back(String(event.commandId.ToStringView()));
                arguments.push_back(event.argument);
            }

            void OnToast(const EditorToastEvent& event) {
                toasts.push_back(event.text);
            }

            void OnStartRequest(const ApplicationEvents::StartMcpServerRequestEvent&) {
                ++startRequests;
                if (answer != nullptr) {
                    *answer = true;
                }
            }

            Vector<String> commands;
            Vector<String> arguments;
            Vector<String> toasts;
            /// `title|program` of each `TodoNewEntryRequestEvent`
            Vector<String> newEntries;
            int startRequests = 0;
            /// Set to true when a start request comes: the server that listens from then on
            bool* answer = nullptr;
        };

    }  // namespace

    /// The shipped `TerminalChatPanel.xml` drawn over `TerminalChatModel` and the screen slot in an ImGui context with no backend, over a fake program in
    /// place of the shell and a server that the test switches on and off. The fixture does what the chat window does around the model: updates the list,
    /// hands the slot the model's session and turns its focus requests into the slot's
    class TerminalChatPanelAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            const FunctionRef<bool(StringView)> knownCommand(IsKnownCommand);
            const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
            PanelValidationContext context;
            context.isKnownCommand = knownCommand;
            context.isKnownModel = knownModel;
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(TerminalChatPanelFile()), context);
            ASSERT_TRUE(loaded.asset);
            ASSERT_TRUE(loaded.issues.empty());
            _asset = loaded.asset;
            _windowName = Format("{}###chat1", _asset->title);
            _interpreter.Prepare(_asset);

            _chats.SetWorkingDirectory(_folder.PathOf("."));
            _chats.SetKillGraceMs(kShortGraceMs);
            _chats.SetEnvironmentSource([this]() -> Optional<McpTerminalEnvironment> {
                ++_issued;
                return McpTerminalEnvironment{String(kUrl), String(kToken), _clientless ? String() : Format("terminal-{}", _issued), _generation};
            });
            _chats.SetServerState([this] { return McpServerState{_listening, _generation}; });
            _chats.SetRevokeSink([this](StringView name) { _revoked.emplace_back(name); });
            _model = New<TerminalChatModel>();
            if (TestShell().empty()) {
                GTEST_SKIP() << "no POSIX shell for the scripts";
            }
        }

        void TearDown() override {
            _handle.Reset();
            _hostHandle.Reset();
            _model = {};
            _interpreter.Prepare(IntrusivePtr<PanelAsset>{});
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        /// A new chat window: the chat is added and not begun; with the server on the window begins at once, as a new one does
        void Open(StringView script, bool listening) {
            _listening = listening;
            _chats.SetProgram(TestShellArguments(script));
            _id = AddChat();
            _model->SetChat(_chats, _id);
            _model->Initialize();
            TerminalChatModel* model = _model.Get();
            _handle = _sources.Register("chat", [model] { return model->GetObject(); });
            _screen.Register(_panelSlots);
            _changes.Register(_panelSlots);
            _model->BeginIfServerListens();
            Settle();
        }

        TerminalChatId AddChat() {
            const std::expected<TerminalChatId, String> added = _chats.Add(_kind);
            EXPECT_TRUE(added);
            return added ? *added : 0;
        }

        const TerminalChatPanelView& View() const {
            return _model->GetView();
        }

        const TerminalChatView& Chat() const {
            return Require(_chats.Find(_id));
        }

        TerminalSession& Session() {
            return Require(_chats.GetSession(_id));
        }

        /// The Scene Editor's selection: one node with this path
        void SelectNode(StringView path) {
            SceneSelectedNode node;
            node.path = String(path);
            _host.selection.nodes = {node};
            _host.inspected.hasSelection = true;
            if (!_hostHandle) {
                _hostHandle = SceneEditorHostRegistry::GetInstance().Register(_host);
            }
        }

        bool ScreenHas(TerminalSession& session, StringView part) {
            return Contains(RunsText(session.GetView()), part);
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _chats.Update();
            _model->Update();
            _screen.SetSession(_model->GetSession());
            _screen.SetAttachment(_model->GetAttachment());
            if (_model->TakeScreenFocusRequest()) {
                _screen.RequestFocus();
            }
            if (!_model->IsClosed()) {
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kWindowSize);
                if (ImGui::Begin(_windowName.c_str())) {
                    _interpreter.Draw(_sources, _result, &_panelSlots);
                }
                ImGui::End();
            } else {
                _result = {};
            }
            ImGui::Render();
            if (_result.clicked) {
                EXPECT_TRUE(_model->RunCommand(_result.command, _result.argument)) << _result.command.c_str();
            }
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        bool FramesUntil(FunctionRef<bool()> done) {
            return WaitUntil([&] {
                Frame();
                return done();
            });
        }

        const ImGuiItemRecord* Find(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                // A popup is a window whose name holds its title too: only what is drawn inside a window is meant
                if (item.visible && item.label != item.window && Contains(item.label, part)) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// The drawn button whose text is exactly @p text ("Restart" is not "Restart with MCP")
        const ImGuiItemRecord* FindButton(StringView text) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label != item.window && ShownLabel(item.label).ends_with(text)) {
                    return &item;
                }
            }
            return nullptr;
        }

        int OfferCount() {
            int count = 0;
            for (const StringView text : {kBegin, kStartMcp, kRestartWithMcp}) {
                count += FindButton(text) != nullptr ? 1 : 0;
            }
            return count;
        }

        /// No drawn item says the MCP is off
        bool SaysMcpIsOff() {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && Contains(item.label, "MCP is off")) {
                    return true;
                }
            }
            return false;
        }

        void Click(StringView part) {
            const ImGuiItemRecord* item = Find(part);
            ASSERT_NE(item, nullptr) << String(part).c_str();
            ClickItem(*item);
        }

        void ClickButton(StringView text) {
            const ImGuiItemRecord* item = FindButton(text);
            ASSERT_NE(item, nullptr) << String(text).c_str();
            ClickItem(*item);
        }

        void ClickItem(const ImGuiItemRecord& item) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item.CenterX(), item.CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        // The seams of the list capture these, and its destructor calls the sink: the list is destroyed first
        Vector<String> _revoked;
        int _issued = 0;
        bool _listening = true;
        bool _clientless = false;
        uint32_t _generation = 1;
        /// What `AddChat` makes; the program is the test's whatever the kind
        TerminalLauncherKind _kind = TerminalLauncherKind::Shell;
        /// Where the programs run: before the chats, so it goes after them
        TestTempFolder _folder{"terminal_panel"};
        TerminalChats _chats;
        TerminalChatId _id = 0;
        IntrusivePtr<TerminalChatModel> _model;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<PanelAsset> _asset;
        String _windowName;
        PanelDataSources _sources;
        PanelSourceHandle _handle;
        PanelSlots _panelSlots;
        TerminalSlots _screen;
        AgentChangesView _changes;
        PanelInterpreter _interpreter;
        PanelDrawResult _result;
        ProbeSceneEditorHost _host;
        SceneEditorHostHandle _hostHandle;
    };

    TEST_F(TerminalChatPanelAssetTest, TheAssetIsADockedWindowThatNoCommandShowsOrHides) {
        EXPECT_EQ(_asset->id, "TerminalChat");
        EXPECT_TRUE(_asset->command.empty()) << "a chat window is made by the widget, not opened by a command";
        EXPECT_EQ(_asset->window, PanelWindowKind::Docked);
    }

    TEST_F(TerminalChatPanelAssetTest, ABegunChatWithTheServerOnHasTheVariablesAClientAndNoNotice) {
        ASSERT_NO_FATAL_FAILURE(Open("printf '<%s|%s|%s>\\n' \"$TERM\" \"$BAGI_MCP_URL\" \"$BAGI_MCP_TOKEN\"; exec cat", true));
        ASSERT_EQ(Chat().phase, TerminalSessionPhase::Running);

        const String expected = Format("<xterm-256color|{}|{}>", kUrl, kToken);
        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(Session(), expected); })) << RunsText(Session().GetView()).c_str();
        EXPECT_FALSE(View().clientText.empty());
        EXPECT_EQ(View().clientText, "terminal-1");
        EXPECT_TRUE(View().mcpText.empty());
        EXPECT_EQ(OfferCount(), 0);
        EXPECT_EQ(FindButton(kRestart), nullptr) << "a running chat with its client has nothing to restart";

        const ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
        ASSERT_NE(focused, nullptr);
        EXPECT_TRUE(Contains(focused->Name, "##terminal")) << "a chat that just began takes the keyboard without a click";
    }

    TEST_F(TerminalChatPanelAssetTest, WithTheServerOffNothingStartsAndTheWindowOffersStartMcpAndBegin) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));

        EXPECT_EQ(Chat().phase, TerminalSessionPhase::NotStarted);
        EXPECT_EQ(_issued, 0) << "no client is issued for a start that does not happen";
        EXPECT_FALSE(View().mcpText.empty());
        EXPECT_NE(FindButton(kStartMcp), nullptr);
        EXPECT_EQ(OfferCount(), 1);
        EXPECT_EQ(Find("Show calls"), nullptr);
        EXPECT_EQ(Find("Send"), nullptr) << "a chat that has not begun has no field to write to";
    }

    TEST_F(TerminalChatPanelAssetTest, StartMcpAndBeginAsksTheServerToStartAndBeginsWhenItListens) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        Recorder recorder;
        recorder.answer = &_listening;

        ASSERT_NO_FATAL_FAILURE(ClickButton(kStartMcp));

        EXPECT_EQ(recorder.startRequests, 1);
        EXPECT_EQ(Chat().phase, TerminalSessionPhase::Running);
        EXPECT_EQ(_issued, 1);
        EXPECT_EQ(View().clientText, "terminal-1");
        EXPECT_EQ(OfferCount(), 0);
    }

    TEST_F(TerminalChatPanelAssetTest, ABeginTheServerAnswersLaterStillHappensWithinTheWait) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        Recorder recorder;

        ASSERT_NO_FATAL_FAILURE(ClickButton(kStartMcp));
        EXPECT_EQ(recorder.startRequests, 1);
        EXPECT_EQ(Chat().phase, TerminalSessionPhase::NotStarted);

        _listening = true;
        EXPECT_TRUE(FramesUntil([&] { return Chat().phase == TerminalSessionPhase::Running; }));
        EXPECT_EQ(_issued, 1);
        EXPECT_EQ(recorder.startRequests, 1) << "the retry asks nothing again";
        EXPECT_TRUE(recorder.toasts.empty());
    }

    TEST_F(TerminalChatPanelAssetTest, AServerThatNeverStartsIsAToastAfterTheWaitAndTheChatStaysNotBegun) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        Recorder recorder;
        ASSERT_NO_FATAL_FAILURE(ClickButton(kStartMcp));

        for (uint32_t i = 0; i < kMcpStartWaitFrames + 5; ++i) {
            Frame();
        }

        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "did not start")) << recorder.toasts[0].c_str();
        EXPECT_EQ(Chat().phase, TerminalSessionPhase::NotStarted);
        EXPECT_EQ(_issued, 0);
    }

    TEST_F(TerminalChatPanelAssetTest, ANewWindowDoesNotAskTheServerToStartItself) {
        Recorder recorder;
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));

        EXPECT_EQ(recorder.startRequests, 0) << "the person presses the button";
        EXPECT_EQ(Chat().phase, TerminalSessionPhase::NotStarted);
    }

    TEST_F(TerminalChatPanelAssetTest, ARestoredChatIsNotBegunEvenWithTheServerOnAndBeginStartsIt) {
        _listening = true;
        _chats.SetProgram(TestShellArguments("exec cat"));
        const TerminalRestoredChat restored{7, TerminalLauncherKind::Shell, "Shell 3"};
        _chats.Restore(Span<const TerminalRestoredChat>(&restored, 1), 8);
        _id = 7;
        _model->SetChat(_chats, _id);
        _model->Initialize();
        TerminalChatModel* model = _model.Get();
        _handle = _sources.Register("chat", [model] { return model->GetObject(); });
        _screen.Register(_panelSlots);
        Settle();
        Settle();

        EXPECT_EQ(Chat().phase, TerminalSessionPhase::NotStarted) << "a restored window starts no program unasked";
        EXPECT_EQ(_issued, 0);
        EXPECT_NE(FindButton(kBegin), nullptr);

        ASSERT_NO_FATAL_FAILURE(ClickButton(kBegin));
        EXPECT_EQ(Chat().phase, TerminalSessionPhase::Running);
        EXPECT_EQ(_issued, 1);
    }

    TEST_F(TerminalChatPanelAssetTest, AChatWhoseClientIsOfAnEarlierServerIsOfferedRestartWithMcpAndTheWindowNeverSaysMcpIsOff) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        ASSERT_EQ(OfferCount(), 0);

        _generation = 2;
        Settle();

        EXPECT_TRUE(View().offerRestart);
        EXPECT_NE(FindButton(kRestartWithMcp), nullptr);
        EXPECT_FALSE(SaysMcpIsOff()) << "the server listens";
        EXPECT_FALSE(Contains(View().mcpText, "MCP is off")) << View().mcpText.c_str();

        ASSERT_NO_FATAL_FAILURE(ClickButton(kRestartWithMcp));
        EXPECT_EQ(_issued, 2);
        EXPECT_EQ(_revoked, Vector<String>{"terminal-1"}) << "the old token goes once the new one is in hand";
        EXPECT_EQ(View().clientText, "terminal-2");
        EXPECT_EQ(OfferCount(), 0);
        EXPECT_EQ(Chat().phase, TerminalSessionPhase::Running);
    }

    TEST_F(TerminalChatPanelAssetTest, ARunningChatWithNoClientIsOfferedRestartWithMcp) {
        _clientless = true;
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        EXPECT_TRUE(View().clientText.empty());
        EXPECT_NE(FindButton(kRestartWithMcp), nullptr);
        EXPECT_FALSE(SaysMcpIsOff());
    }

    TEST_F(TerminalChatPanelAssetTest, AServerThatWentOffUnderARunningChatSaysSoAndLeavesTheProgramRunning) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        _listening = false;
        Settle();

        EXPECT_TRUE(Contains(View().mcpText, "MCP is off")) << View().mcpText.c_str();
        EXPECT_NE(FindButton(kStartMcp), nullptr);
        EXPECT_EQ(Chat().phase, TerminalSessionPhase::Running) << "a running chat is never ended because the server is off";
        EXPECT_TRUE(_revoked.empty());
    }

    TEST_F(TerminalChatPanelAssetTest, NeverTwoOfTheThreeButtonsAtOnce) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        EXPECT_EQ(OfferCount(), 1);

        _listening = true;
        Settle();
        EXPECT_EQ(OfferCount(), 1);
        EXPECT_NE(FindButton(kBegin), nullptr);

        ASSERT_NO_FATAL_FAILURE(ClickButton(kBegin));
        EXPECT_EQ(OfferCount(), 0);

        _generation = 2;
        Settle();
        EXPECT_EQ(OfferCount(), 1);

        _listening = false;
        Settle();
        EXPECT_EQ(OfferCount(), 1);
        EXPECT_NE(FindButton(kStartMcp), nullptr);
    }

    TEST_F(TerminalChatPanelAssetTest, WhenTheProgramExitsRestartAppearsAndGoesThroughTheSameGate) {
        ASSERT_NO_FATAL_FAILURE(Open("exit 3", true));
        ASSERT_TRUE(FramesUntil([&] { return Chat().phase == TerminalSessionPhase::Exited; }));
        Settle();

        EXPECT_TRUE(View().canRestart);
        EXPECT_TRUE(Contains(View().statusText, "code 3")) << View().statusText.c_str();
        EXPECT_NE(FindButton(kRestart), nullptr);
        EXPECT_EQ(OfferCount(), 0) << "an ended program has Restart alone";
        EXPECT_EQ(_revoked, Vector<String>{"terminal-1"}) << "the token is revoked once when the program ends";

        // With the server off the click asks it to start and begins nothing until it listens
        _listening = false;
        Recorder recorder;
        ASSERT_NO_FATAL_FAILURE(ClickButton(kRestart));
        EXPECT_EQ(recorder.startRequests, 1);
        EXPECT_EQ(Chat().phase, TerminalSessionPhase::Exited);
        EXPECT_EQ(_issued, 1);

        _listening = true;
        EXPECT_TRUE(FramesUntil([&] { return _issued == 2; }));
        EXPECT_TRUE(FramesUntil([&] { return _revoked.size() == 2; }));
        EXPECT_EQ(_revoked, (Vector<String>{"terminal-1", "terminal-2"}));
    }

#if defined(SDL_PLATFORM_WINDOWS)

    TEST_F(TerminalChatPanelAssetTest, AnExitCodeThatIsAStatusOfWindowsIsShownInHexadecimal) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        // What a program ended by Ctrl+C reports
        _chats.SetProgram({"cmd.exe", "/d", "/c", "exit -1073741510"});
        _listening = true;
        ASSERT_TRUE(_model->RunCommand("terminal.begin", ""));
        ASSERT_TRUE(FramesUntil([&] { return View().exited; }));

        EXPECT_TRUE(Contains(View().statusText, "code 0xC000013A")) << View().statusText.c_str();
    }

#endif

    TEST_F(TerminalChatPanelAssetTest, ClosingARunningChatAsksFirstAndKeepLeavesItAlone) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        _model->RequestClose();
        Settle();
        EXPECT_TRUE(View().confirmClose);
        EXPECT_TRUE(Contains(View().confirmText, "still running")) << View().confirmText.c_str();

        ASSERT_NO_FATAL_FAILURE(Click("Keep"));
        EXPECT_FALSE(View().confirmClose);
        EXPECT_FALSE(_model->IsClosed());
        EXPECT_TRUE(_revoked.empty());
    }

    TEST_F(TerminalChatPanelAssetTest, ConfirmingTheCloseEndsTheProgramAndRevokesItsTokenOnce) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        _model->RequestClose();
        Settle();

        ASSERT_NO_FATAL_FAILURE(Click("Close chat"));

        EXPECT_TRUE(_model->IsClosed());
        EXPECT_EQ(_chats.GetCount(), 0u);
        EXPECT_EQ(_revoked, Vector<String>{"terminal-1"});
        EXPECT_EQ(_model->GetSession(), nullptr);
    }

    TEST_F(TerminalChatPanelAssetTest, AChatWhoseProgramHasEndedClosesAtOnce) {
        ASSERT_NO_FATAL_FAILURE(Open("exit 0", true));
        ASSERT_TRUE(FramesUntil([&] { return Chat().phase == TerminalSessionPhase::Exited; }));

        _model->RequestClose();
        Settle();

        EXPECT_TRUE(_model->IsClosed());
    }

    TEST_F(TerminalChatPanelAssetTest, AChatNotBegunClosesAtOnceWithNoTokenToRevoke) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));

        _model->RequestClose();
        Settle();

        EXPECT_TRUE(_model->IsClosed());
        EXPECT_TRUE(_revoked.empty());
    }

    TEST_F(TerminalChatPanelAssetTest, ACloseAnswerOfAnotherChatsPopupLeavesThisChatAlone) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        const TerminalChatId other = AddChat();
        ASSERT_EQ(_chats.Begin(other), TerminalBeginResult::Started);
        _chats.RequestClose(other);
        _chats.Update();
        ASSERT_EQ(_chats.GetPendingClose(), other);

        EXPECT_TRUE(_model->RunCommand("terminal.closeConfirm", ""));

        EXPECT_FALSE(_model->IsClosed());
        EXPECT_EQ(_chats.GetPendingClose(), other);
        EXPECT_EQ(_chats.GetCount(), 2u);
    }

    TEST_F(TerminalChatPanelAssetTest, AChatWithAClientShowsItsNameAndTheTwoButtons) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        EXPECT_NE(Find("Show calls"), nullptr);
        EXPECT_NE(Find("Revert"), nullptr);
    }

    TEST_F(TerminalChatPanelAssetTest, ShowCallsOpensTheConsoleAndSendsTheChatsClientName) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        FakeEditorPanel console;
        EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kConsole, console);
        Recorder recorder;

        ASSERT_NO_FATAL_FAILURE(Click("Show calls"));

        EXPECT_TRUE(console.isOpen);
        ASSERT_EQ(recorder.commands.size(), 1u);
        EXPECT_EQ(recorder.commands[0], "console.showClient");
        EXPECT_EQ(recorder.arguments[0], "terminal-1");
        EXPECT_TRUE(_model->TakeConsoleFocusRequest()) << "the window brings the Console to the front";
        EXPECT_FALSE(_model->TakeConsoleFocusRequest());
    }

    TEST_F(TerminalChatPanelAssetTest, AChatNotBegunHasNoButtonsAndShowCallsSaysWhy) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        FakeEditorPanel console;
        EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kConsole, console);
        Recorder recorder;

        EXPECT_TRUE(View().clientText.empty());
        EXPECT_EQ(Find("Show calls"), nullptr);

        EXPECT_TRUE(_model->RunCommand("terminal.showCalls", ""));
        EXPECT_FALSE(console.isOpen);
        EXPECT_TRUE(recorder.commands.empty());
        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "no MCP client")) << recorder.toasts[0].c_str();
    }

    TEST_F(TerminalChatPanelAssetTest, RevertTakesBackTheClientsStepsAndLeavesThemInRedo) {
        AgentEditTestScene scene;
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        EXPECT_FALSE(View().canRevert) << "nothing was done yet";

        ASSERT_NO_FATAL_FAILURE(scene.AddStep("A", "terminal-1"));
        ASSERT_NO_FATAL_FAILURE(scene.AddStep("B", "terminal-1"));
        Settle();
        EXPECT_TRUE(View().canRevert);

        Recorder recorder;
        ASSERT_NO_FATAL_FAILURE(Click("Revert"));

        EXPECT_EQ(AgentEditTestScene::History().GetSteps().GetPosition(), 0u);
        EXPECT_EQ(AgentEditTestScene::History().GetSteps().GetStepCount(), 2u) << "the steps stay in redo";
        EXPECT_EQ(scene.Find("A"), nullptr);
        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "Reverted what terminal-1 did: 2 step")) << recorder.toasts[0].c_str();
        EXPECT_FALSE(View().canRevert);
    }

    TEST_F(TerminalChatPanelAssetTest, RevertDoesNothingWhileAPersonsStepIsOnTop) {
        AgentEditTestScene scene;
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        ASSERT_NO_FATAL_FAILURE(scene.AddStep("A", "terminal-1"));
        ASSERT_NO_FATAL_FAILURE(scene.AddStep("Mine", "editor"));
        Settle();
        EXPECT_FALSE(View().canRevert);

        Recorder recorder;
        EXPECT_TRUE(_model->RunCommand("terminal.revertTab", ""));
        EXPECT_EQ(AgentEditTestScene::History().GetSteps().GetPosition(), 2u);
        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "Nothing to revert now")) << recorder.toasts[0].c_str();
    }

    TEST_F(TerminalChatPanelAssetTest, ARevertRefusedByAnOpenGroupSaysTheStepIsNotClosedYet) {
        AgentEditTestScene scene;
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        ASSERT_NO_FATAL_FAILURE(scene.AddStep("A", "terminal-1"));
        AgentEditTestScene::History().BeginGroup(scene.GetScene(), "Agent terminal-1");
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.revertTab", ""));
        AgentEditTestScene::History().EndGroup();

        EXPECT_EQ(AgentEditTestScene::History().GetSteps().GetPosition(), 1u);
        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "not closed yet")) << recorder.toasts[0].c_str();
    }

    TEST_F(TerminalChatPanelAssetTest, ANodePathIsPastedIntoAProgramThatAskedForBracketedPasteWithTheBracketsAndTheScreenGetsTheKeyboard) {
        ASSERT_NO_FATAL_FAILURE(Open("stty -echo -icanon; printf '\\033[?2004h'; echo ready; exec cat -v", true));
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "ready"); }));
        SelectNode("Root/Ball");
        ImGui::SetWindowFocus(nullptr);
        Settle();
        ASSERT_TRUE(View().canInsertNode);

        ASSERT_NO_FATAL_FAILURE(Click("##insertNode"));

        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "^[[200~Root/Ball^[[201~"); })) << RunsText(Session().GetView()).c_str();
        const ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
        ASSERT_NE(focused, nullptr);
        EXPECT_TRUE(Contains(focused->Name, "##terminal"));
    }

    TEST_F(TerminalChatPanelAssetTest, ANodePathIsPastedAsPlainTextWithNoEnterIntoAProgramThatDidNotAsk) {
        ASSERT_NO_FATAL_FAILURE(Open("stty -echo; echo ready; read line; echo first:$line", true));
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "ready"); }));
        SelectNode("Root/Ball");

        ASSERT_NO_FATAL_FAILURE(Click("##insertNode"));
        Settle();
        EXPECT_FALSE(ScreenHas(Session(), "first:")) << "the line is not submitted: no Enter was pressed";

        Session().SendKey(TerminalKey::Enter);
        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "first:Root/Ball"); })) << RunsText(Session().GetView()).c_str();
        EXPECT_FALSE(Contains(RunsText(Session().GetView()), "200~"));
    }

    TEST_F(TerminalChatPanelAssetTest, AClickInAWindowPastesIntoThisChatOnly) {
        ASSERT_NO_FATAL_FAILURE(Open(kEchoProgram, true));
        const TerminalChatId other = AddChat();
        ASSERT_EQ(_chats.Begin(other), TerminalBeginResult::Started);
        TerminalSession& own = Session();
        TerminalSession& foreign = Require(_chats.GetSession(other));
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(own, "ready") && ScreenHas(foreign, "ready"); }));
        SelectNode("Root/Ball");

        ASSERT_NO_FATAL_FAILURE(Click("##insertNode"));

        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(own, "Root/Ball"); })) << RunsText(own.GetView()).c_str();
        EXPECT_FALSE(ScreenHas(foreign, "Root/Ball")) << "the other chat gets nothing";
    }

    TEST_F(TerminalChatPanelAssetTest, TheInsertButtonsAreEnabledOnlyWhileTheProgramRunsAndTheirTextExists) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        SelectNode("Root/Ball");
        AssetSelectedEvent::Emit("config/Thing.xml"_intern);
        Settle();
        EXPECT_FALSE(View().canInsertNode) << "not begun";
        EXPECT_FALSE(View().canInsertAsset);
        EXPECT_FALSE(View().canInsertContext);

        _listening = true;
        ASSERT_TRUE(_model->RunCommand("terminal.begin", ""));
        Settle();
        EXPECT_TRUE(View().canInsertNode);
        EXPECT_TRUE(View().canInsertAsset);
        EXPECT_TRUE(View().canInsertContext);

        _host.inspected.hasSelection = false;
        Settle();
        EXPECT_FALSE(View().canInsertNode) << "no selection";
        EXPECT_TRUE(View().canInsertAsset);
        EXPECT_TRUE(View().canInsertContext) << "the context always has the branch, the game and the scene";

        _hostHandle.Reset();
        Settle();
        EXPECT_FALSE(View().canInsertNode) << "no Scene Editor";

        _chats.SetProgram(TestShellArguments("exit 0"));
        ASSERT_TRUE(_model->RunCommand("terminal.begin", ""));
        ASSERT_TRUE(FramesUntil([&] { return View().exited; }));
        EXPECT_FALSE(View().canInsertAsset) << "the program ended";
        EXPECT_FALSE(View().canInsertContext);
    }

    TEST_F(TerminalChatPanelAssetTest, TheNodeButtonIsOffWhileTheEditorIsAttachedToAProgram) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        SelectNode("Root/Ball");
        Settle();
        ASSERT_TRUE(View().canInsertNode);

        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession remote(endpoint.Factory());
        const RemoteSessionHandle handle = RemoteSessionRegistry::GetInstance().Register(remote);
        ASSERT_TRUE(remote.Attach("ws://127.0.0.1:8765").has_value());
        Settle();
        EXPECT_FALSE(View().canInsertNode) << "the node shown as selected is the program's, and no local path can be pasted for it";
        EXPECT_TRUE(View().canInsertContext);

        remote.Detach();
        Settle();
        EXPECT_TRUE(View().canInsertNode);
    }

    TEST_F(TerminalChatPanelAssetTest, ANewWindowWithNoAssetPickedHasTheAssetButtonOff) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        EXPECT_FALSE(View().canInsertAsset);
        EXPECT_TRUE(View().canInsertContext);
    }

    TEST_F(TerminalChatPanelAssetTest, AClickOnADisabledInsertButtonSendsNothing) {
        ASSERT_NO_FATAL_FAILURE(Open(kEchoProgram, true));
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "ready"); }));
        ASSERT_FALSE(View().canInsertNode);
        Recorder recorder;

        ASSERT_NO_FATAL_FAILURE(Click("##insertNode"));
        ASSERT_NO_FATAL_FAILURE(Click("##insertAsset"));
        Settle();

        EXPECT_TRUE(recorder.toasts.empty()) << "a disabled button runs no command: it would have said there is no node";
        EXPECT_EQ(RunsText(Session().GetView()).find("Root"), String::npos);
    }

    TEST_F(TerminalChatPanelAssetTest, NoNodeAndNoAssetAreAToastAndNothingIsPasted) {
        ASSERT_NO_FATAL_FAILURE(Open(kEchoProgram, true));
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "ready"); }));
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.insertNode", ""));
        EXPECT_TRUE(_model->RunCommand("terminal.insertAsset", ""));
        SelectNode("");
        EXPECT_TRUE(_model->RunCommand("terminal.insertNode", ""));
        Settle();

        ASSERT_EQ(recorder.toasts.size(), 3u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "No node selected")) << recorder.toasts[0].c_str();
        EXPECT_TRUE(Contains(recorder.toasts[1], "No asset selected")) << recorder.toasts[1].c_str();
        EXPECT_TRUE(Contains(recorder.toasts[2], "No node selected")) << "a node with no path is none";
        EXPECT_EQ(RunsText(Session().GetView()).find("select"), String::npos);
        EXPECT_FALSE(_model->TakeScreenFocusRequest());
    }

    TEST_F(TerminalChatPanelAssetTest, AnInsertCommandOfAProgramThatDoesNotRunDoesNothing) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        SelectNode("Root/Ball");
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.insertNode", ""));
        EXPECT_TRUE(_model->RunCommand("terminal.insertContext", ""));

        EXPECT_TRUE(recorder.toasts.empty());
        EXPECT_FALSE(_model->TakeScreenFocusRequest());
    }

    TEST_F(TerminalChatPanelAssetTest, TheContextPastedHasTheNodeAndTheAssetAndNoLog) {
        ASSERT_NO_FATAL_FAILURE(Open(kEchoProgram, true));
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "ready"); }));
        SelectNode("Root/Ball");
        AssetSelectedEvent::Emit("config/Thing.xml"_intern);
        LOG_WARNING("A line the context must not carry");

        EXPECT_TRUE(_model->RunCommand("terminal.insertContext", ""));
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "config/Thing.xml"); })) << RunsText(Session().GetView()).c_str();

        const String screen = RunsText(Session().GetView());
        EXPECT_TRUE(Contains(screen, "Root/Ball")) << screen.c_str();
        EXPECT_FALSE(Contains(screen, "\"log\"")) << screen.c_str();
        EXPECT_FALSE(Contains(screen, "must not carry"));
    }

    TEST_F(TerminalChatPanelAssetTest, AShellChatHasNoLineAboutWhatGoesWithAMessage) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        EXPECT_FALSE(View().showAttachment);
        EXPECT_EQ(_model->GetAttachment(), nullptr);
    }

    TEST_F(TerminalChatPanelAssetTest, AnAgentChatShowsTheChosenNodeOrFileUntilItIsDetached) {
        _kind = TerminalLauncherKind::Claude;
        _chats.SetProgramFinder([](StringView) -> Optional<String> { return String("/bin/sh"); });
        SelectNode("Canvas/Button");
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        EXPECT_TRUE(View().hasAttachment);
        EXPECT_TRUE(Contains(View().attachmentText, "Canvas/Button")) << View().attachmentText.c_str();

        AssetSelectedEvent::Emit("assets/sprites/gem.png"_intern);
        Settle();
        EXPECT_TRUE(Contains(View().attachmentText, "assets/sprites/gem.png")) << View().attachmentText.c_str();

        EXPECT_TRUE(_model->RunCommand("terminal.detach", ""));
        Settle();
        EXPECT_TRUE(View().showAttachment);
        EXPECT_FALSE(View().hasAttachment);
    }

    TEST_F(TerminalChatPanelAssetTest, ThereIsNoSendCommandAndNoComposeFieldInTheAsset) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        EXPECT_FALSE(_model->RunCommand("terminal.send", ""));
        for (const StringView id : {"composeText", "send", "compose"}) {
            EXPECT_EQ(FindElement(_asset->elements, id), nullptr) << String(id).c_str();
        }
    }

    TEST_F(TerminalChatPanelAssetTest, TheTopRowHoldsTheIconButtonsInsideTheWindowAboveTheScreen) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        const ImGuiWindow* screen = nullptr;
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            if (window->ParentWindow != nullptr && Contains(window->Name, "##terminal")) {
                screen = window;
            }
        }
        ASSERT_NE(screen, nullptr);
        for (const StringView id : {"##insertNode", "##insertAsset", "##insertContext", "##fileTodo", "Show calls", "Revert"}) {
            const ImGuiItemRecord* button = Find(id);
            ASSERT_NE(button, nullptr) << String(id).c_str();
            EXPECT_LE(button->maxY, screen->Pos.y) << String(id).c_str() << ": above the screen";
            EXPECT_LE(button->maxX, kWindowSize.x);
            EXPECT_GE(button->minX, 0.0f);
        }
        for (const StringView id : {"insertNode", "insertAsset", "insertContext", "fileTodo"}) {
            const PanelElement* element = FindElement(_asset->elements, id);
            ASSERT_NE(element, nullptr) << String(id).c_str();
            const PanelButton* button = element->Cast<PanelButton>();
            ASSERT_NE(button, nullptr);
            EXPECT_TRUE(button->text.empty()) << "icon only: a chat window may be narrow";
            EXPECT_FALSE(button->icon.empty());
            EXPECT_FALSE(button->tooltip.empty());
        }
        EXPECT_LE(screen->Pos.y + screen->Size.y, kWindowSize.y);
        EXPECT_GT(screen->Size.y, kWindowSize.y * 0.5f) << "with no field under it the screen fills the window";
    }

    TEST_F(TerminalChatPanelAssetTest, FilingATodoEntryEmitsTheChatsTitleAndProgramAndNothingElseAndNeverOpensThePanel) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        FakeEditorPanel todo;
        const EditorPanelHandle registered = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kTodo, todo);
        const String title = Chat().title;
        ASSERT_FALSE(Chat().clientName.empty());
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.fileTodo", ""));

        ASSERT_EQ(recorder.newEntries.size(), 1u);
        EXPECT_EQ(recorder.newEntries[0], Format("{}|Shell", title));
        EXPECT_FALSE(Contains(recorder.newEntries[0], Chat().clientName)) << "the client name sits next to the token";
        EXPECT_FALSE(Contains(recorder.newEntries[0], kToken));
        EXPECT_TRUE(recorder.toasts.empty());
        EXPECT_FALSE(todo.isOpen) << "the Todo panel is not opened from a chat";
    }

    TEST_F(TerminalChatPanelAssetTest, FilingWithNoTodoPanelIsAWarningAndEmitsNothing) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.fileTodo", ""));

        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "no Todo panel")) << recorder.toasts[0].c_str();
        EXPECT_TRUE(recorder.newEntries.empty());
    }

    TEST_F(TerminalChatPanelAssetTest, ATextQueuedBeforeTheProgramWroteIsPastedOnlyAfterTheScreenWentQuiet) {
        const TestTempFolder folder("chat_paste");
        const String go = folder.PathOf("go");
        // Silent until the test makes the file, so how late the machine runs the program changes nothing
        ASSERT_NO_FATAL_FAILURE(Open(Format("while [ ! -e '{}' ]; do sleep 0.01; done; {}", go, kEchoProgram), true));

        _model->PasteWhenQuiet(String("fix-the-board"));
        for (uint32_t i = 0; i < kPastePendingQuietFrames; ++i) {
            Frame();
        }
        EXPECT_FALSE(ScreenHas(Session(), "fix-the-board")) << "the program has written nothing yet: no quiet to wait for";

        folder.Write("go", String());
        // Only the list is updated while the program starts: the model counts frames, and a slow start must not reach its wait limit
        ASSERT_TRUE(WaitUntil([&] {
            _chats.Update();
            return ScreenHas(Session(), "ready");
        }));
        Frame();
        EXPECT_FALSE(ScreenHas(Session(), "fix-the-board")) << "the output has just changed the screen";
        for (uint32_t i = 0; i < kPastePendingQuietFrames + 2; ++i) {
            Frame();
        }
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "fix-the-board"); }));
        EXPECT_TRUE(View().started);
    }

    TEST_F(TerminalChatPanelAssetTest, ATextQueuedOnAChatWhoseProgramEndedIsDroppedWithAToast) {
        ASSERT_NO_FATAL_FAILURE(Open("echo bye", true));
        ASSERT_TRUE(FramesUntil([&] { return View().exited; }));
        Recorder recorder;

        _model->PasteWhenQuiet(String("fix-the-board"));
        Settle();

        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "program ended")) << recorder.toasts[0].c_str();
        EXPECT_FALSE(ScreenHas(Session(), "fix-the-board"));
    }

    TEST_F(TerminalChatPanelAssetTest, AProgramThatWritesNothingGetsTheTextOnlyAtTheWaitLimit) {
        // The terminal's own echo shows the paste on the screen of a program that never writes, so the screen says when it arrived
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        _model->PasteWhenQuiet(String("fix-the-board"));
        for (uint32_t i = 0; i + 10 < kPastePendingWaitFrames; ++i) {
            Frame();
        }
        EXPECT_FALSE(ScreenHas(Session(), "fix-the-board"));

        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(Session(), "fix-the-board"); })) << "the id is never lost";
    }

    TEST_F(TerminalChatPanelAssetTest, AResizeOfAScreenWithNoTextIsNotTheProgramWaitingForInput) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        static_cast<void>(_model->TakeScreenFocusRequest());
        // No window is drawn from here, as the screen slot would resize the terminal back. The model asks for the focus when it pastes
        const auto update = [this] {
            _chats.Update();
            _model->Update();
        };

        _model->PasteWhenQuiet(String("fix-the-board"));
        update();
        TerminalSession& session = Session();
        session.Resize(static_cast<uint16_t>(session.GetScreen()->GetRows() - 1), session.GetScreen()->GetCols());
        for (uint32_t i = 0; i < kPastePendingQuietFrames * 2; ++i) {
            update();
        }

        EXPECT_FALSE(_model->TakeScreenFocusRequest());
    }

}  // namespace BECore::Tests
