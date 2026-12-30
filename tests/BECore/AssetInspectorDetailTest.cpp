#include <BECore/AssetInspectorProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetBrowser/AssetDetail.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kPanelSize{300.0f, 600.0f};
        constexpr int kSteadyFrames = 8;
        constexpr const char* kPanelWindow = "files";
        constexpr const char* kOtherWindow = "other";
        constexpr const char* kBoard = "assets/board.png";
        constexpr const char* kClick = "assets/click.wav";
        /// Of a kind no type of any registry takes
        constexpr const char* kNotes = "assets/notes.json";

    }  // namespace

    /// The detail view of the widget, drawn into a window of the test's own as the Files panel draws it: in the frame, ahead of the widget's `Update`
    class AssetInspectorDetailTest : public ::testing::Test, public ImGuiHarness {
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

            StartImGui();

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
            StopImGui();
            RemoveDirectory(_dir);
        }

        /// The panel draws the details of `_shown`, one after the other, and then the widget updates
        void OnDraw() override {
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kPanelSize);
            if (ImGui::Begin(kPanelWindow)) {
                IAssetDetailView* const view = AssetDetailViewRegistry::GetInstance().Get();
                for (const char* const path : _shown) {
                    if (view != nullptr) {
                        view->DrawDetail(PoolString::Intern(path), KindOf(path));
                    }
                }
            }
            ImGui::End();
            _widget->Update();
        }

        /// A frame with the details of @p paths in the panel, as every frame after it has until the next call
        void Show(std::initializer_list<const char*> paths) {
            _shown.assign(paths.begin(), paths.end());
            Frame();
        }

        void SettleOn(const char* path) {
            _shown.assign(1, path);
            Settle();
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

        Path _dir;
        FileSystem _fileSystem;
        Vector<const char*> _shown;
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
        SettleOn(kBoard);
        const ProbeInspector* const board = DetailProbe();
        ASSERT_NE(board, nullptr);
        ASSERT_EQ(board->draws, kDefaultSettleFrames);
        ASSERT_EQ(board->hides, 0);

        // Drawn and replaced in one frame: the frame's draw data may name what it drew
        Show({kBoard, kClick});

        EXPECT_EQ(_probes.destroyed, 0);
        EXPECT_GT(board->hides, 0) << "it hears at once that it no longer shows";
        EXPECT_EQ(Detail().path.ToStringView(), kClick);

        Show({kClick});

        EXPECT_EQ(_probes.destroyed, 1);
        EXPECT_EQ(_probes.made, 2);
    }

    TEST_F(AssetInspectorDetailTest, ADetailThatIsNotDrawnIsHiddenAndKeptAndOneThatIsClosedIsDestroyed) {
        SettleOn(kBoard);
        const ProbeInspector* const board = DetailProbe();
        ASSERT_NE(board, nullptr);

        Show({});
        Show({});

        EXPECT_GT(board->hides, 0);
        EXPECT_EQ(_probes.destroyed, 0);
        SettleOn(kBoard);
        EXPECT_EQ(_probes.made, 1) << "the same inspector shows again";

        AssetDetailViewRegistry::GetInstance().Get()->CloseDetail();
        Show({});

        EXPECT_EQ(_widget->GetHost().GetDetail(), nullptr);
        EXPECT_EQ(_probes.destroyed, 1);
    }

    TEST_F(AssetInspectorDetailTest, TheInspectorHearsTheFocusOfTheDrawingWindowAndIsOfferedTheCommandsAfterTheWindows) {
        _widget->Open(kBoard);
        Show({});
        Show({});
        ImGui::SetWindowFocus(kPanelWindow);
        SettleOn(kBoard);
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
        SettleOn(kBoard);
        ImGui::SetWindowFocus(kPanelWindow);
        SettleOn(kBoard);

        EXPECT_EQ(detail->focuses, 2);
    }

    TEST_F(AssetInspectorDetailTest, TheUsersAreReadOnlyWhenTheSectionIsOpenedAndForAnotherFileItIsClosedAgain) {
        SettleOn(kBoard);
        EXPECT_FALSE(Detail().referencesRead);
        EXPECT_TRUE(Detail().references.uses.empty());

        Click("Used by");

        ASSERT_EQ(Detail().references.uses.size(), 1u);
        EXPECT_EQ(At(Detail().references.uses, 0).file, "config/GameConfig.xml");

        SettleOn(kClick);
        EXPECT_FALSE(Detail().referencesRead);
        SettleOn(kBoard);
        EXPECT_FALSE(Detail().referencesRead) << "choosing a file never reads the content";
    }

    TEST_F(AssetInspectorDetailTest, AChangeOfTheFileIsTakenInBeforeTheNextDraw) {
        SettleOn(kBoard);
        const ProbeInspector* const board = DetailProbe();
        ASSERT_NE(board, nullptr);

        _widget->GetHost().CheckFiles();
        Show({});
        EXPECT_EQ(board->changes, 0) << "nothing is read for a detail that does not show";
        Show({kBoard});

        EXPECT_EQ(board->changes, 1);

        RemoveFileIfPresent(_dir / kBoard);
        _widget->GetHost().CheckFiles();
        const int draws = board->draws;
        Show({kBoard});

        EXPECT_TRUE(Detail().missing);
        EXPECT_EQ(board->draws, draws) << "a file that is gone is not drawn";
    }

    TEST_F(AssetInspectorDetailTest, AFileNoTypeTakesAndASceneFileHaveNoInspector) {
        SettleOn(kNotes);
        EXPECT_FALSE(Detail().inspector);
        EXPECT_EQ(Detail().file, _fileSystem.ResolvePath(kNotes));

        const AssetInspectorDetail& scene = _widget->GetHost().ShowDetail(PoolString::Intern(kBoard), AssetKind::Scene);

        EXPECT_FALSE(scene.inspector);
        EXPECT_EQ(_probes.made, 0);
    }

    TEST_F(AssetInspectorDetailTest, SteadyFramesWithADetailAllocateNothing) {
        SettleOn(kBoard);
        Click("Used by");

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Show({kBoard});
            }
        });
    }

}  // namespace BECore::Tests
