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
#include <Widgets/AssetBrowser/AssetDetail.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kPanelSize{300.0f, 600.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 8;
        constexpr const char* kPanelWindow = "files";
        constexpr const char* kOtherWindow = "other";
        constexpr const char* kBoard = "assets/board.png";
        constexpr const char* kClick = "assets/click.wav";
        /// Of a kind no type of any registry takes
        constexpr const char* kNotes = "assets/notes.json";

    }  // namespace

    /// The detail view of the widget, drawn into a window of the test's own as the Files panel draws it: in the frame, ahead of the widget's `Update`
    class AssetInspectorDetailTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("assetinspectordetail");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / kBoard, "x");
            WriteFile(_dir / kClick, "x");
            WriteFile(_dir / kNotes, "x");
            WriteFile(_dir / "config/GameConfig.xml", "<GameConfig texture=\"assets/board.png\"/>");
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _registry.RegisterKind("probe"_intern, AssetKind::Texture, _probes.Factory());
            _registry.RegisterKind("probe"_intern, AssetKind::Sound, _probes.Factory());
            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetRegistry(_registry);
            _widget->GetHost().SetEviction([](StringView /*path*/) {});
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        void TearDown() override {
            _widget.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            RemoveDirectory(_dir);
        }

        /// A frame in which the panel draws the details of @p paths, one after the other, and then the widget updates
        void Frame(std::initializer_list<const char*> paths) {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kPanelSize);
            if (ImGui::Begin(kPanelWindow)) {
                IAssetDetailView* const view = AssetDetailViewRegistry::GetInstance().Get();
                for (const char* const path : paths) {
                    if (view != nullptr) {
                        view->DrawDetail(PoolString::Intern(path), KindOf(path));
                    }
                }
            }
            ImGui::End();
            _widget->Update();
            ImGui::Render();
        }

        void Settle(const char* path) {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame({path});
            }
        }

        static AssetKind KindOf(StringView path) {
            return path.ends_with(".png") ? AssetKind::Texture : path.ends_with(".wav") ? AssetKind::Sound : AssetKind::Other;
        }

        AssetInspectorDetail& Detail() {
            return Require(_widget->GetHost().GetDetail());
        }

        /// The inspector of the detail; null with a failure when there is none
        ProbeInspector* DetailProbe() {
            auto* const probe = static_cast<ProbeInspector*>(Detail().inspector.get());
            EXPECT_NE(probe, nullptr);
            return probe;
        }

        void ClickItem(const char* path, StringView label) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find(label.data(), 0, label.size()) != String::npos) {
                    ImGuiIO& io = ImGui::GetIO();
                    io.AddMousePosEvent(item.CenterX(), item.CenterY());
                    Frame({path});
                    io.AddMouseButtonEvent(0, true);
                    Frame({path});
                    io.AddMouseButtonEvent(0, false);
                    Settle(path);
                    return;
                }
            }
            ADD_FAILURE() << "no item '" << String(label).c_str() << "'";
        }

        Path _dir;
        FileSystem _fileSystem;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        InspectorProbes _probes;
        AssetInspectorRegistry _registry;
        IntrusivePtr<AssetInspectorWidget> _widget;
    };

    TEST_F(AssetInspectorDetailTest, TheWidgetIsTheDetailViewWhileItLives) {
        EXPECT_NE(AssetDetailViewRegistry::GetInstance().Get(), nullptr);

        _widget.Reset();

        EXPECT_EQ(AssetDetailViewRegistry::GetInstance().Get(), nullptr);
    }

    TEST_F(AssetInspectorDetailTest, AnotherFileReplacesTheDetailAndTheOldInspectorOutlivesTheFrameThatDrewIt) {
        Settle(kBoard);
        const ProbeInspector* const board = DetailProbe();
        ASSERT_NE(board, nullptr);
        ASSERT_EQ(board->draws, kSettleFrames);
        ASSERT_EQ(board->hides, 0);

        // Drawn and replaced in one frame: the frame's draw data may name what it drew
        Frame({kBoard, kClick});

        EXPECT_EQ(_probes.destroyed, 0);
        EXPECT_GT(board->hides, 0) << "it hears at once that it no longer shows";
        EXPECT_EQ(Detail().path.ToStringView(), kClick);

        Frame({kClick});

        EXPECT_EQ(_probes.destroyed, 1);
        EXPECT_EQ(_probes.made, 2);
    }

    TEST_F(AssetInspectorDetailTest, ADetailThatIsNotDrawnIsHiddenAndKeptAndOneThatIsClosedIsDestroyed) {
        Settle(kBoard);
        const ProbeInspector* const board = DetailProbe();
        ASSERT_NE(board, nullptr);

        Frame({});
        Frame({});

        EXPECT_GT(board->hides, 0);
        EXPECT_EQ(_probes.destroyed, 0);
        Settle(kBoard);
        EXPECT_EQ(_probes.made, 1) << "the same inspector shows again";

        AssetDetailViewRegistry::GetInstance().Get()->CloseDetail();
        Frame({});

        EXPECT_EQ(_widget->GetHost().GetDetail(), nullptr);
        EXPECT_EQ(_probes.destroyed, 1);
    }

    TEST_F(AssetInspectorDetailTest, TheInspectorHearsTheFocusOfTheDrawingWindowAndIsOfferedTheCommandsAfterTheWindows) {
        _widget->Open(kBoard);
        Frame({});
        Frame({});
        ImGui::SetWindowFocus(kPanelWindow);
        Settle(kBoard);
        const ProbeInspector* const detail = DetailProbe();
        const AssetInspectorWindow* const shown = _widget->GetHost().Find(kBoard);
        ASSERT_NE(shown, nullptr);
        auto* const window = static_cast<ProbeInspector*>(shown->inspector.get());
        ASSERT_NE(detail, nullptr);
        ASSERT_NE(window, nullptr);
        ASSERT_NE(detail, window);
        EXPECT_EQ(detail->focuses, 1) << "once for the arrival, not once a frame";

        EditorCommandEvent::Emit(EditorCommandIds::kEditUndo);

        EXPECT_EQ(window->commands.size(), 1u);
        EXPECT_EQ(detail->commands.size(), 1u);
        window->takesCommands = true;
        EditorCommandEvent::Emit(EditorCommandIds::kEditRedo);
        EXPECT_EQ(window->commands.size(), 2u);
        EXPECT_EQ(detail->commands.size(), 1u);

        ImGui::SetWindowFocus(shown->title.c_str());
        Settle(kBoard);
        ImGui::SetWindowFocus(kPanelWindow);
        Settle(kBoard);

        EXPECT_EQ(detail->focuses, 2);
    }

    TEST_F(AssetInspectorDetailTest, TheUsersAreReadOnlyWhenTheSectionIsOpenedAndForAnotherFileItIsClosedAgain) {
        Settle(kBoard);
        EXPECT_FALSE(Detail().referencesRead);
        EXPECT_TRUE(Detail().references.uses.empty());

        ClickItem(kBoard, "Used by");

        ASSERT_EQ(Detail().references.uses.size(), 1u);
        EXPECT_EQ(At(Detail().references.uses, 0).file, "config/GameConfig.xml");

        Settle(kClick);
        EXPECT_FALSE(Detail().referencesRead);
        Settle(kBoard);
        EXPECT_FALSE(Detail().referencesRead) << "choosing a file never reads the content";
    }

    TEST_F(AssetInspectorDetailTest, AChangeOfTheFileIsTakenInBeforeTheNextDraw) {
        Settle(kBoard);
        const ProbeInspector* const board = DetailProbe();
        ASSERT_NE(board, nullptr);

        _widget->GetHost().CheckFiles();
        Frame({});
        EXPECT_EQ(board->changes, 0) << "nothing is read for a detail that does not show";
        Frame({kBoard});

        EXPECT_EQ(board->changes, 1);

        RemoveFileIfPresent(_dir / kBoard);
        _widget->GetHost().CheckFiles();
        const int draws = board->draws;
        Frame({kBoard});

        EXPECT_TRUE(Detail().missing);
        EXPECT_EQ(board->draws, draws) << "a file that is gone is not drawn";
    }

    TEST_F(AssetInspectorDetailTest, AFileNoTypeTakesAndASceneFileHaveNoInspector) {
        Settle(kNotes);
        EXPECT_FALSE(Detail().inspector);
        EXPECT_EQ(Detail().file, _fileSystem.ResolvePath(kNotes));

        const AssetInspectorDetail& scene = _widget->GetHost().ShowDetail(PoolString::Intern(kBoard), AssetKind::Scene);

        EXPECT_FALSE(scene.inspector);
        EXPECT_EQ(_probes.made, 0);
    }

    TEST_F(AssetInspectorDetailTest, SteadyFramesWithADetailAllocateNothing) {
        Settle(kBoard);
        ClickItem(kBoard, "Used by");

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame({kBoard});
            }
        });
    }

}  // namespace BECore::Tests
