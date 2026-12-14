#include <BECore/AssetInspectorProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 8;
        constexpr ImGuiID kDockNodeId = 0x41535354;
        constexpr const char* kSceneEditorWindow = "Scene Editor";
        constexpr const char* kBoard = "assets/board.png";
        constexpr const char* kClick = "assets/click.wav";
        constexpr float kBarHeight = 48.0f;

        /// What the widget needs of the Scene Editor: a docked panel that is a window while it is open
        class SceneEditorStandIn : public IEditorPanel {
        public:
            [[nodiscard]] bool IsOpen() const override {
                return open;
            }
            void SetOpen(bool value) override {
                open = value;
            }

            bool open = true;
        };

    }  // namespace

    /// The widget in an ImGui context with no backend, over a content root of its own and probe inspectors for textures and sounds
    class AssetInspectorWidgetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _layout = GetActiveEditorLayout();
            _dir = TestTempDirectory("assetinspectorwidget");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / kBoard, "x");
            WriteFile(_dir / kClick, "x");
            WriteFile(_dir / "config/SceneConfig.xml", "<root/>");
            WriteFile(_dir / "config/GameConfig.xml", "<GameConfig texture=\"assets/board.png\"/>");
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _scenePanel = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kSceneEditor, _sceneEditor);
            _registry.RegisterKind("probe"_intern, AssetKind::Texture, _probes.Factory());
            _registry.RegisterKind("probe"_intern, AssetKind::Sound, _probes.Factory());
            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetRegistry(_registry);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        void TearDown() override {
            _widget.Reset();
            SetActiveEditorLayout(_layout);
            ClearPhonePageArea();
            _scenePanel.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            RemoveDirectory(_dir);
        }

        /// A frame of the editor as far as the widget sees it; @p before runs inside it, ahead of the widget
        void Frame(FunctionRef<void()> before) {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            before();
            if (_sceneEditor.open) {
                ImGui::Begin(kSceneEditorWindow);
                ImGui::End();
            }
            _widget->Update();
            ImGui::Render();
        }

        void Frame() {
            Frame([] {});
        }

        /// The Phone layout as the layout widget leaves it for the windows: a bar of kBarHeight over the work area
        void EnterPhone() {
            SetActiveEditorLayout(EditorLayoutKind::Phone);
            SetPhonePageArea({}, kBarHeight);
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// Asks for the asset as the Asset Browser does and draws until the window stands
        void Open(StringView path) {
            AssetOpenRequestEvent::Emit(PoolString::Intern(path));
            Settle();
        }

        AssetInspectorWindow& Window(StringView path) {
            return Require(_widget->GetHost().Find(path));
        }

        /// The ImGui window of the open asset @p path; null before it was drawn
        const ImGuiWindow* Drawn(StringView path) {
            return ImGui::FindWindowByName(Window(path).title.c_str());
        }

        bool HasFocus(const char* window) {
            const ImGuiWindow* focused = GImGui->NavWindow;
            return focused != nullptr && focused->RootWindow == ImGui::FindWindowByName(window);
        }

        bool HasFocusOf(StringView path) {
            return HasFocus(Window(path).title.c_str());
        }

        /// Whether the inspector of @p path is drawn in the next frame
        bool IsInspectorDrawn(StringView path) {
            const ProbeInspector* const probe = _probes.Find(path);
            if (probe == nullptr) {
                ADD_FAILURE() << "no inspector of " << String(path).c_str();
                return false;
            }
            const int before = probe->draws;
            Frame();
            return probe->draws != before;
        }

        void ClickAt(float x, float y) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(x, y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
        }

        /// The first visible item of the window of @p path that @p matches takes
        const ImGuiItemRecord* FindItem(StringView path, FunctionRef<bool(const ImGuiItemRecord&)> matches) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.MatchesWindow(Window(path).title) && matches(item)) {
                    return &item;
                }
            }
            return nullptr;
        }

        Path _dir;
        FileSystem _fileSystem;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        SceneEditorStandIn _sceneEditor;
        EditorPanelHandle _scenePanel;
        InspectorProbes _probes;
        AssetInspectorRegistry _registry;
        IntrusivePtr<AssetInspectorWidget> _widget;
        EditorLayoutKind _layout = EditorLayoutKind::Desktop;
    };

    TEST_F(AssetInspectorWidgetTest, TwoAssetsStandSideBySideInWindowsOfTheirOwn) {
        Open(kBoard);
        Open(kClick);

        const ImGuiWindow* const board = Drawn(kBoard);
        const ImGuiWindow* const click = Drawn(kClick);
        ASSERT_NE(board, nullptr);
        ASSERT_NE(click, nullptr);
        EXPECT_NE(board, click);
        EXPECT_TRUE(board->WasActive);
        EXPECT_TRUE(click->WasActive);
        EXPECT_TRUE(board->Pos.x != click->Pos.x || board->Pos.y != click->Pos.y) << "cascaded, not on top of each other";
        EXPECT_TRUE(IsInspectorDrawn(kBoard));
        EXPECT_TRUE(IsInspectorDrawn(kClick));
    }

    TEST_F(AssetInspectorWidgetTest, ASecondOpenBringsTheWindowToTheFrontAndTellsItsInspector) {
        Open(kBoard);
        Open(kClick);
        ASSERT_TRUE(HasFocusOf(kClick));
        const ProbeInspector* const board = _probes.Find(kBoard);
        ASSERT_NE(board, nullptr);
        const int arrivals = board->focuses;

        Open(kBoard);

        EXPECT_TRUE(HasFocusOf(kBoard));
        EXPECT_EQ(board->focuses, arrivals + 1) << "once for the arrival, not once a frame";
        EXPECT_EQ(_probes.made, 2);
    }

    TEST_F(AssetInspectorWidgetTest, ADockedWindowBehindATabIsNotDrawnAndASecondOpenSelectsItsTab) {
        Open(kBoard);
        Open(kClick);
        Frame([this] {
            ImGui::DockBuilderAddNode(kDockNodeId);
            ImGui::DockBuilderSetNodeSize(kDockNodeId, ImVec2(500.0f, 500.0f));
            ImGui::DockBuilderDockWindow(Window(kBoard).title.c_str(), kDockNodeId);
            ImGui::DockBuilderDockWindow(Window(kClick).title.c_str(), kDockNodeId);
            ImGui::DockBuilderFinish(kDockNodeId);
        });
        Settle();
        Open(kClick);
        ASSERT_NE(Drawn(kBoard)->DockNode, nullptr);
        ASSERT_EQ(Drawn(kBoard)->DockNode, Drawn(kClick)->DockNode);
        EXPECT_FALSE(IsInspectorDrawn(kBoard));
        EXPECT_TRUE(IsInspectorDrawn(kClick));

        Open(kBoard);

        EXPECT_TRUE(IsInspectorDrawn(kBoard));
        EXPECT_FALSE(IsInspectorDrawn(kClick));
    }

    TEST_F(AssetInspectorWidgetTest, AWindowThatDoesNotShowTellsItsInspectorAndTheFocusArrivesWhenItShows) {
        Open(kBoard);
        const ProbeInspector* const board = _probes.Find(kBoard);
        ASSERT_NE(board, nullptr);
        ASSERT_EQ(board->focuses, 1);
        ASSERT_EQ(board->hides, 0);

        Frame([this] { ImGui::SetWindowCollapsed(Window(kBoard).title.c_str(), true); });
        Settle();

        EXPECT_GT(board->hides, 0);
        EXPECT_EQ(board->focuses, 1);

        Frame([this] { ImGui::SetWindowCollapsed(Window(kBoard).title.c_str(), false); });
        Settle();

        EXPECT_EQ(board->focuses, 2);
    }

    TEST_F(AssetInspectorWidgetTest, ACommandIsOfferedToTheWindowsUntilOneTakesIt) {
        Open(kBoard);
        Open(kClick);
        ProbeInspector* const board = _probes.Find(kBoard);
        const ProbeInspector* const click = _probes.Find(kClick);
        ASSERT_NE(board, nullptr);
        ASSERT_NE(click, nullptr);

        EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);

        EXPECT_EQ(board->commands.size(), 1u);
        EXPECT_EQ(click->commands.size(), 1u);
        board->takesCommands = true;
        EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);
        EXPECT_EQ(board->commands.size(), 2u);
        EXPECT_EQ(click->commands.size(), 1u);
    }

    TEST_F(AssetInspectorWidgetTest, TheCloseButtonClosesTheWindowAndTheInspectorDiesInTheNextFrame) {
        Open(kBoard);
        ASSERT_NE(Drawn(kBoard), nullptr);
        const ImGuiID closeId = ImHashStr("#CLOSE", 0, Drawn(kBoard)->ID);
        const ImGuiItemRecord* close = FindItem(kBoard, [closeId](const ImGuiItemRecord& item) { return item.id == closeId; });
        ASSERT_NE(close, nullptr);

        ClickAt(close->CenterX(), close->CenterY());

        ASSERT_TRUE(Window(kBoard).closing);
        EXPECT_EQ(_probes.destroyed, 0) << "the draw data of this frame may name what it drew";
        Frame();
        EXPECT_EQ(_probes.destroyed, 1);
        EXPECT_TRUE(_widget->GetHost().GetWindows().empty());
    }

    TEST_F(AssetInspectorWidgetTest, ASceneFileOpensAndFocusesTheSceneEditorAndMakesNoWindow) {
        Open(kBoard);
        _sceneEditor.open = false;
        Settle();

        Open("config/SceneConfig.xml");

        EXPECT_TRUE(_sceneEditor.open);
        EXPECT_TRUE(HasFocus(kSceneEditorWindow));
        EXPECT_EQ(_widget->GetHost().GetWindows().size(), 1u);

        // A Scene Editor that is open already comes to the front too
        Open(kBoard);
        ASSERT_TRUE(HasFocusOf(kBoard));
        Open("config/SceneConfig.xml");
        EXPECT_TRUE(HasFocus(kSceneEditorWindow));
    }

    TEST_F(AssetInspectorWidgetTest, TheCheckAgainButtonLooksForTheUsersAgain) {
        Open(kClick);
        ASSERT_TRUE(Window(kClick).references.uses.empty());
        WriteFile(_dir / "config/SoundConfig.xml", "<SoundConfig click=\"assets/click.wav\"/>");
        Settle();
        ASSERT_TRUE(Window(kClick).references.uses.empty()) << "never read by a frame";
        const ImGuiItemRecord* button = FindItem(kClick, [](const ImGuiItemRecord& item) { return item.label.find("Check again") != String::npos; });
        ASSERT_NE(button, nullptr);

        ClickAt(button->CenterX(), button->CenterY());

        ASSERT_EQ(Window(kClick).references.uses.size(), 1u);
        EXPECT_EQ(At(Window(kClick).references.uses, 0).file, "config/SoundConfig.xml");
    }

    TEST_F(AssetInspectorWidgetTest, ALongListOfUsersScrollsAndLeavesTheViewItsRoom) {
        const auto writeUsers = [this](int count) {
            String content = "<SoundConfig>\n";
            for (int i = 0; i < count; ++i) {
                content += "  <sound click=\"assets/click.wav\"/>\n";
            }
            content += "</SoundConfig>\n";
            WriteFile(_dir / "config/SoundConfig.xml", content.c_str());
        };
        writeUsers(20);
        Open(kClick);
        ASSERT_EQ(Window(kClick).references.uses.size(), 20u);
        const float height = Drawn(kClick)->ContentSize.y;

        writeUsers(60);
        _widget->GetHost().CheckReferences(Window(kClick));
        Settle();

        ASSERT_EQ(Window(kClick).references.uses.size(), 60u);
        EXPECT_EQ(Drawn(kClick)->ContentSize.y, height);
        EXPECT_LT(height, Drawn(kClick)->Size.y) << "what follows the list is still in the window";
    }

    TEST_F(AssetInspectorWidgetTest, ARenamedAssetsWindowStandsWhereTheOldOneDid) {
        Open(kBoard);
        const String oldTitle = Window(kBoard).title;
        Frame([&oldTitle] {
            ImGui::SetWindowPos(oldTitle.c_str(), ImVec2(600.0f, 200.0f));
            ImGui::SetWindowSize(oldTitle.c_str(), ImVec2(400.0f, 300.0f));
        });
        Settle();
        RemoveFileIfPresent(_dir / kBoard);
        WriteFile(_dir / "assets/table.png", "x");

        AssetMovedEvent::Emit(PoolString::Intern(kBoard), "assets/table.png"_intern);
        Settle();

        ASSERT_EQ(_widget->GetHost().GetWindows().size(), 1u);
        const ImGuiWindow* const table = Drawn("assets/table.png");
        ASSERT_NE(table, nullptr);
        EXPECT_EQ(table->Pos.x, 600.0f);
        EXPECT_EQ(table->Pos.y, 200.0f);
        EXPECT_EQ(table->SizeFull.x, 400.0f);
        EXPECT_EQ(table->SizeFull.y, 300.0f);
    }

    TEST_F(AssetInspectorWidgetTest, ARenamedAssetsWindowTakesTheDockNodeOfTheOld) {
        Open(kBoard);
        Open(kClick);
        Frame([this] {
            ImGui::DockBuilderAddNode(kDockNodeId);
            ImGui::DockBuilderSetNodeSize(kDockNodeId, ImVec2(500.0f, 500.0f));
            ImGui::DockBuilderDockWindow(Window(kBoard).title.c_str(), kDockNodeId);
            ImGui::DockBuilderDockWindow(Window(kClick).title.c_str(), kDockNodeId);
            ImGui::DockBuilderFinish(kDockNodeId);
        });
        Settle();
        RemoveFileIfPresent(_dir / kBoard);
        WriteFile(_dir / "assets/table.png", "x");

        AssetMovedEvent::Emit(PoolString::Intern(kBoard), "assets/table.png"_intern);
        Settle();

        const ImGuiWindow* const table = Drawn("assets/table.png");
        ASSERT_NE(table, nullptr);
        ASSERT_NE(table->DockNode, nullptr);
        EXPECT_EQ(table->DockNode, Drawn(kClick)->DockNode);
    }

    TEST_F(AssetInspectorWidgetTest, TheRescanOfTheAssetBrowserReadsTheOpenFilesAgain) {
        Open(kBoard);
        const ProbeInspector* const board = _probes.Find(kBoard);
        ASSERT_NE(board, nullptr);

        EditorCommandEvent::Emit(EditorCommandIds::kAssetBrowserRescan);
        Frame();
        Frame();

        EXPECT_EQ(board->changes, 1);
    }

    TEST_F(AssetInspectorWidgetTest, InPhoneAWindowFillsTheAreaUnderTheBarKeepsItsTitleBarAndTheCloseButtonClosesIt) {
        EnterPhone();
        Open(kBoard);

        const ImGuiWindow* const board = Drawn(kBoard);
        ASSERT_NE(board, nullptr);
        EXPECT_TRUE(board->WasActive);
        EXPECT_EQ(board->Pos.x, 0.0f);
        EXPECT_EQ(board->Pos.y, kBarHeight);
        EXPECT_EQ(board->Size.x, kDisplaySize.x);
        EXPECT_EQ(board->Size.y, kDisplaySize.y - kBarHeight);
        EXPECT_FALSE(board->Flags & ImGuiWindowFlags_NoTitleBar);
        EXPECT_TRUE(board->Flags & ImGuiWindowFlags_NoDocking);
        EXPECT_TRUE(IsInspectorDrawn(kBoard));

        const ImGuiID closeId = ImHashStr("#CLOSE", 0, board->ID);
        const ImGuiItemRecord* close = FindItem(kBoard, [closeId](const ImGuiItemRecord& item) { return item.id == closeId; });
        ASSERT_NE(close, nullptr);
        ClickAt(close->CenterX(), close->CenterY());
        EXPECT_TRUE(Window(kBoard).closing);
    }

    TEST_F(AssetInspectorWidgetTest, InPhoneARenamedAssetsWindowDoesNotDockIntoTheOldOne) {
        Open(kBoard);
        Open(kClick);
        Frame([this] {
            ImGui::DockBuilderAddNode(kDockNodeId);
            ImGui::DockBuilderSetNodeSize(kDockNodeId, ImVec2(500.0f, 500.0f));
            ImGui::DockBuilderDockWindow(Window(kBoard).title.c_str(), kDockNodeId);
            ImGui::DockBuilderDockWindow(Window(kClick).title.c_str(), kDockNodeId);
            ImGui::DockBuilderFinish(kDockNodeId);
        });
        Settle();
        EnterPhone();
        RemoveFileIfPresent(_dir / kBoard);
        WriteFile(_dir / "assets/table.png", "x");

        AssetMovedEvent::Emit(PoolString::Intern(kBoard), "assets/table.png"_intern);
        Settle();

        const ImGuiWindow* const table = Drawn("assets/table.png");
        ASSERT_NE(table, nullptr);
        EXPECT_EQ(table->DockNode, nullptr);
        EXPECT_EQ(table->Pos.y, kBarHeight);
        EXPECT_EQ(table->Size.x, kDisplaySize.x);
    }

    TEST_F(AssetInspectorWidgetTest, SteadyFramesWithWindowsOpenAllocateNothing) {
        Open(kBoard);
        Open(kClick);
        ASSERT_FALSE(Window(kBoard).references.uses.empty());
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
