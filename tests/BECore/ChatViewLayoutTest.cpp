// The Chat layout: the split of the screen between the game and the chat, and the real layout widget entering and leaving it.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorVariable.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/RenderEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/ChatViewLayout.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/MainToolbar.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/EditorLayout/WorkspaceLayouts.h>
#include <Widgets/EditorLayout/Workspaces.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        using namespace EditorPanelIds;

        constexpr ImVec2 kWideDisplay{1280.0f, 720.0f};
        constexpr ImVec2 kTallDisplay{390.0f, 844.0f};
        constexpr ImVec2 kAreaPos{0.0f, 50.0f};
        constexpr int kSettleFrames = 4;

        ImVec2 AreaOf(ImVec2 display) {
            return {display.x, display.y - kAreaPos.y};
        }

        /// A docked panel as the editor has it: a window drawn while it is open, asking the layout first
        class PageWindow : public IEditorPanel {
        public:
            PageWindow(PoolString panel, const char* window, bool startOpen) : id(panel), name(window), open(startOpen), handle(EditorPanelRegistry::GetInstance().Register(panel, *this)) {}

            [[nodiscard]] bool IsOpen() const override {
                return open;
            }
            void SetOpen(bool value) override {
                open = value;
            }

            void Draw() {
                ImGuiWindowFlags flags = ImGuiWindowFlags_None;
                if (!open || !BeginPhonePage(id, PhoneWindowRole::Page, flags)) {
                    return;
                }
                ImGui::Begin(name, &open, flags);
                ImGui::End();
            }

            PoolString id;
            const char* name;
            bool open;
            EditorPanelHandle handle;
        };

        /// One node with a rect around the point (350, 350)
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Box"><components>
      <component type="TransformComponent" x="300" y="300"/>
      <component type="RectComponent" width="200" height="200"/>
      <component type="QuadRendererComponent"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// Makes `CoreManager`'s config manager one over the config folder @p folder, for as long as the object lives
        class ScopedShippedConfig {
        public:
            explicit ScopedShippedConfig(const Path& folder) {
                EXPECT_TRUE(_files.Mount(MountPoints::config, folder));
                UniquePtr<ConfigManager> manager = MakeUnique<ConfigManager>(_files);
                manager->Initialize();
                _original = EngineEnvironment::UseConfigManager(std::move(manager));
            }

            ~ScopedShippedConfig() {
                const UniquePtr<ConfigManager> mine = EngineEnvironment::UseConfigManager(std::move(_original));
            }

            ScopedShippedConfig(const ScopedShippedConfig&) = delete;
            ScopedShippedConfig& operator=(const ScopedShippedConfig&) = delete;

        private:
            FileSystem _files;
            UniquePtr<ConfigManager> _original;
        };

        /// What the viewport is told to outline
        class OutlineRecorder : public SubscriptionHolder {
        public:
            OutlineRecorder() {
                Subscribe<SceneSelectionChangedEvent, &OutlineRecorder::OnSelection>(this);
            }

            Vector<String> names;

        private:
            void OnSelection(const SceneSelectionChangedEvent& event) {
                names.clear();
                for (const SceneNode* const node : event.nodes) {
                    names.push_back(String(node->GetName().ToStringView()));
                }
            }
        };

    }  // namespace

    TEST(ChatViewSplitTest, OnAWideDisplayTheChatIsAColumnOnTheRightWithinItsLimits) {
        for (const ImVec2 display : {kWideDisplay, ImVec2(3840.0f, 2160.0f), ImVec2(844.0f, 390.0f), ImVec2(800.0f, 800.0f)}) {
            const ChatViewSplit split = SplitChatView(display, kAreaPos, AreaOf(display));

            EXPECT_EQ(split.game.pos.x, 0.0f) << display.x;
            EXPECT_EQ(split.chat.pos.x, split.game.size.x) << display.x;
            EXPECT_EQ(split.game.size.x + split.chat.size.x, display.x) << display.x;
            EXPECT_GE(split.chat.size.x, 360.0f) << display.x;
            EXPECT_LE(split.chat.size.x, 560.0f) << display.x;
            EXPECT_EQ(split.game.pos.y, kAreaPos.y) << display.x;
            EXPECT_EQ(split.chat.pos.y, kAreaPos.y) << display.x;
            EXPECT_EQ(split.game.size.y, AreaOf(display).y) << display.x;
            EXPECT_EQ(split.chat.size.y, AreaOf(display).y) << display.x;
        }
    }

    TEST(ChatViewSplitTest, OnATallDisplayTheGameIsOnTopAndTheChatBelow) {
        const ChatViewSplit split = SplitChatView(kTallDisplay, kAreaPos, AreaOf(kTallDisplay));

        EXPECT_EQ(split.game.size.x, kTallDisplay.x);
        EXPECT_EQ(split.chat.size.x, kTallDisplay.x);
        EXPECT_EQ(split.game.pos.y, kAreaPos.y);
        EXPECT_EQ(split.chat.pos.y, split.game.pos.y + split.game.size.y);
        EXPECT_EQ(split.game.size.y + split.chat.size.y, AreaOf(kTallDisplay).y);
        EXPECT_GT(split.game.size.y, 0.0f);
        EXPECT_GT(split.chat.size.y, split.game.size.y);
    }

    TEST(ChatViewSplitTest, AKeyboardThatShrinksTheAreaKeepsTheStackAndTakesFromTheGameFirst) {
        // Lower than wide, which must not turn the stack into columns
        const ImVec2 area(kTallDisplay.x, 380.0f);
        const ChatViewSplit split = SplitChatView(kTallDisplay, kAreaPos, area);

        EXPECT_EQ(split.game.size.x, area.x);
        EXPECT_EQ(split.chat.size.x, area.x);
        EXPECT_EQ(split.chat.size.y, 280.0f);
        EXPECT_EQ(split.game.size.y, area.y - 280.0f);

        const ChatViewSplit cramped = SplitChatView(kTallDisplay, kAreaPos, ImVec2(kTallDisplay.x, 200.0f));
        EXPECT_EQ(cramped.chat.size.y, 200.0f);
        EXPECT_EQ(cramped.game.size.y, 0.0f);
    }

    TEST(ChatViewSplitTest, TouchSizesAreForATallDisplayAndForOneAsSmallAsAPhone) {
        EXPECT_FALSE(ChatViewUsesTouchSizes(kWideDisplay));
        EXPECT_TRUE(ChatViewUsesTouchSizes(kTallDisplay));
        EXPECT_TRUE(ChatViewUsesTouchSizes(ImVec2(844.0f, 390.0f)));
        EXPECT_TRUE(ChatViewUsesTouchSizes(ImVec2(900.0f, 1200.0f)));
    }

    /// The real layout widget over a folder of its own in an ImGui context with no backend, with panels made after it as in the editor's widget list
    class ChatViewLayoutTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("ChatViewLayout");
            MakeEmptyDirectory(_directory);
            _variable.emplace();
            ScopedEditorVariable::Set(_directory.CStr());
            _defaultLayout = DefaultEditorLayout();
            SetDefaultEditorLayout(EditorLayoutKind::Desktop);
            // The status bar shows the name of the active scene
            EngineEnvironment::UseSceneManager(New<SceneManager>());
        }

        void TearDown() override {
            _panels.clear();
            _widget.Reset();
            EngineEnvironment::UseSceneManager({});
            if (ImGui::GetCurrentContext() != nullptr) {
                ImGui::DestroyContext();
            }
            SetActiveImGuiFonts({});
            SetDefaultEditorLayout(_defaultLayout);
            SetActiveEditorLayout(_defaultLayout);
            _variable.reset();
            RemoveDirectory(_directory);
        }

        void Start(ImVec2 display) {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = display;
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _widget = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(_widget->Initialize(deserializer));
            // The open flags of a fresh editor: the chat is closed
            _panels.push_back(MakeUnique<PageWindow>(kViewport, "Viewport", true));
            _panels.push_back(MakeUnique<PageWindow>(kSceneEditor, "Scene Editor", true));
            _panels.push_back(MakeUnique<PageWindow>(kAgentChat, "Chat###AgentChat", false));
            _panels.push_back(MakeUnique<PageWindow>(kConsole, "Console", false));
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            // What ImGuiWidget does before its NewFrame: a change of layout is put in force there
            RenderEvents::ImGuiNewFrameEvent::Emit();
            ImGui::NewFrame();
            _barHeight = MainToolbar::GetHeight();
            _widget->Update();
            for (const UniquePtr<PageWindow>& panel : _panels) {
                panel->Draw();
            }
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        void Run(PoolString command) {
            EditorCommandEvent::Emit(command);
            Settle();
        }

        [[nodiscard]] PageWindow& Panel(PoolString id) {
            return *static_cast<PageWindow*>(EditorPanelRegistry::GetInstance().Find(id));
        }

        [[nodiscard]] ImGuiWindow* WindowOf(PoolString id) {
            return ImGui::FindWindowByName(Panel(id).name);
        }

        /// Whether the window of @p id was submitted in the last frame
        [[nodiscard]] bool IsDrawn(PoolString id) {
            const ImGuiWindow* const window = WindowOf(id);
            return window != nullptr && window->LastFrameActive == ImGui::GetFrameCount();
        }

        [[nodiscard]] static bool HasDockSpace() {
            ImGuiWindow* const host = ImGui::FindWindowByName("##EditorRoot");
            const ImGuiDockNode* const node = host != nullptr ? ImGui::DockBuilderGetNode(host->GetID("MainDockSpace")) : nullptr;
            return node != nullptr && node->LastFrameActive == ImGui::GetFrameCount();
        }

        [[nodiscard]] static bool HasMenuBar() {
            const ImGuiWindow* const host = ImGui::FindWindowByName("##EditorRoot");
            return host != nullptr && (host->Flags & ImGuiWindowFlags_MenuBar) != 0;
        }

        [[nodiscard]] String WorkspacesFile() const {
            return ReadFile(_directory / kWorkspacesFileName);
        }

        [[nodiscard]] EditorLayoutChoice StoredChoice() const {
            EditorSettings settings(_directory);
            settings.Load();
            return settings.GetPreferences().layout;
        }

        Path _directory;
        Optional<ScopedEditorVariable> _variable;
        EditorLayoutKind _defaultLayout = EditorLayoutKind::Desktop;
        float _barHeight = 0.0f;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        IntrusivePtr<EditorLayoutWidget> _widget;
        Vector<UniquePtr<PageWindow>> _panels;
    };

    TEST_F(ChatViewLayoutTest, TheStoredChoiceShowsOnlyTheGameAndTheChatSideBySide) {
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"chat"})");
        ASSERT_NO_FATAL_FAILURE(Start(kWideDisplay));
        Settle();

        ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Chat);
        EXPECT_FALSE(HasMenuBar());
        EXPECT_FALSE(HasDockSpace());
        EXPECT_TRUE(Panel(kAgentChat).open) << "a closed chat is opened";
        EXPECT_FALSE(IsDrawn(kSceneEditor));
        EXPECT_FALSE(IsDrawn(kConsole));
        ASSERT_TRUE(IsDrawn(kViewport));
        ASSERT_TRUE(IsDrawn(kAgentChat));

        const ImGuiWindow& game = *WindowOf(kViewport);
        const ImGuiWindow& chat = *WindowOf(kAgentChat);
        EXPECT_EQ(game.Pos.x, 0.0f);
        EXPECT_EQ(game.Pos.y, _barHeight);
        EXPECT_EQ(chat.Pos.y, _barHeight);
        EXPECT_EQ(chat.Pos.x, game.Size.x);
        EXPECT_EQ(game.Size.x + chat.Size.x, kWideDisplay.x);
        EXPECT_EQ(game.Size.y, kWideDisplay.y - _barHeight);
        EXPECT_EQ(chat.Size.y, kWideDisplay.y - _barHeight);
        EXPECT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Pointer);
    }

    TEST_F(ChatViewLayoutTest, ADisplayTurnedTallStacksTheGameOverTheChatWithTouchSizes) {
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"chat"})");
        ASSERT_NO_FATAL_FAILURE(Start(kWideDisplay));
        Settle();

        ImGui::GetIO().DisplaySize = kTallDisplay;
        Settle();

        const ImGuiWindow& game = *WindowOf(kViewport);
        const ImGuiWindow& chat = *WindowOf(kAgentChat);
        EXPECT_EQ(game.Pos.y, _barHeight);
        EXPECT_EQ(chat.Pos.y, game.Pos.y + game.Size.y);
        EXPECT_EQ(chat.Pos.y + chat.Size.y, kTallDisplay.y);
        EXPECT_EQ(game.Size.x, kTallDisplay.x);
        EXPECT_EQ(chat.Size.x, kTallDisplay.x);
        EXPECT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Touch);

        ImGui::GetIO().DisplaySize = kWideDisplay;
        Settle();
        EXPECT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Pointer);
    }

    TEST_F(ChatViewLayoutTest, AStayInChatLeavesTheDesktopLayoutAndTheWorkspaceFileAsTheyWere) {
        ASSERT_NO_FATAL_FAILURE(Start(kWideDisplay));
        Settle();
        ASSERT_NE(WindowOf(kViewport)->DockNode, nullptr) << "the ready layout docks the panel";
        const ImGuiID viewportNode = WindowOf(kViewport)->DockNode->ID;
        const ImGuiID sceneNode = WindowOf(kSceneEditor)->DockNode->ID;

        Run(EditorCommandIds::kViewLayoutChat);
        ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Chat);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Chat);
        EXPECT_TRUE(ReadFile(_directory / kPreferencesFileName).find(R"("chat")") != String::npos);
        EXPECT_TRUE(Panel(kAgentChat).open);
        const String stored = WorkspacesFile();
        Workspaces inChat(_directory);
        inChat.Load();
        const WorkspaceState* const state = inChat.FindStored(inChat.GetActive());
        ASSERT_NE(state, nullptr);
        EXPECT_FALSE(state->open.at(kAgentChat)) << "what the Chat layout opens is not the desktop's";

        // What happens to the panels meanwhile is not stored either
        Panel(kSceneEditor).open = false;
        Settle();
        EXPECT_EQ(WorkspacesFile(), stored);

        Run(EditorCommandIds::kViewLayoutDesktop);
        ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);
        EXPECT_TRUE(HasMenuBar());
        EXPECT_TRUE(HasDockSpace());
        EXPECT_FALSE(Panel(kAgentChat).open);
        EXPECT_TRUE(Panel(kViewport).open);
        EXPECT_TRUE(Panel(kSceneEditor).open);
        ASSERT_NE(WindowOf(kViewport)->DockNode, nullptr);
        ASSERT_NE(WindowOf(kSceneEditor)->DockNode, nullptr);
        EXPECT_EQ(WindowOf(kViewport)->DockNode->ID, viewportNode);
        EXPECT_EQ(WindowOf(kSceneEditor)->DockNode->ID, sceneNode);
    }

    TEST_F(ChatViewLayoutTest, ARunThatStartsInChatWritesNoWorkspaceAndGivesTheDesktopItsOwnPanels) {
        SetDefaultEditorLayout(EditorLayoutKind::Chat);
        ASSERT_NO_FATAL_FAILURE(Start(kWideDisplay));
        Settle();
        ASSERT_TRUE(Panel(kAgentChat).open);
        EXPECT_FALSE(GetFileInfo(_directory / kWorkspacesFileName));

        Run(EditorCommandIds::kViewLayoutDesktop);

        EXPECT_FALSE(Panel(kAgentChat).open);
        EXPECT_TRUE(Panel(kViewport).open);
        EXPECT_TRUE(HasDockSpace());
    }

    TEST_F(ChatViewLayoutTest, OpenEditorStoresDesktopInAWideWindowAndPhoneInATallOne) {
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"chat"})");
        ASSERT_NO_FATAL_FAILURE(Start(kWideDisplay));
        Settle();
        Run(EditorCommandIds::kViewOpenEditor);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Desktop);
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);

        ImGui::GetIO().DisplaySize = kTallDisplay;
        Run(EditorCommandIds::kViewOpenEditor);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Desktop) << "outside the Chat layout the editor is open already";

        Run(EditorCommandIds::kViewLayoutChat);
        Run(EditorCommandIds::kViewOpenEditor);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Phone);
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
    }

    TEST_F(ChatViewLayoutTest, AFreshEditorOfAProductThatSaysChatOpensInChatAndAChoiceMadeThereWins) {
        WriteFile(_directory / "EditorConfig.xml", R"(<?xml version="1.0"?><root layout="Chat" />)");
        const ScopedShippedConfig product(_directory);
        ASSERT_NO_FATAL_FAILURE(Start(kWideDisplay));
        Settle();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Chat);

        Run(EditorCommandIds::kViewOpenEditor);
        _panels.clear();
        _widget.Reset();
        _widget = New<EditorLayoutWidget>();
        XmlDeserializer deserializer;
        ASSERT_TRUE(_widget->Initialize(deserializer));
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);
    }

    TEST_F(ChatViewLayoutTest, TheEnginesOwnEditorStartsAsTheBuildSays) {
        const ScopedShippedConfig engine(Path(__FILE__).Parent().Parent().Parent() / "config");
        ASSERT_NO_FATAL_FAILURE(Start(kWideDisplay));
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);
    }

    TEST_F(ChatViewLayoutTest, AClickOnANodeIsToldToTheViewportThoughNoSceneEditorIsDrawn) {
        XmlDeserializer scenes;
        ASSERT_TRUE(scenes.LoadFromString(kScenesXml));
        const IntrusivePtr<SceneManager> manager = New<SceneManager>();
        manager->Deserialize(scenes);
        manager->Initialize();
        manager->SetActiveScene("Main"_intern);
        EngineEnvironment::UseSceneManager(manager);
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"chat"})");
        ASSERT_NO_FATAL_FAILURE(Start(kWideDisplay));
        ControlService service;
        const IntrusivePtr<SceneEditorWidget> editor = New<SceneEditorWidget>();
        editor->SetControlService(service);
        XmlDeserializer widgetConfig;
        ASSERT_TRUE(editor->Initialize(widgetConfig));
        OutlineRecorder outlines;
        const auto frame = [this, &editor] {
            Frame();
            ImGui::NewFrame();
            editor->Update();
            ImGui::Render();
        };
        frame();
        editor->SetOpen(false);

        ViewportEditClickEvent::Emit(350.0f, 350.0f, 0, 0);
        frame();
        EXPECT_EQ(outlines.names, (Vector<String>{"Box"}));

        ViewportEditClickEvent::Emit(5.0f, 5.0f, 0, 0);
        frame();
        EXPECT_TRUE(outlines.names.empty());
        EXPECT_EQ(ImGui::FindWindowByName("Scene Editor"), nullptr);

        // A pick asks for the Scene Editor's window: the layout that comes next is not to get the ask
        ViewportEditClickEvent::Emit(350.0f, 350.0f, 0, 0);
        frame();
        Run(EditorCommandIds::kViewLayoutDesktop);
        frame();
        EXPECT_FALSE(editor->IsOpen());
        EngineEnvironment::UseSceneManager(New<SceneManager>());
    }

    TEST_F(ChatViewLayoutTest, AFloatingWindowFillsTheAreaUnderTheBarAndAPopupStaysInside) {
        SetDefaultEditorLayout(EditorLayoutKind::Chat);
        ASSERT_NO_FATAL_FAILURE(Start(kWideDisplay));
        Settle();

        RenderEvents::ImGuiNewFrameEvent::Emit();
        ImGui::NewFrame();
        _widget->Update();
        ImGuiWindowFlags flags = ImGuiWindowFlags_None;
        const bool drawn = BeginPhonePage("History"_intern, PhoneWindowRole::Floating, flags);
        ImGui::Begin("##Floating", nullptr, flags);
        const ImVec2 pos = ImGui::GetWindowPos();
        const ImVec2 size = ImGui::GetWindowSize();
        ImGui::End();
        const float popupWidth = PhonePopupWidth(kWideDisplay.x * 2.0f);
        ImGui::Render();

        EXPECT_TRUE(drawn);
        EXPECT_EQ(pos.y, _barHeight);
        EXPECT_EQ(size.x, kWideDisplay.x);
        EXPECT_EQ(size.y, kWideDisplay.y - _barHeight);
        EXPECT_LT(popupWidth, kWideDisplay.x);
    }

}  // namespace BECore::Tests
