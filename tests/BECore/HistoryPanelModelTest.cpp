// The History panel: its model over the undo target (the process-wide scene edit history, a config of the Config Editor), and the shipped
// HistoryPanel.xml in an ImGui context with no backend.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FakeControlEndpoint.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorHost.h>
#include <Widgets/AssetInspector/ConfigAssetInspector.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/HistoryPanelModel.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/RemoteEditor/RemoteSession.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 8;
        constexpr StringView kPanelConfigName = "HistoryPanel";
        constexpr StringView kAddress = "ws://127.0.0.1:8765";
        const PoolString kTextConfig = "HistoryTextConfig"_intern;

    }  // namespace

    class HistoryPanelModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            History().Clear();
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(SceneConfigText(R"(<node name="A"/>)").c_str()));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            _model = New<HistoryPanelModel>();
        }

        void TearDown() override {
            _model.Reset();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            History().Clear();
        }

        static SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        Scene& ActiveScene() {
            return Require(_manager->GetActiveScene());
        }

        /// The only authored node of the scene, whatever its name is by now
        SceneNode& Node() {
            return Require(ActiveScene().GetRootNode().GetChildren().front().Get());
        }

        /// Two steps: the node is renamed to "First", then to "Second"
        void RenameTwice() {
            ASSERT_TRUE(History().RenameNode(ActiveScene(), Node(), "First"_intern));
            ASSERT_TRUE(History().RenameNode(ActiveScene(), Node(), "Second"_intern));
            _model->Update();
        }

        bool Jump(StringView argument) {
            const bool owned = _model->RunCommand(EditorCommandIds::kHistoryJump.View(), argument);
            _model->Update();
            return owned;
        }

        const HistoryRow& Row(size_t index) const {
            return _model->GetView().rows.at(index);
        }

        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<HistoryPanelModel> _model;
    };

    TEST_F(HistoryPanelModelTest, TheRowsAreTheStatesOldestFirstWithTheCurrentAndTheUndoneOnesMarked) {
        _model->Update();
        EXPECT_FALSE(_model->GetView().hasRows);
        EXPECT_TRUE(_model->GetView().rows.empty());

        ASSERT_NO_FATAL_FAILURE(RenameTwice());

        ASSERT_TRUE(_model->GetView().hasRows);
        ASSERT_EQ(_model->GetView().rows.size(), 3u) << "a row per step and one for the state ahead of the oldest";
        EXPECT_EQ(Row(1).label, History().GetSteps().GetLabel(0));
        EXPECT_EQ(Row(2).label, History().GetSteps().GetLabel(1));
        EXPECT_EQ(Row(0).position, "0");
        EXPECT_EQ(Row(2).position, "2");
        EXPECT_TRUE(Row(1).mark.empty());
        EXPECT_EQ(Row(2).mark, "Current");
        EXPECT_FALSE(Row(2).canJump);
        EXPECT_TRUE(Row(0).canJump);

        History().Undo(ActiveScene());
        _model->Update();

        EXPECT_EQ(Row(1).mark, "Current");
        EXPECT_EQ(Row(1).style, PanelTextStyle::Normal);
        EXPECT_EQ(Row(2).mark, "Undone");
        EXPECT_EQ(Row(2).style, PanelTextStyle::Disabled);
        EXPECT_TRUE(Row(2).canJump);
    }

    TEST_F(HistoryPanelModelTest, AJumpToARowsPositionTakesTheSceneThereBothWays) {
        ASSERT_NO_FATAL_FAILURE(RenameTwice());

        EXPECT_TRUE(Jump(Row(0).position));

        EXPECT_EQ(Node().GetName(), "A"_intern);
        EXPECT_EQ(Row(0).mark, "Current");
        EXPECT_FALSE(History().IsDirty());

        EXPECT_TRUE(Jump(Row(2).position));

        EXPECT_EQ(Node().GetName(), "Second"_intern);
        EXPECT_EQ(Row(2).mark, "Current");
    }

    TEST_F(HistoryPanelModelTest, AnArgumentThatIsNoPositionOfTheHistoryChangesNothing) {
        ASSERT_NO_FATAL_FAILURE(RenameTwice());

        for (const StringView argument : {"", "A", "-1", "3"}) {
            EXPECT_TRUE(Jump(argument));
            EXPECT_EQ(History().GetSteps().GetPosition(), 2u) << String(argument).c_str();
        }
        EXPECT_FALSE(_model->RunCommand(EditorCommandIds::kViewHistory.View(), "0"));
    }

    TEST_F(HistoryPanelModelTest, InRemoteModeNoRowJumpsAndTheCommandLeavesTheLocalSceneAsItIs) {
        ASSERT_NO_FATAL_FAILURE(RenameTwice());
        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession session(endpoint.Factory());
        const RemoteSessionHandle handle = RemoteSessionRegistry::GetInstance().Register(session);
        ASSERT_TRUE(session.Attach(kAddress).has_value());

        EXPECT_TRUE(Jump("0"));

        EXPECT_EQ(Node().GetName(), "Second"_intern);
        for (const HistoryRow& row : _model->GetView().rows) {
            EXPECT_FALSE(row.canJump) << row.label.c_str();
        }

        session.Detach();
        _model->Update();
        EXPECT_TRUE(Row(0).canJump);
    }

    TEST_F(HistoryPanelModelTest, AnUpdateWithNothingNewAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(RenameTwice());

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                _model->Update();
            }
        });
    }

    /// The model beside the config editor's model and a window of its asset, over a config of a temporary folder
    class HistoryPanelModelConfigTest : public HistoryPanelModelTest {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(HistoryPanelModelTest::SetUp());
            _dir = TestTempDirectory("history_config_panel");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / "HistoryTextConfig.xml", "<HistoryTextConfig value=\"one\"/>\n");
            ASSERT_TRUE(_configFiles.Mount(MountPoints::config, _dir));
            _configs.Initialize();
            _editor = New<ConfigEditorPanelModel>();
            _editor->Initialize();
            _editor->UseConfigManager(&_configs);
            _editor->SelectConfig(kTextConfig);
            _window = MakeUnique<ConfigAssetInspector>(AssetInspectorContext{"config/HistoryTextConfig.xml"_intern, AssetKind::Config, _configFiles, CoreManager::GetContentDocuments(), _host});
        }

        void TearDown() override {
            _window.reset();
            _editor.Reset();
            RemoveDirectory(_dir);
            HistoryPanelModelTest::TearDown();
        }

        Path _dir;
        FileSystem _configFiles;
        ConfigManager _configs{_configFiles};
        IntrusivePtr<ConfigEditorPanelModel> _editor;
        AssetInspectorHost _host;
        UniquePtr<ConfigAssetInspector> _window;
    };

    TEST_F(HistoryPanelModelConfigTest, TheRowsAreThoseOfTheUndoTargetAndFollowItThereAndBack) {
        ASSERT_NO_FATAL_FAILURE(RenameTwice());
        _editor->StageText(ConfigTextAddress{{}, "value", 0}, "two");
        _model->Update();
        const ConfigDocumentSession* const session = _editor->GetStore().GetSelected();
        ASSERT_NE(session, nullptr);
        const String sceneLine = Format("Steps of {}", ActiveScene().GetName().ToStringView());
        ASSERT_EQ(_model->GetView().rows.size(), 3u) << "the scene is the target until the config takes it";
        EXPECT_EQ(_model->GetView().document, sceneLine);

        _window->OnFocusGained();
        _model->Update();

        EXPECT_EQ(_model->GetView().document, "Steps of HistoryTextConfig");
        ASSERT_EQ(_model->GetView().rows.size(), 2u);
        EXPECT_EQ(Row(1).label, session->GetHistory().GetLabel(0));
        EXPECT_EQ(Row(1).mark, "Current");

        EXPECT_TRUE(Jump(Row(0).position));

        EXPECT_EQ(session->GetHistory().GetPosition(), 0u);
        EXPECT_TRUE(_editor->GetStagedChanges().IsEmpty());
        EXPECT_EQ(Row(0).mark, "Current");
        EXPECT_EQ(History().GetSteps().GetPosition(), 2u) << "the scene is left as it is";

        _window->OnHidden();
        _model->Update();
        EXPECT_EQ(_model->GetView().document, sceneLine);
        ASSERT_EQ(_model->GetView().rows.size(), 3u);
        EXPECT_EQ(Row(2).mark, "Current");
    }

    TEST_F(HistoryPanelModelConfigTest, AnUpdateOverAConfigWithNothingNewAllocatesNothing) {
        _editor->StageText(ConfigTextAddress{{}, "value", 0}, "two");
        _window->OnFocusGained();
        _model->Update();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                _model->Update();
            }
        });
    }

    /// The shipped asset hosted by a real `AssetPanelWidget`, which finds the model by the name the file says
    class HistoryPanelModelAssetTest : public HistoryPanelModelTest {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(HistoryPanelModelTest::SetUp());
            _dir = TestTempDirectory("history_asset_panel");
            MakeEmptyDirectory(_dir);
            const Path shipped = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "HistoryPanel.xml";
            WriteFile(_dir / "HistoryPanel.xml", ReadFile(shipped));
            ASSERT_TRUE(_configFiles.Mount(MountPoints::config, _dir));
            _config.Initialize();

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_config);
            _widget->SetAsset(kPanelConfigName);
            const UniquePtr<IDeserializer> deserializer = _config.CreateDeserializer(PoolString::Intern(kPanelConfigName));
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
            RemoveDirectory(_dir);
            HistoryPanelModelTest::TearDown();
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

        /// The jump buttons of the table, in the order of the rows
        Vector<ImGuiItemRecord> JumpButtons() {
            Vector<ImGuiItemRecord> buttons;
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).find("##jump") != StringView::npos) {
                    buttons.push_back(item);
                }
            }
            return buttons;
        }

        void ClickAt(const ImGuiItemRecord& item) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(item.CenterX(), item.CenterY());
            Frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            Frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            Settle();
        }

        Path _dir;
        FileSystem _configFiles;
        ConfigManager _config{_configFiles};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(HistoryPanelModelAssetTest, TheButtonOfARowJumpsThereOnlyWhileThePanelIsOpen) {
        ASSERT_NO_FATAL_FAILURE(RenameTwice());
        Settle();
        EXPECT_TRUE(JumpButtons().empty()) << "hidden until its command";
        EditorCommandEvent::Emit(EditorCommandIds::kHistoryJump, String("0"));
        EXPECT_EQ(History().GetSteps().GetPosition(), 2u);

        EditorCommandEvent::Emit(EditorCommandIds::kViewHistory);
        Settle();
        const Vector<ImGuiItemRecord> buttons = JumpButtons();
        ASSERT_EQ(buttons.size(), 3u);
        ClickAt(buttons.front());

        EXPECT_EQ(History().GetSteps().GetPosition(), 0u);
        EXPECT_EQ(Node().GetName(), "A"_intern);
    }

}  // namespace BECore::Tests
