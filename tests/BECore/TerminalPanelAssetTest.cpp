#include <BECore/AgentChatTestScene.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Events/SubscriptionHolder.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <Widgets/Terminal/TerminalCompose.h>
#include <Widgets/Terminal/TerminalPanelModel.h>
#include <Widgets/Terminal/TerminalSlots.h>
#include <Widgets/Todo/TodoEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

#if defined(SDL_PLATFORM_APPLE) || defined(SDL_PLATFORM_LINUX)

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{900.0f, 500.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr StringView kUrl = "http://127.0.0.1:1234/mcp";
        constexpr StringView kToken = "secret-token";
        constexpr StringView kRestart = "Restart";
        constexpr StringView kOpenMcp = "MCP panel";
        constexpr StringView kViewMcpCommand = "view.mcpConnect";
        constexpr StringView kEchoProgram = "stty -echo -icanon; echo ready; exec cat -v";
        constexpr ImGuiKey kEdits[] = {ImGuiKey_Backspace, ImGuiKey_Delete};

        Path TerminalPanelFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "TerminalPanel.xml";
        }

        bool IsKnownCommand(StringView name) {
            return FindEditorCommand(name) != nullptr;
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        String ScreenText(const TerminalView& view) {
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

        class FakePanel : public IEditorPanel {
        public:
            [[nodiscard]] bool IsOpen() const override {
                return isOpen;
            }

            void SetOpen(bool open) override {
                isOpen = open;
            }

            bool isOpen = false;
        };

        /// The commands and toasts the panel's buttons and commands send
        class Recorder : public SubscriptionHolder {
        public:
            Recorder() {
                Subscribe<EditorCommandEvent, &Recorder::OnCommand>(this);
                Subscribe<EditorToastEvent, &Recorder::OnToast>(this);
                Subscribe<TodoNewEntryRequestEvent, &Recorder::OnNewEntry>(this);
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

            Vector<String> commands;
            Vector<String> arguments;
            Vector<String> toasts;
            /// `title|program` of each `TodoNewEntryRequestEvent`
            Vector<String> newEntries;
        };

        const PanelElement* FindElement(const Vector<IntrusivePtr<PanelElement>>& elements, StringView id) {
            for (const IntrusivePtr<PanelElement>& element : elements) {
                if (element->id == id) {
                    return element.Get();
                }
                if (const PanelElement* inner = FindElement(element->elements, id)) {
                    return inner;
                }
            }
            return nullptr;
        }

        Vector<String> Script(StringView script) {
            return {"/bin/sh", "-c", String(script)};
        }

    }  // namespace

    /// The shipped `TerminalPanel.xml` drawn over `TerminalPanelModel` and its slot in an ImGui context with no backend, over a fake program in
    /// place of the shell and an injected source in place of the editor's MCP server
    class TerminalPanelAssetTest : public ::testing::Test {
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
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(TerminalPanelFile()), context);
            ASSERT_TRUE(loaded.asset);
            ASSERT_TRUE(loaded.issues.empty());
            _asset = loaded.asset;
            _windowName = Format("{}###{}", _asset->title, _asset->id);
            _interpreter.Prepare(_asset);
            _model = New<TerminalPanelModel>();
        }

        void TearDown() override {
            _hostHandle.Reset();
            _handle.Reset();
            _model = {};
            _interpreter.Prepare(IntrusivePtr<PanelAsset>{});
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        /// Opens the panel the way the widget does: the model is initialized, its source is registered, and it is told it is open
        void Open(StringView script, bool mcpOn) {
            _model->SetProgram(Script(script));
            _model->SetSettingsFile(_settingsFile);
            _model->SetRevokeSink([this](StringView name) { _revoked.emplace_back(name); });
            _model->SetEnvironmentSource([this, mcpOn]() -> Optional<AgentChatTerminalEnvironment> {
                ++_environmentAsked;
                if (!mcpOn) {
                    return std::nullopt;
                }
                return AgentChatTerminalEnvironment{String(kUrl), String(kToken), Format("terminal-{}", _environmentAsked)};
            });
            _model->Initialize();
            TerminalPanelModel* model = _model.Get();
            _handle = _sources.Register("terminal", [model] { return model->GetObject(); });
            _model->OnOpenChanged(true);
            Settle();
        }

        const TerminalPanelView& View() const {
            return _model->GetView();
        }

        /// What the field's binding does while a person types
        void SetCompose(StringView text) {
            static_cast<TerminalPanelView*>(_model->GetObject().Address())->composeText = String(text);
            Settle();
        }

        /// The Scene Editor's selection: one node with this path
        void SelectNode(StringView path) {
            SceneSelectedNode node;
            node.path = String(path);
            _host.selection.nodes = {node};
            if (!_hostHandle) {
                _hostHandle = SceneEditorHostRegistry::GetInstance().Register(_host);
            }
        }

        bool ScreenHas(const TerminalSession& session, StringView part) {
            return Contains(ScreenText(session.GetView()), part);
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _model->Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kWindowSize);
            if (ImGui::Begin(_windowName.c_str())) {
                _interpreter.Draw(_sources, _result, nullptr);
            }
            ImGui::End();
            ImGui::Render();
            if (_result.clicked && _result.command == kViewMcpCommand) {
                // Another panel's command: the widget would emit it, no model of this panel runs it
                _forwarded.push_back(_result.command);
            } else if (_result.clicked) {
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

        void Click(StringView part) {
            const ImGuiItemRecord* item = Find(part);
            ASSERT_NE(item, nullptr) << String(part).c_str();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        IntrusivePtr<TerminalPanelModel> _model;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<PanelAsset> _asset;
        String _windowName;
        PanelDataSources _sources;
        PanelSourceHandle _handle;
        PanelInterpreter _interpreter;
        PanelDrawResult _result;
        int _environmentAsked = 0;
        /// An empty path is no file: a test never reads or writes the user's `terminal.json`
        Path _settingsFile;
        Vector<String> _revoked;
        Vector<String> _forwarded;
        ProbeSceneEditorHost _host;
        SceneEditorHostHandle _hostHandle;
    };

    TEST_F(TerminalPanelAssetTest, TheAssetIsTheHiddenTerminalWindowThatTheViewTerminalCommandOpens) {
        EXPECT_EQ(_asset->id, "Terminal");
        EXPECT_EQ(_asset->command, "view.terminal");
        EXPECT_FALSE(_asset->open);
        EXPECT_EQ(_windowName, "Terminal###Terminal");
    }

    TEST_F(TerminalPanelAssetTest, TheShellGetsTheTermAndTheMcpAddressAndTokenAndTheSlotTakesTheFocus) {
        ASSERT_NO_FATAL_FAILURE(Open("printf '<%s|%s|%s>\\n' \"$TERM\" \"$BAGI_MCP_URL\" \"$BAGI_MCP_TOKEN\"; exec cat", true));
        ASSERT_EQ(_model->GetSession().GetState().phase, TerminalSessionPhase::Running);

        const String expected = Format("<xterm-256color|{}|{}>", kUrl, kToken);
        EXPECT_TRUE(FramesUntil([&] { return Contains(ScreenText(_model->GetSession().GetView()), expected); })) << ScreenText(_model->GetSession().GetView()).c_str();
        EXPECT_FALSE(View().mcpOff);
        EXPECT_EQ(Find(kRestart), nullptr) << "a running shell with MCP has nothing to restart";

        const ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
        ASSERT_NE(focused, nullptr);
        EXPECT_TRUE(Contains(focused->Name, "##terminal")) << "a panel that was just opened takes the keyboard without a click";
    }

    TEST_F(TerminalPanelAssetTest, WithTheMcpServerOffTheShellStillStartsAndThePanelSaysSoAndOffersARestart) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));

        EXPECT_EQ(_model->GetSession().GetState().phase, TerminalSessionPhase::Running);
        EXPECT_TRUE(View().mcpOff);
        EXPECT_NE(Find(kRestart), nullptr) << "the shell has no MCP variables: a restart gives them once the server is on";
    }

    TEST_F(TerminalPanelAssetTest, WithTheMcpServerOffTheLineSendsThePersonToTheMcpPanelWithAButtonThatOpensIt) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        ASSERT_TRUE(View().mcpOff);

        Click(kOpenMcp);

        ASSERT_EQ(_forwarded.size(), 1u);
        EXPECT_EQ(_forwarded[0], kViewMcpCommand);
    }

    TEST_F(TerminalPanelAssetTest, WhenTheProgramExitsTheRestartButtonAppearsAndStartsItAgain) {
        ASSERT_NO_FATAL_FAILURE(Open("exit 3", true));
        ASSERT_TRUE(FramesUntil([&] { return _model->GetSession().GetState().phase == TerminalSessionPhase::Exited; }));
        Settle();

        EXPECT_TRUE(View().canRestart);
        EXPECT_NE(View().statusText.find("code 3"), String::npos) << View().statusText.c_str();
        ASSERT_NE(Find(kRestart), nullptr);
        EXPECT_EQ(_environmentAsked, 1);

        ASSERT_NO_FATAL_FAILURE(Click(kRestart));
        EXPECT_EQ(_environmentAsked, 2) << "a restart asks for a token of its own";
        EXPECT_TRUE(FramesUntil([&] { return _model->GetSession().GetState().phase == TerminalSessionPhase::Exited; }));
        EXPECT_TRUE(FramesUntil([&] { return _revoked.size() == 2; }));
        EXPECT_EQ(_revoked, (Vector<String>{"terminal-1", "terminal-2"}));
    }

    TEST_F(TerminalPanelAssetTest, TheTokenIsRevokedOnceWhenTheProgramEnds) {
        ASSERT_NO_FATAL_FAILURE(Open("exit 3", true));
        ASSERT_TRUE(FramesUntil([&] { return _model->GetSession().GetState().phase == TerminalSessionPhase::Exited; }));
        Settle();

        EXPECT_EQ(_revoked, Vector<String>{"terminal-1"});
    }

    TEST_F(TerminalPanelAssetTest, TheModelsEndRevokesTheTokenOfAProgramStillRunning) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        EXPECT_TRUE(_revoked.empty()) << "a running program keeps its token";

        _handle.Reset();
        _model = {};
        EXPECT_EQ(_revoked, Vector<String>{"terminal-1"});
    }

    TEST_F(TerminalPanelAssetTest, OpeningStartsAShellEvenWhenTheRememberedChoiceIsAnAgent) {
        _settingsFile = TestTempDirectory("terminal_panel_settings");
        WriteFile(_settingsFile, R"({"launcher":"claude"})");
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        RemoveFileIfPresent(_settingsFile);

        ASSERT_EQ(_model->GetTabs().GetCount(), 1U);
        EXPECT_EQ(_model->GetTabs().GetView(0).kind, TerminalLauncherKind::Shell);
    }

    TEST_F(TerminalPanelAssetTest, ClosingARunningTabAsksFirstAndKeepLeavesItAlone) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        ASSERT_TRUE(View().hasTabs);

        EXPECT_TRUE(_model->RunCommand("terminal.closeTab", ""));
        Settle();
        EXPECT_TRUE(View().confirmClose);
        EXPECT_TRUE(Contains(View().confirmText, "still running")) << View().confirmText.c_str();
        ASSERT_NE(Find("Keep"), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click("Keep"));
        EXPECT_FALSE(View().confirmClose);
        EXPECT_EQ(_model->GetTabs().GetCount(), 1u);
        EXPECT_TRUE(_revoked.empty());
    }

    TEST_F(TerminalPanelAssetTest, ConfirmingTheCloseEndsTheProgramRevokesItsTokenAndShowsTheEmptyState) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        EXPECT_FALSE(View().showEmpty);

        EXPECT_TRUE(_model->RunCommand("terminal.closeTab", ""));
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click("Close tab"));

        EXPECT_EQ(_model->GetTabs().GetCount(), 0u);
        EXPECT_FALSE(View().hasTabs);
        EXPECT_EQ(_revoked, Vector<String>{"terminal-1"});
        EXPECT_TRUE(View().showEmpty);
        ASSERT_NE(Find("New tab"), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click("New tab"));
        EXPECT_EQ(_model->GetTabs().GetCount(), 1u);
        EXPECT_FALSE(View().showEmpty);
        EXPECT_EQ(_model->GetSession().GetState().phase, TerminalSessionPhase::Running) << "the new tab's session is the one the screen shows";
    }

    TEST_F(TerminalPanelAssetTest, ATabWhoseProgramHasEndedClosesAtOnce) {
        ASSERT_NO_FATAL_FAILURE(Open("exit 0", true));
        ASSERT_TRUE(FramesUntil([&] { return _model->GetSession().GetState().phase == TerminalSessionPhase::Exited; }));

        EXPECT_TRUE(_model->RunCommand("terminal.closeTab", ""));
        Settle();
        EXPECT_FALSE(View().confirmClose);
        EXPECT_EQ(_model->GetTabs().GetCount(), 0u);
    }

    TEST_F(TerminalPanelAssetTest, RenamingThroughThePopupSetsTheTitleAndAnEmptyNameRestoresTheProgramsOwn) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        const TerminalTabId id = *_model->GetTabs().GetActive();
        const String programName = _model->GetTabs().FindView(id)->title;

        _model->GetTabs().BeginRename(id);
        Settle();
        ASSERT_TRUE(View().renaming);
        EXPECT_EQ(View().renameText, programName) << "the field starts from the tab's title";
        ImGui::GetIO().AddInputCharactersUTF8("Zed");
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click("Rename"));
        EXPECT_FALSE(View().renaming);
        EXPECT_NE(_model->GetTabs().FindView(id)->title.find("Zed"), String::npos) << _model->GetTabs().FindView(id)->title.c_str();

        _model->GetTabs().BeginRename(id);
        Settle();
        ImGuiIO& io = ImGui::GetIO();
        for (int i = 0; i < 16; ++i) {
            for (const ImGuiKey key : kEdits) {
                io.AddKeyEvent(key, true);
                Frame();
                io.AddKeyEvent(key, false);
                Frame();
            }
        }
        EXPECT_TRUE(View().renameText.empty()) << View().renameText.c_str();
        ASSERT_NO_FATAL_FAILURE(Click("Rename"));
        EXPECT_EQ(_model->GetTabs().FindView(id)->title, programName);
    }

    TEST_F(TerminalPanelAssetTest, CancellingTheRenameLeavesTheTitleAndRestartActsOnTheActiveTab) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        const TerminalTabId first = *_model->GetTabs().GetActive();
        const String title = _model->GetTabs().FindView(first)->title;
        _model->GetTabs().BeginRename(first);
        Settle();
        ImGui::GetIO().AddInputCharactersUTF8("Q");
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click("Cancel"));
        EXPECT_FALSE(View().renaming);
        EXPECT_EQ(_model->GetTabs().FindView(first)->title, title);

        EXPECT_TRUE(_model->RunCommand("terminal.newTab", ""));
        Settle();
        ASSERT_EQ(_model->GetTabs().GetCount(), 2u);
        ASSERT_NE(_model->GetTabs().GetActive(), first);
        EXPECT_TRUE(_model->RunCommand("terminal.restart", ""));
        EXPECT_EQ(_revoked, Vector<String>{"terminal-2"}) << "the active tab's token goes, the other tab keeps its own";
        EXPECT_EQ(_environmentAsked, 3);
    }

    TEST_F(TerminalPanelAssetTest, ATabWithAClientShowsItsNameAndTheTwoButtons) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        EXPECT_TRUE(View().hasClient);
        EXPECT_EQ(View().clientText, "terminal-1");
        EXPECT_NE(Find("Show calls"), nullptr);
        EXPECT_NE(Find("Revert"), nullptr);
    }

    TEST_F(TerminalPanelAssetTest, ShowCallsOpensTheConsoleAndSendsTheTabsClientName) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        FakePanel console;
        EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kConsole, console);
        Recorder recorder;

        ASSERT_NO_FATAL_FAILURE(Click("Show calls"));

        EXPECT_TRUE(console.isOpen);
        ASSERT_EQ(recorder.commands.size(), 1u);
        EXPECT_EQ(recorder.commands[0], "console.showClient");
        EXPECT_EQ(recorder.arguments[0], "terminal-1");
    }

    TEST_F(TerminalPanelAssetTest, ATabWithMcpOffHasNoButtonsAndShowCallsSaysWhy) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", false));
        FakePanel console;
        EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kConsole, console);
        Recorder recorder;

        EXPECT_FALSE(View().hasClient);
        EXPECT_EQ(Find("Show calls"), nullptr);
        EXPECT_EQ(Find("Revert"), nullptr);

        EXPECT_TRUE(_model->RunCommand("terminal.showCalls", ""));
        EXPECT_FALSE(console.isOpen);
        EXPECT_TRUE(recorder.commands.empty());
        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "no MCP client")) << recorder.toasts[0].c_str();
    }

    TEST_F(TerminalPanelAssetTest, RevertTakesBackTheClientsStepsAndLeavesThemInRedo) {
        AgentChatTestScene scene;
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        EXPECT_FALSE(View().canRevert) << "nothing was done yet";

        ASSERT_NO_FATAL_FAILURE(scene.AddStep("A", "terminal-1"));
        ASSERT_NO_FATAL_FAILURE(scene.AddStep("B", "terminal-1"));
        Settle();
        EXPECT_TRUE(View().canRevert);

        Recorder recorder;
        ASSERT_NO_FATAL_FAILURE(Click("Revert"));

        EXPECT_EQ(AgentChatTestScene::History().GetSteps().GetPosition(), 0u);
        EXPECT_EQ(AgentChatTestScene::History().GetSteps().GetStepCount(), 2u) << "the steps stay in redo";
        EXPECT_EQ(scene.Find("A"), nullptr);
        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "Reverted what terminal-1 did: 2 step")) << recorder.toasts[0].c_str();
        EXPECT_FALSE(View().canRevert);

        EXPECT_EQ(AgentChatTestScene::History().Redo(scene.GetScene()), EditResult::Applied);
        Settle();
        EXPECT_TRUE(View().canRevert) << "a redone step is the newest applied one again";
    }

    TEST_F(TerminalPanelAssetTest, RevertDoesNothingWhileAPersonsStepIsOnTop) {
        AgentChatTestScene scene;
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        ASSERT_NO_FATAL_FAILURE(scene.AddStep("A", "terminal-1"));
        ASSERT_NO_FATAL_FAILURE(scene.AddStep("Mine", "editor"));
        Settle();
        EXPECT_FALSE(View().canRevert);

        Recorder recorder;
        ASSERT_NO_FATAL_FAILURE(Click("Revert"));
        EXPECT_EQ(AgentChatTestScene::History().GetSteps().GetPosition(), 2u);
        EXPECT_TRUE(recorder.toasts.empty()) << "a disabled button runs no command";

        EXPECT_TRUE(_model->RunCommand("terminal.revertTab", ""));
        EXPECT_EQ(AgentChatTestScene::History().GetSteps().GetPosition(), 2u);
        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "Nothing to revert now")) << recorder.toasts[0].c_str();
    }

    TEST_F(TerminalPanelAssetTest, SendPastesIntoTheActiveTabOnlyClearsTheFieldAndGivesTheScreenTheFocus) {
        ASSERT_NO_FATAL_FAILURE(Open(kEchoProgram, true));
        const TerminalTabId first = *_model->GetTabs().GetActive();
        ASSERT_TRUE(_model->RunCommand("terminal.newTab", ""));
        Settle();
        const TerminalTabId second = *_model->GetTabs().GetActive();
        ASSERT_NE(first, second);
        TerminalSession* const firstSession = _model->GetTabs().GetSession(first);
        TerminalSession* const secondSession = _model->GetTabs().GetSession(second);
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(*secondSession, "ready"); }));

        SetCompose("hello tab\n");
        EXPECT_TRUE(View().canSend);
        ImGui::SetWindowFocus(nullptr);
        Settle();
        EXPECT_TRUE(_model->RunCommand("terminal.send", ""));
        Settle();

        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(*secondSession, "hello tab"); })) << ScreenText(secondSession->GetView()).c_str();
        EXPECT_FALSE(ScreenHas(*firstSession, "hello")) << "the other tab gets nothing";
        EXPECT_TRUE(View().composeText.empty());
        EXPECT_FALSE(View().canSend);
        const ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
        ASSERT_NE(focused, nullptr);
        EXPECT_TRUE(Contains(focused->Name, "##terminal"));
    }

    TEST_F(TerminalPanelAssetTest, AProgramThatAskedForBracketedPasteGetsTheBracketsAndOneThatDidNotGetsNone) {
        ASSERT_NO_FATAL_FAILURE(Open("stty -echo -icanon; printf '\\033[?2004h'; echo ready; exec cat -v", true));
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(_model->GetSession(), "ready"); }));
        SetCompose("one");
        EXPECT_TRUE(_model->RunCommand("terminal.send", ""));
        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(_model->GetSession(), "^[[200~one^[[201~"); })) << ScreenText(_model->GetSession().GetView()).c_str();
    }

    TEST_F(TerminalPanelAssetTest, AProgramThatDidNotAskGetsThePlainTextAndATrailingLineBreakIsNotSent) {
        ASSERT_NO_FATAL_FAILURE(Open("stty -echo -icanon; echo ready; dd bs=1 count=4 2>/dev/null | od -An -c; echo finished", true));
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(_model->GetSession(), "ready"); }));

        SetCompose("one\n");
        EXPECT_TRUE(_model->RunCommand("terminal.send", ""));
        SetCompose("X");
        EXPECT_TRUE(_model->RunCommand("terminal.send", ""));

        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(_model->GetSession(), "finished"); })) << ScreenText(_model->GetSession().GetView()).c_str();
        const String screen = ScreenText(_model->GetSession().GetView());
        EXPECT_TRUE(Contains(screen, "o n e X")) << "the line break after `one` was cut: " << screen.c_str();
        EXPECT_FALSE(Contains(screen, "200~"));
    }

    TEST_F(TerminalPanelAssetTest, BlankTextAndAnEndedProgramSendNothing) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        SetCompose(" \t\n ");
        EXPECT_FALSE(View().canSend);
        Recorder recorder;
        EXPECT_TRUE(_model->RunCommand("terminal.send", ""));
        EXPECT_EQ(View().composeText, " \t\n ") << "nothing was sent, so nothing was cleared";
        EXPECT_TRUE(recorder.toasts.empty());

        ASSERT_NO_FATAL_FAILURE(SetCompose("later"));
        EXPECT_TRUE(View().canSend);
        _model->SetProgram(Script("exit 0"));
        ASSERT_TRUE(_model->RunCommand("terminal.restart", ""));
        ASSERT_TRUE(FramesUntil([&] { return View().exited; }));
        EXPECT_EQ(View().composeText, "later") << "the text stays with the panel";
        EXPECT_FALSE(View().canSend);
        EXPECT_TRUE(_model->RunCommand("terminal.send", ""));
        EXPECT_EQ(View().composeText, "later");
    }

    TEST_F(TerminalPanelAssetTest, TheInsertsAppendTheNodeAndTheAssetAfterOneSpace) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        SelectNode("Root/Ball");
        AssetSelectedEvent::Emit("config/Thing.xml"_intern);
        SetCompose("look at");

        EXPECT_TRUE(_model->RunCommand("terminal.insertNode", ""));
        EXPECT_EQ(View().composeText, "look at Root/Ball");
        EXPECT_TRUE(_model->RunCommand("terminal.insertAsset", ""));
        EXPECT_EQ(View().composeText, "look at Root/Ball config/Thing.xml");
        EXPECT_TRUE(View().canSend);
    }

    TEST_F(TerminalPanelAssetTest, NothingSelectedIsAWarningAndTheFieldStaysAsItWas) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        SetCompose("keep");
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.insertNode", ""));
        EXPECT_TRUE(_model->RunCommand("terminal.insertAsset", ""));
        SelectNode("");
        EXPECT_TRUE(_model->RunCommand("terminal.insertNode", ""));

        EXPECT_EQ(View().composeText, "keep");
        ASSERT_EQ(recorder.toasts.size(), 3u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "No node selected")) << recorder.toasts[0].c_str();
        EXPECT_TRUE(Contains(recorder.toasts[1], "No asset selected")) << recorder.toasts[1].c_str();
        EXPECT_TRUE(Contains(recorder.toasts[2], "No node selected")) << "a node with no path is none";
    }

    TEST_F(TerminalPanelAssetTest, TheContextHasTheNodeAndTheAssetAndNoLog) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        SelectNode("Root/Ball");
        AssetSelectedEvent::Emit("config/Thing.xml"_intern);
        LOG_WARNING("A line the context must not carry");
        SetCompose("see:");

        EXPECT_TRUE(_model->RunCommand("terminal.insertContext", ""));

        const String& text = View().composeText;
        EXPECT_TRUE(Contains(text, "see: {")) << text.c_str();
        EXPECT_TRUE(Contains(text, "\"node\":\"Root/Ball\"")) << text.c_str();
        EXPECT_TRUE(Contains(text, "\"asset\":\"config/Thing.xml\"")) << text.c_str();
        EXPECT_FALSE(Contains(text, "\"log\"")) << text.c_str();
        EXPECT_LE(text.size(), kTerminalComposeMaxBytes);
    }

    TEST_F(TerminalPanelAssetTest, AnInsertThatWouldPassTheCapIsAWarningAndChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        SelectNode("Root/Ball");
        const String full(kTerminalComposeMaxBytes - 5, 'a');
        SetCompose(full);
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.insertNode", ""));
        EXPECT_TRUE(_model->RunCommand("terminal.insertContext", ""));

        EXPECT_EQ(View().composeText, full);
        ASSERT_EQ(recorder.toasts.size(), 2u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "2047")) << recorder.toasts[0].c_str();
    }

    TEST_F(TerminalPanelAssetTest, TheComposeFieldsCapIsTheSharedInputBufferAndTheBlockIsAsHighAsTheSlotReserves) {
        EXPECT_EQ(PanelInterpreter::kInputBufferSize - 1, kTerminalComposeMaxBytes);
        const PanelChild* compose = nullptr;
        for (const IntrusivePtr<PanelElement>& element : _asset->elements) {
            if (element->id == "compose") {
                compose = element->Cast<PanelChild>();
            }
        }
        ASSERT_NE(compose, nullptr);
        EXPECT_EQ(compose->height, kTerminalComposeHeightEm);
    }

    TEST_F(TerminalPanelAssetTest, TheComposeBlockIsUnderTheScreenAndInsideTheWindow) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));

        const ImGuiItemRecord* send = Find("Send");
        ASSERT_NE(send, nullptr);
        const ImGuiWindow* screen = nullptr;
        const ImGuiWindow* compose = nullptr;
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            if (window->ParentWindow != nullptr && Contains(window->Name, "##terminal")) {
                screen = window;
            }
            if (window->ParentWindow != nullptr && Contains(window->Name, "##compose") && !Contains(window->Name, "##composeText")) {
                compose = window;
            }
        }
        ASSERT_NE(screen, nullptr);
        ASSERT_NE(compose, nullptr);
        EXPECT_LE(send->maxY, compose->Pos.y + compose->Size.y);
        EXPECT_FALSE(compose->ScrollbarY) << "the block is high enough for the field and the buttons";
        EXPECT_LE(screen->Pos.y + screen->Size.y, send->minY);
        EXPECT_LE(send->maxY, kWindowSize.y);
        EXPECT_LE(send->maxX, kWindowSize.x);
        EXPECT_NE(Find("Node path"), nullptr);
        EXPECT_NE(Find("Asset path"), nullptr);
        EXPECT_NE(Find("Editor context"), nullptr);
    }

    TEST_F(TerminalPanelAssetTest, ClickingSendPastesTheFieldIntoTheProgramAndClearsIt) {
        ASSERT_NO_FATAL_FAILURE(Open(kEchoProgram, true));
        TerminalSession* const session = _model->GetTabs().GetSession(*_model->GetTabs().GetActive());
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(*session, "ready"); }));
        SetCompose("typed in the field");
        ASSERT_TRUE(View().canSend);

        ASSERT_NO_FATAL_FAILURE(Click("Send"));

        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(*session, "typed in the field"); })) << ScreenText(session->GetView()).c_str();
        EXPECT_TRUE(View().composeText.empty());
    }

    TEST_F(TerminalPanelAssetTest, ClickingAnInsertButtonPutsTheSelectionIntoTheField) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        SelectNode("Root/Ball");

        ASSERT_NO_FATAL_FAILURE(Click("Node path"));

        EXPECT_EQ(View().composeText, "Root/Ball");
    }

    TEST_F(TerminalPanelAssetTest, TheComposeRowHasAnIconButtonThatFilesATodoEntry) {
        const PanelElement* element = FindElement(_asset->elements, "fileTodo");
        ASSERT_NE(element, nullptr);
        const PanelButton* button = element->Cast<PanelButton>();
        ASSERT_NE(button, nullptr);
        EXPECT_EQ(button->command, "terminal.fileTodo");
        EXPECT_TRUE(button->text.empty()) << "icon only: the row must fit the narrow column of the Agents workspace";
        EXPECT_FALSE(button->icon.empty());
        EXPECT_TRUE(IsKnownCommand(button->command));
    }

    TEST_F(TerminalPanelAssetTest, FilingATodoEntryEmitsTheTabsTitleAndProgramAndNothingElse) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        FakePanel todo;
        const EditorPanelHandle registered = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kTodo, todo);
        const TerminalTabView tab = _model->GetTabs().GetView(0);
        ASSERT_FALSE(tab.clientName.empty());
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.fileTodo", ""));

        ASSERT_EQ(recorder.newEntries.size(), 1u);
        EXPECT_EQ(recorder.newEntries[0], Format("{}|Shell", tab.title));
        EXPECT_FALSE(Contains(recorder.newEntries[0], tab.clientName)) << "the client name sits next to the token";
        EXPECT_FALSE(Contains(recorder.newEntries[0], kToken));
        EXPECT_TRUE(recorder.toasts.empty());
    }

    TEST_F(TerminalPanelAssetTest, FilingWithNoTabOrNoTodoPanelIsAWarningAndEmitsNothing) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        Recorder recorder;

        EXPECT_TRUE(_model->RunCommand("terminal.fileTodo", ""));
        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "no Todo panel")) << recorder.toasts[0].c_str();

        FakePanel todo;
        const EditorPanelHandle registered = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kTodo, todo);
        _model->GetTabs().Close(*_model->GetTabs().GetActive());
        Settle();
        EXPECT_TRUE(_model->RunCommand("terminal.fileTodo", ""));
        ASSERT_EQ(recorder.toasts.size(), 2u);
        EXPECT_TRUE(Contains(recorder.toasts[1], "No tab")) << recorder.toasts[1].c_str();
        EXPECT_TRUE(recorder.newEntries.empty());
    }

    TEST_F(TerminalPanelAssetTest, AStartAgentRequestAddsAnActiveTabPutsTheIdInTheFieldOpensThePanelAndSendsNothing) {
        ASSERT_NO_FATAL_FAILURE(Open("stty -echo -icanon; echo ready; exec cat -v", true));
        FakePanel terminal;
        const EditorPanelHandle registered = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kTerminal, terminal);
        const TerminalTabId first = *_model->GetTabs().GetActive();

        TodoStartAgentRequestEvent::Emit(String("fix-the-board"));
        Settle();

        ASSERT_EQ(_model->GetTabs().GetCount(), 2u);
        const TerminalTabId added = *_model->GetTabs().GetActive();
        EXPECT_NE(added, first);
        EXPECT_TRUE(terminal.isOpen);
        EXPECT_EQ(View().composeText, "fix-the-board");
        EXPECT_TRUE(View().canSend);
        TerminalSession* const session = _model->GetTabs().GetSession(added);
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(*session, "ready"); }));
        Settle();
        EXPECT_FALSE(ScreenHas(*session, "fix-the-board")) << "nothing is pasted: cat would show it";
    }

    TEST_F(TerminalPanelAssetTest, AStartAgentRequestKeepsWhatThePersonTypedAndAnswersAClosedPanelWithoutAnExtraShell) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        FakePanel terminal;
        const EditorPanelHandle registered = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kTerminal, terminal);
        SetCompose("look at");
        TodoStartAgentRequestEvent::Emit(String("a-one"));
        EXPECT_EQ(View().composeText, "look at a-one");

        _model->GetTabs().Close(*_model->GetTabs().GetActive());
        _model->GetTabs().Close(*_model->GetTabs().GetActive());
        _model->OnOpenChanged(false);
        Settle();
        ASSERT_EQ(_model->GetTabs().GetCount(), 0u);
        terminal.isOpen = false;
        SetCompose("");
        TodoStartAgentRequestEvent::Emit(String("b-two"));
        ASSERT_TRUE(terminal.isOpen);
        _model->OnOpenChanged(true);

        EXPECT_TRUE(terminal.isOpen);
        EXPECT_EQ(_model->GetTabs().GetCount(), 1u) << "the panel that opens finds the tab and starts no Shell";
        EXPECT_EQ(View().composeText, "b-two");
    }

    TEST_F(TerminalPanelAssetTest, AStartAgentRequestThatCannotBeAnsweredIsAWarningAndChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(Open("exec cat", true));
        SetCompose("typed");
        Recorder recorder;

        TodoStartAgentRequestEvent::Emit(String("a-one"));
        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "no Terminal panel")) << recorder.toasts[0].c_str();

        FakePanel terminal;
        const EditorPanelHandle registered = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kTerminal, terminal);
        TodoStartAgentRequestEvent::Emit(String());
        ASSERT_EQ(recorder.toasts.size(), 2u);

        _model->GetTabs().SetLauncherChoice(TerminalLauncherKind::Claude);
        _model->GetTabs().SetProgramFinder([](StringView) -> Optional<String> { return std::nullopt; });
        TodoStartAgentRequestEvent::Emit(String("a-one"));
        ASSERT_EQ(recorder.toasts.size(), 3u) << "a launcher whose program is missing";

        _model->GetTabs().SetLauncherChoice(TerminalLauncherKind::Shell);
        while (_model->GetTabs().GetCount() < kMaxTerminalTabs) {
            ASSERT_TRUE(_model->GetTabs().Add(TerminalLauncherKind::Shell));
        }
        TodoStartAgentRequestEvent::Emit(String("a-one"));
        ASSERT_EQ(recorder.toasts.size(), 4u);
        EXPECT_TRUE(Contains(recorder.toasts[3], "At most")) << recorder.toasts[3].c_str();

        EXPECT_EQ(_model->GetTabs().GetCount(), kMaxTerminalTabs);
        EXPECT_FALSE(terminal.isOpen);
        EXPECT_EQ(View().composeText, "typed");
    }

}  // namespace BECore::Tests

#endif
