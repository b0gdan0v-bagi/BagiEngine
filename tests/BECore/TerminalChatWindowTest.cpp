// The chat windows of `TerminalChatsWidget` in an ImGui context with no backend: what two windows do beside each other, the gate, the close, the restore.

#include <BECore/Config/ConfigManager.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestShell.h>
#include <Common/Wait.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/Terminal/TerminalChatEvents.h>
#include <Widgets/Terminal/TerminalChatsHost.h>
#include <Widgets/Terminal/TerminalChatsWidget.h>
#include <Widgets/Terminal/TerminalSettings.h>
#include <Widgets/Todo/TodoEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{720.0f, 360.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr uint32_t kShortGraceMs = 300;
        constexpr StringView kUrl = "http://127.0.0.1:1234/mcp";
        constexpr StringView kToken = "secret-token";
        constexpr StringView kAssetConfig = "TerminalChatPanel";
        constexpr StringView kEchoProgram = "stty -echo -icanon; echo ready; exec cat -v";

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        StringView ShownLabel(StringView label) {
            const size_t id = label.find("##");
            return id == StringView::npos ? label : label.substr(0, id);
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

        class Recorder : public SubscriptionHolder {
        public:
            Recorder() {
                Subscribe<EditorToastEvent, &Recorder::OnToast>(this);
                Subscribe<ApplicationEvents::StartMcpServerRequestEvent, &Recorder::OnStartRequest>(this);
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

            Vector<String> toasts;
            int startRequests = 0;
            /// Set to true when a start request comes: the server that listens from then on
            bool* answer = nullptr;
        };

    }  // namespace

    class TerminalChatWindowTest : public ::testing::Test {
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
            SetActiveEditorLayout(EditorLayoutKind::Desktop);
            _folder = MakeUnique<TestTempFolder>("chat_windows");
            _file = Path(_folder->PathOf(kTerminalSettingsFile.data()));
            if (TestShell().empty()) {
                GTEST_SKIP() << "no POSIX shell for the scripts";
            }
        }

        void TearDown() override {
            _widget = {};
            // Each case stands for a new process, and the seams of the chats point into this fixture
            TerminalChatsHost::DestroyInstance();
            _index.Disarm();
            SetActiveEditorLayout(EditorLayoutKind::Desktop);
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
        }

        /// The widget over a fake program in place of the shell and a server the test switches on and off; the settings file is the test's own
        void Start(StringView script, bool listening) {
            _listening = listening;
            MakeWidget();
            TerminalChats& chats = _widget->GetChats();
            chats.SetProgram(TestShellArguments(script));
            chats.SetWorkingDirectory(_folder->PathOf("."));
            chats.SetKillGraceMs(kShortGraceMs);
            chats.SetProgramFinder([](StringView program) -> Optional<String> { return String(program); });
            chats.SetEnvironmentSource([this]() -> Optional<McpTerminalEnvironment> {
                ++_issued;
                return McpTerminalEnvironment{String(kUrl), String(kToken), Format("terminal-{}", _issued), 1};
            });
            chats.SetServerState([this] { return McpServerState{_listening, 1}; });
            chats.SetRevokeSink([this](StringView name) { _revoked.emplace_back(name); });
            ASSERT_NO_FATAL_FAILURE(InitializeWidget());
        }

        /// What a switch of the run mode does after it destroyed the widgets: the chats and their seams are the host's and stay
        void Return() {
            MakeWidget();
            ASSERT_NO_FATAL_FAILURE(InitializeWidget());
        }

        void MakeWidget() {
            _widget = New<TerminalChatsWidget>();
            _widget->SetSettingsFile(_file);
        }

        void InitializeWidget() {
            const UniquePtr<IDeserializer> deserializer = CoreManager::GetConfigManager().CreateDeserializer(kAssetConfig);
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            ASSERT_TRUE(_widget->IsActive());
            Settle();
        }

        TerminalChatModel& Model(TerminalChatId id) {
            TerminalChatWindow* const window = _widget->FindWindow(id);
            return Require(window != nullptr ? &window->GetModel() : nullptr);
        }

        ImGuiID DockOf(TerminalChatId id) {
            TerminalChatWindow* const window = _widget->FindWindow(id);
            EXPECT_NE(window, nullptr);
            return window != nullptr ? window->GetDockId() : 0;
        }

        String WindowName(TerminalChatId id) {
            TerminalChatWindow* const window = _widget->FindWindow(id);
            EXPECT_NE(window, nullptr);
            return window != nullptr ? window->GetWindowName() : String();
        }

        const TerminalChatView& Chat(TerminalChatId id) {
            return Require(_widget->GetChats().Find(id));
        }

        static bool ScreenHas(TerminalChatId id, StringView part) {
            TerminalSession* const session = HostChats().GetSession(id);
            return session != nullptr && Contains(ScreenText(session->GetView()), part);
        }

        /// Puts the windows one under the other so that no window covers a button of another
        void Stack() {
            float top = 0.0f;
            for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
                if (Contains(window->Name, "###chat")) {
                    ImGui::SetWindowPos(window->Name, ImVec2(0.0f, top));
                    ImGui::SetWindowSize(window->Name, kWindowSize);
                    top += kWindowSize.y + 4.0f;
                }
            }
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Render();
        }

        /// Frames with no widget, as in the Play mode: the application's frame event and nothing else
        bool EventsUntil(FunctionRef<bool()> done) {
            return WaitUntil([&] {
                RenderEvents::NewFrameEvent::Emit();
                return done();
            });
        }

        static TerminalChats& HostChats() {
            return TerminalChatsHost::GetInstance().GetChats();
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

        /// The drawn button whose text ends with @p text, in a window whose name holds @p windowPart (a modal popup's name is its own: pass "")
        const ImGuiItemRecord* FindButton(StringView windowPart, StringView text) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label != item.window && Contains(item.window, windowPart) && ShownLabel(item.label).ends_with(text)) {
                    return &item;
                }
            }
            return nullptr;
        }

        void ClickButton(StringView windowPart, StringView text) {
            const ImGuiItemRecord* item = FindButton(windowPart, text);
            ASSERT_NE(item, nullptr) << String(text).c_str();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        /// The drawn icon-only button whose label ends with @p idPart (`##<id>` of the asset), in a window whose name holds @p windowPart
        void ClickIcon(StringView windowPart, StringView idPart) {
            const ImGuiItemRecord* item = nullptr;
            for (const ImGuiItemRecord& candidate : _index.Items()) {
                if (candidate.visible && candidate.label != candidate.window && Contains(candidate.window, windowPart) && StringView(candidate.label).ends_with(idPart)) {
                    item = &candidate;
                    break;
                }
            }
            ASSERT_NE(item, nullptr) << String(idPart).c_str();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
            Settle();
        }

        TerminalChatId AddByEvent(TerminalLauncherKind kind) {
            const size_t before = _widget->GetChats().GetCount();
            TerminalChatRequestEvent::Emit(kind);
            EXPECT_EQ(_widget->GetChats().GetCount(), before + 1);
            return _widget->GetChats().GetView(_widget->GetChats().GetCount() - 1).id;
        }

        Vector<String> _revoked;
        int _issued = 0;
        bool _listening = true;
        UniquePtr<TestTempFolder> _folder;
        Path _file;
        IntrusivePtr<TerminalChatsWidget> _widget;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
    };

    TEST_F(TerminalChatWindowTest, AClickInOneWindowPastesIntoItsOwnProgramOnly) {
        ASSERT_NO_FATAL_FAILURE(Start(kEchoProgram, true));
        const TerminalChatId first = AddByEvent(TerminalLauncherKind::Shell);
        const TerminalChatId second = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        Stack();
        Settle();
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(first, "ready") && ScreenHas(second, "ready"); }));
        EXPECT_EQ(Chat(first).title, "Shell 1");
        EXPECT_EQ(Chat(second).title, "Shell 2");
        AssetSelectedEvent::Emit("assets/ball.png"_intern);
        Settle();

        ASSERT_NO_FATAL_FAILURE(ClickIcon("###chat1", "##insertAsset"));

        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(first, "assets/ball.png"); })) << ScreenText(Require(_widget->GetChats().GetSession(first)).GetView()).c_str();
        EXPECT_FALSE(ScreenHas(second, "assets/ball.png")) << "a window's button reaches its own program only";
    }

    TEST_F(TerminalChatWindowTest, StartMcpAndBeginAsksTheServerAndThenStartsTheProgram) {
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", false));
        Recorder recorder;
        recorder.answer = &_listening;
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        Settle();

        EXPECT_EQ(Chat(id).phase, TerminalSessionPhase::NotStarted) << "a chat never starts without the MCP";
        EXPECT_EQ(_issued, 0);
        ASSERT_NO_FATAL_FAILURE(ClickButton("###chat1", "Start MCP and begin"));

        EXPECT_EQ(recorder.startRequests, 1);
        EXPECT_EQ(Chat(id).phase, TerminalSessionPhase::Running);
        EXPECT_EQ(_issued, 1);
    }

    TEST_F(TerminalChatWindowTest, ANewWindowBeginsAtOnceWhenTheServerListensAndNeverAsksItToStart) {
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        Recorder recorder;
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        Settle();

        EXPECT_EQ(Chat(id).phase, TerminalSessionPhase::Running);
        EXPECT_EQ(recorder.startRequests, 0);
    }

    TEST_F(TerminalChatWindowTest, ClosingARunningChatAsksFirstAndTheNextUpdateErasesTheWindowAndRevokesTheTokenOnce) {
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        ASSERT_EQ(Chat(id).phase, TerminalSessionPhase::Running);

        Model(id).RequestClose();
        Settle();
        EXPECT_EQ(_widget->GetChats().GetPendingClose(), id) << "a running program is asked about, not closed";
        ASSERT_NO_FATAL_FAILURE(ClickButton("", "Close chat"));

        EXPECT_EQ(_widget->GetChats().GetCount(), 0u);
        EXPECT_EQ(_revoked, Vector<String>{"terminal-1"});
        Settle();
        EXPECT_EQ(_widget->GetWindowCount(), 0u);
        EXPECT_EQ(_widget->FindWindow(id), nullptr);
    }

    TEST_F(TerminalChatWindowTest, AWindowOfAnEndedProgramSaysSoInItsTitleAndKeepsItsId) {
        ASSERT_NO_FATAL_FAILURE(Start("exit 0", true));
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        const String before = WindowName(id);
        ASSERT_TRUE(FramesUntil([&] { return Chat(id).phase == TerminalSessionPhase::Exited; }));
        Settle();

        const String after = WindowName(id);
        EXPECT_NE(before, after);
        EXPECT_TRUE(Contains(after, "(ended)")) << after.c_str();
        EXPECT_TRUE(StringView(after).ends_with("###chat1")) << "the id after ### is the chat's for good, so the dock layout finds the window again";
    }

    TEST_F(TerminalChatWindowTest, ARestoredListComesBackNotBegunAndStartsNothing) {
        TerminalSettings saved;
        saved.chats = {{3, TerminalLauncherKind::Shell, "Shell 3"}, {5, TerminalLauncherKind::Shell, "Shell 5"}};
        saved.nextChatId = 6;
        ASSERT_TRUE(WriteTerminalSettings(_file, saved));

        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        Settle();

        EXPECT_EQ(_widget->GetWindowCount(), 2u);
        EXPECT_EQ(Chat(3).phase, TerminalSessionPhase::NotStarted);
        EXPECT_EQ(Chat(5).phase, TerminalSessionPhase::NotStarted);
        EXPECT_EQ(_issued, 0) << "the server listens, and still a restored window starts no program unasked";
        Stack();
        Settle();
        EXPECT_NE(FindButton("###chat3", "Begin"), nullptr);

        ASSERT_NO_FATAL_FAILURE(ClickButton("###chat3", "Begin"));
        EXPECT_EQ(Chat(3).phase, TerminalSessionPhase::Running);
        EXPECT_EQ(Chat(5).phase, TerminalSessionPhase::NotStarted);
    }

    TEST_F(TerminalChatWindowTest, EveryWindowIsRegisteredForTheChatWorkspaceUnderItsIdForAsLongAsItLives) {
        TerminalSettings saved;
        saved.chats = {{3, TerminalLauncherKind::Shell, "Shell 3"}};
        saved.nextChatId = 4;
        ASSERT_TRUE(WriteTerminalSettings(_file, saved));
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        Settle();
        const Vector<String> restored{"###chat3"};
        const auto Ids = [] {
            const Span<const String> ids = EditorChatWindows::GetInstance().GetIds();
            return Vector<String>(ids.begin(), ids.end());
        };
        EXPECT_EQ(Ids(), restored) << "a restored window too";

        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        EXPECT_EQ(Ids(), (Vector<String>{"###chat3", Format("###chat{}", id)}));

        Model(id).RequestClose();
        Settle();
        ASSERT_EQ(_widget->FindWindow(id), nullptr);
        EXPECT_EQ(Ids(), restored);
    }

    TEST_F(TerminalChatWindowTest, AnotherRunningEditorsChatsGetNoWindowAndStayInTheFile) {
        TerminalChatStore other;
        static_cast<void>(other.Open(_file));
        ASSERT_TRUE(other.Write(TerminalChatsSnapshot{{{3, TerminalLauncherKind::Shell, "Shell 3"}}, 4}, std::nullopt));

        ASSERT_NO_FATAL_FAILURE(Start("exec cat", false));
        EXPECT_EQ(_widget->GetWindowCount(), 0u);
        AddByEvent(TerminalLauncherKind::Shell);

        EXPECT_EQ(LoadTerminalSettings(_file).chats.size(), 2u);
    }

    TEST_F(TerminalChatWindowTest, TheSettingsAreWrittenOnAddAndCloseAndNotByTheDestructor) {
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", false));
        const TerminalChatId first = AddByEvent(TerminalLauncherKind::Claude);
        EXPECT_EQ(LoadTerminalSettings(_file).chats.size(), 1u);
        EXPECT_EQ(LoadTerminalSettings(_file).launcher, TerminalLauncherKind::Claude) << "the pick is remembered";

        AddByEvent(TerminalLauncherKind::Shell);
        EXPECT_EQ(LoadTerminalSettings(_file).chats.size(), 2u);
        Model(first).RequestClose();
        Settle();
        const TerminalSettings afterClose = LoadTerminalSettings(_file);
        ASSERT_EQ(afterClose.chats.size(), 1u);
        EXPECT_EQ(afterClose.chats[0].title, "Shell 1");

        _widget = {};
        EXPECT_EQ(LoadTerminalSettings(_file).chats.size(), 1u) << "a mode switch destroys the widget, and the list stays as it was";
    }

    TEST_F(TerminalChatWindowTest, ARunningChatLivesThroughAModeSwitchAndIsDrainedMeanwhile) {
        ASSERT_NO_FATAL_FAILURE(Start(kEchoProgram, true));
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(id, "ready"); }));
        Require(HostChats().GetSession(id)).Paste("before-the-switch");
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(id, "before-the-switch"); }));
        const String clientName = Chat(id).clientName;

        _widget = {};
        Require(HostChats().GetSession(id)).Paste("during-play");
        EXPECT_TRUE(EventsUntil([&] { return ScreenHas(id, "during-play"); })) << "nobody else drains the program";

        ASSERT_NO_FATAL_FAILURE(Return());
        Settle();

        ASSERT_EQ(_widget->GetWindowCount(), 1u);
        ASSERT_NE(_widget->FindWindow(id), nullptr);
        EXPECT_EQ(Chat(id).phase, TerminalSessionPhase::Running);
        EXPECT_EQ(Chat(id).clientName, clientName);
        EXPECT_EQ(_issued, 1) << "a returned window begins nothing";
        EXPECT_EQ(_revoked, Vector<String>{});
        EXPECT_TRUE(ScreenHas(id, "before-the-switch"));
        Require(HostChats().GetSession(id)).Paste("after-the-switch");
        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(id, "after-the-switch"); }));
    }

    TEST_F(TerminalChatWindowTest, AProgramThatEndsWhileNoWidgetExistsHasItsTokenRevoked) {
        // Ends at the first byte it is given, so it cannot end before the widget is gone
        ASSERT_NO_FATAL_FAILURE(Start("stty -echo -icanon; echo ready; head -c 1", true));
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(id, "ready"); }));

        _widget = {};
        Require(HostChats().GetSession(id)).Paste("x");

        EXPECT_TRUE(EventsUntil([&] { return !_revoked.empty(); }));
        EXPECT_EQ(_revoked, Vector<String>{"terminal-1"});
    }

    TEST_F(TerminalChatWindowTest, TheEndOfTheHostRevokesTheTokenOfARunningChatOnce) {
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        ASSERT_EQ(Chat(id).phase, TerminalSessionPhase::Running);

        _widget = {};
        EXPECT_EQ(_revoked, Vector<String>{}) << "the widget's end is not the chats' end";
        TerminalChatsHost::DestroyInstance();

        EXPECT_EQ(_revoked, Vector<String>{"terminal-1"});
    }

    TEST_F(TerminalChatWindowTest, TheTodoCardsStartAgentOpensAWindowOfTheRememberedKindAndTheIdReachesItsProgramWithNoEnter) {
        ASSERT_NO_FATAL_FAILURE(Start(kEchoProgram, true));
        AddByEvent(TerminalLauncherKind::Claude);
        Settle();

        TodoStartAgentRequestEvent::Emit(String("fix-the-board"));
        Settle();

        ASSERT_EQ(_widget->GetChats().GetCount(), 2u);
        const TerminalChatId id = _widget->GetChats().GetView(1).id;
        EXPECT_EQ(Chat(id).kind, TerminalLauncherKind::Claude);
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(id, "fix-the-board"); }));
        EXPECT_TRUE(ScreenHas(id, "ready"));
    }

    TEST_F(TerminalChatWindowTest, TheInsertButtonsAndTheStartAgentPasteSendNoLineBreakOfAName) {
        ProbeSceneEditorHost host;
        const SceneEditorHostHandle registered = SceneEditorHostRegistry::GetInstance().Register(host);
        host.SelectOne("node");
        host.selection.count = 1;
        host.selection.nodes.emplace_back().path = "/one\ntwo\rthree";
        // `-icrnl`: a CR that arrives is shown as `^M` and not turned into a new line
        ASSERT_NO_FATAL_FAILURE(Start("stty -echo -icanon -icrnl; echo ready; exec cat -v", true));
        const TerminalChatId first = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(first, "ready"); }));

        ASSERT_NO_FATAL_FAILURE(ClickIcon("###chat1", "##insertNode"));
        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(first, "three"); }));
        EXPECT_TRUE(ScreenHas(first, "/one two three")) << ScreenText(Require(HostChats().GetSession(first)).GetView()).c_str();

        TodoStartAgentRequestEvent::Emit(String("four\rfive"));
        Settle();
        const TerminalChatId second = _widget->GetChats().GetView(1).id;
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(second, "five"); }));
        EXPECT_TRUE(ScreenHas(second, "four five")) << ScreenText(Require(HostChats().GetSession(second)).GetView()).c_str();
    }

    TEST_F(TerminalChatWindowTest, AStartAgentWithNoEntryIdIsAToastAndOpensNothing) {
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        Recorder recorder;

        TodoStartAgentRequestEvent::Emit(String());

        EXPECT_EQ(_widget->GetChats().GetCount(), 0u);
        EXPECT_EQ(recorder.toasts.size(), 1u);
    }

    TEST_F(TerminalChatWindowTest, ARefusedChatIsAToastWithTheSentenceAndNoWindow) {
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        _widget->GetChats().SetProgramFinder([](StringView) -> Optional<String> { return std::nullopt; });
        Recorder recorder;

        TerminalChatRequestEvent::Emit(TerminalLauncherKind::Gemini);

        ASSERT_EQ(recorder.toasts.size(), 1u);
        EXPECT_TRUE(Contains(recorder.toasts[0], "gemini")) << recorder.toasts[0].c_str();
        EXPECT_EQ(_widget->GetWindowCount(), 0u);
        EXPECT_NE(LoadTerminalSettings(_file).launcher, TerminalLauncherKind::Gemini) << "a pick that made no chat is not remembered";
    }

    TEST_F(TerminalChatWindowTest, AWindowOpenedAfterAnAssetWasSelectedStillKnowsIt) {
        ASSERT_NO_FATAL_FAILURE(Start(kEchoProgram, true));
        AssetSelectedEvent::Emit("assets/ball.png"_intern);
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(id, "ready"); }));

        EXPECT_TRUE(Model(id).RunCommand("terminal.insertAsset", ""));

        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(id, "assets/ball.png"); })) << ScreenText(Require(_widget->GetChats().GetSession(id)).GetView()).c_str();
    }

    TEST_F(TerminalChatWindowTest, ANewWindowDocksBesideThePreviousOne) {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        // The first window is where the layout file put it: a dock node made for it before it exists
        const ImGuiID node = ImGui::DockBuilderAddNode(0, ImGuiDockNodeFlags_None);
        ImGui::DockBuilderSetNodeSize(node, kWindowSize);
        ImGui::DockBuilderDockWindow("Shell 1###chat1", node);
        ImGui::DockBuilderFinish(node);
        const TerminalChatId first = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        ASSERT_EQ(DockOf(first), node);

        const TerminalChatId second = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        EXPECT_EQ(DockOf(second), node) << "beside the previous window, as a tab of its node";
    }

    TEST_F(TerminalChatWindowTest, AHiddenColumnDrawsNoWindowWhileTheProgramsGoOnAndAChatThatIsAskedForShowsIt) {
        TestTempFolder hostFolder("chat_windows_host");
        ProbeEditorLayoutHost host(Path(hostFolder.PathOf("")));
        const EditorLayoutHostHandle handle = EditorLayoutHostRegistry::GetInstance().Register(host);
        ASSERT_NO_FATAL_FAILURE(Start(kEchoProgram, true));
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        Settle();
        ASSERT_TRUE(FramesUntil([&] { return ScreenHas(id, "ready"); }));
        const auto isDrawn = [&] {
            const ImGuiWindow* const window = ImGui::FindWindowByName(WindowName(id).c_str());
            return window != nullptr && window->Active;
        };
        ASSERT_TRUE(isDrawn());

        host.chatColumnShown = false;
        Settle();
        EXPECT_FALSE(isDrawn());
        AssetSelectedEvent::Emit("assets/ball.png"_intern);
        EXPECT_TRUE(Model(id).RunCommand("terminal.insertAsset", ""));
        EXPECT_TRUE(FramesUntil([&] { return ScreenHas(id, "assets/ball.png"); })) << "the program is served while nobody sees it";
        EXPECT_EQ(Chat(id).phase, TerminalSessionPhase::Running);
        EXPECT_FALSE(host.chatColumnShown);

        AddByEvent(TerminalLauncherKind::Shell);
        EXPECT_TRUE(host.chatColumnShown);
        Settle();
        EXPECT_TRUE(isDrawn());

        host.chatColumnShown = false;
        TodoStartAgentRequestEvent::Emit(String("fix-the-board"));
        EXPECT_TRUE(host.chatColumnShown);
    }

    TEST_F(TerminalChatWindowTest, TheWidgetIsASourceOfChatsOnlyWhereItCanMakeThem) {
        EXPECT_FALSE(EditorChatWindows::GetInstance().HasSource());
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        EXPECT_TRUE(EditorChatWindows::GetInstance().HasSource());
        _widget = {};
        EXPECT_FALSE(EditorChatWindows::GetInstance().HasSource());

        const ScopedEditorHost browser(EditorHostKind::Browser);
        const IntrusivePtr<TerminalChatsWidget> widget = New<TerminalChatsWidget>();
        const UniquePtr<IDeserializer> deserializer = CoreManager::GetConfigManager().CreateDeserializer(kAssetConfig);
        ASSERT_TRUE(deserializer);
        ASSERT_TRUE(widget->Initialize(*deserializer));
        EXPECT_FALSE(EditorChatWindows::GetInstance().HasSource()) << "no chat column in a browser";
    }

    TEST_F(TerminalChatWindowTest, ThePhoneLayoutDrawsNoChatWindow) {
        SetActiveEditorLayout(EditorLayoutKind::Phone);
        ASSERT_NO_FATAL_FAILURE(Start("exec cat", true));
        const TerminalChatId id = AddByEvent(TerminalLauncherKind::Shell);
        Settle();

        EXPECT_EQ(Chat(id).phase, TerminalSessionPhase::Running) << "the program still runs: only the window is not drawn";
        EXPECT_EQ(ImGui::FindWindowByName("Shell 1###chat1"), nullptr);
    }

}  // namespace BECore::Tests
