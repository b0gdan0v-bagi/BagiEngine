#include <BECore/Config/ConfigManager.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/SceneEditor/SceneDialogEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr StringView kSaveLayoutAsset = "EditorDialogsPanel";
        constexpr StringView kSceneDialogsAsset = "SceneDialogsPanel";
        constexpr StringView kTypedName = "Wide";
        constexpr StringView kSceneNodes = R"(<node name="Parent"/>)";
        constexpr StringView kComponentSuffix = "Component";
        constexpr StringView kDialogTitle = "Add Component";
        constexpr Array<StringView, 2> kShippedAssets = {kSaveLayoutAsset, kSceneDialogsAsset};

        Path ShippedFile(StringView asset) {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / Path(Format("{}.xml", asset));
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

    }  // namespace

    /// The shipped dialog assets (`window="Dialogs"`) hosted by a real `AssetPanelWidget` over their real models and a fake editor host, in an ImGui context with no backend,
    /// found and driven by the labels of `ImGuiItemIndex` with the mouse and the keyboard of ImGui
    class DialogsAssetTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("dialogs_asset_config");
            _settingsDir = TestTempDirectory("dialogs_asset_settings");
            MakeEmptyDirectory(_dir);
            MakeEmptyDirectory(_settingsDir);
            // The manager lists the folder once, so the files are there before it starts
            for (const StringView asset : kShippedAssets) {
                WriteFile(_dir / Path(Format("{}.xml", asset)), ReadFile(ShippedFile(asset)));
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _host.emplace(_settingsDir);
            _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*_host);

            StartImGui({.displaySize = kDisplaySize, .configFlags = ImGuiConfigFlags_NavEnableKeyboard});
        }

        void TearDown() override {
            _widgets.clear();
            StopImGui();
            _hostHandle.Reset();
            _host.reset();
            EngineEnvironment::UseSceneManager({});
            _sceneManager.Reset();
            RemoveDirectory(_dir);
            RemoveDirectory(_settingsDir);
        }

        /// A scene `Main` with one node `Parent`, made the active scene of `CoreManager`
        void UseScene() {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(SceneConfigText(kSceneNodes)));
            _sceneManager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _sceneManager->Initialize();
            EngineEnvironment::UseSceneManager(_sceneManager);
            _sceneManager->SetActiveScene("Main"_intern);
            _scene = &Require(_sceneManager->GetActiveScene());
            _parent = &Require(FindNodeBelow(_scene->GetRootNode(), "Parent"));
        }

        /// Hosts the shipped asset @p asset, copied into the config folder of the test
        void Start(StringView asset) {
            IntrusivePtr<AssetPanelWidget> widget = New<AssetPanelWidget>();
            widget->SetConfigManager(_manager);
            widget->SetAsset(asset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(asset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(widget->Initialize(*deserializer));
            ASSERT_TRUE(widget->GetHolder().Issues().empty());
            _widgets.push_back(widget);
            Settle();
        }

        void OnDraw() override {
            for (const IntrusivePtr<AssetPanelWidget>& widget : _widgets) {
                widget->Update();
            }
        }

        /// The first row of the Add Component list in view: a class name ends in `Component`, the dialog's own title is the only other label with it
        const ImGuiItemRecord* FindFirstComponentRow() {
            const Vector<const ImGuiItemRecord*> rows = Matching([](const ImGuiItemRecord& item) { return LabelHolds(item, kComponentSuffix) && !LabelHolds(item, kDialogTitle); });
            return rows.empty() ? nullptr : rows.front();
        }

        Path _dir;
        Path _settingsDir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _hostHandle;
        Vector<IntrusivePtr<AssetPanelWidget>> _widgets;
        IntrusivePtr<SceneManager> _sceneManager;
        Scene* _scene = nullptr;
        SceneNode* _parent = nullptr;
    };

    TEST_F(DialogsAssetTest, TheSaveLayoutCommandOpensTheDialogAndTheSaveButtonStoresTheTypedName) {
        ASSERT_NO_FATAL_FAILURE(Start(kSaveLayoutAsset));
        EXPECT_FALSE(Shows("Cancel")) << "the host draws no window of its own and no dialog while nothing opened it";

        EditorCommandEvent::Emit(EditorCommandIds::kViewSaveLayout);
        Settle();
        ASSERT_TRUE(Shows("Cancel"));
        const ImGuiItemRecord* save = Find("Save");
        ASSERT_NE(save, nullptr);

        // The field has the focus at once: typing needs no click, and an empty name cannot be saved yet
        Type(kTypedName.data());
        ASSERT_NO_FATAL_FAILURE(Click("Save"));

        EXPECT_TRUE(_host->layouts->Exists(kTypedName));
        EXPECT_FALSE(Shows("Cancel")) << "a saved dialog closes";
    }

    TEST_F(DialogsAssetTest, EnterSavesAndEscClosesAndTheDialogOpensAgainAfterBoth) {
        ASSERT_NO_FATAL_FAILURE(Start(kSaveLayoutAsset));

        EditorCommandEvent::Emit(EditorCommandIds::kViewSaveLayout);
        Settle();
        PressKey(ImGuiKey_Escape);
        EXPECT_FALSE(Shows("Cancel"));
        EXPECT_TRUE(_host->layouts->List().empty());

        EditorCommandEvent::Emit(EditorCommandIds::kViewSaveLayout);
        Settle();
        ASSERT_TRUE(Shows("Cancel"));
        Type(kTypedName.data());
        PressKey(ImGuiKey_Enter);

        EXPECT_TRUE(_host->layouts->Exists(kTypedName));
        EXPECT_FALSE(Shows("Cancel"));
    }

    TEST_F(DialogsAssetTest, AnExistingNameShowsOverwriteAndEnterDoesNotReplaceIt) {
        ASSERT_TRUE(_host->layouts->Save(kTypedName, "an older layout"));
        ASSERT_NO_FATAL_FAILURE(Start(kSaveLayoutAsset));
        EditorCommandEvent::Emit(EditorCommandIds::kViewSaveLayout);
        Settle();
        Type(kTypedName.data());

        EXPECT_TRUE(Shows("Overwrite"));
        PressKey(ImGuiKey_Enter);
        EXPECT_TRUE(Shows("Cancel"));
        EXPECT_EQ(_host->layouts->Load(kTypedName).value(), "an older layout");

        ASSERT_NO_FATAL_FAILURE(Click("Overwrite"));
        EXPECT_FALSE(Shows("Cancel"));
        EXPECT_EQ(_host->layouts->Load(kTypedName).value(), kProbeLayoutText);
    }

    TEST_F(DialogsAssetTest, TheAddNodeRequestOpensTheDialogAndOkAddsTheNodeUnderTheParent) {
        ASSERT_NO_FATAL_FAILURE(UseScene());
        ASSERT_NO_FATAL_FAILURE(Start(kSceneDialogsAsset));
        EXPECT_FALSE(Shows("Cancel"));

        SceneAddNodeRequestEvent::Emit(_scene, _parent);
        Settle();
        ASSERT_TRUE(Shows("Cancel"));
        Type(kTypedName.data());
        ASSERT_NO_FATAL_FAILURE(Click("OK"));

        ASSERT_EQ(_parent->GetChildren().size(), 1u);
        EXPECT_TRUE(Contains(_parent->GetChildren()[0]->GetName().ToStringView(), kTypedName)) << "typed into the field that held the default name";
        EXPECT_FALSE(Shows("Cancel"));
    }

    TEST_F(DialogsAssetTest, AClickOnAComponentRowAddsOneComponentToTheNode) {
        ASSERT_NO_FATAL_FAILURE(UseScene());
        ASSERT_NO_FATAL_FAILURE(Start(kSceneDialogsAsset));

        SceneAddComponentRequestEvent::Emit(_scene, _parent);
        Settle();
        const ImGuiItemRecord* const row = FindFirstComponentRow();
        ASSERT_NE(row, nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickItem(*row));

        EXPECT_EQ(_parent->GetComponents().size(), 1u);
        EXPECT_FALSE(Shows("Cancel"));
    }

    TEST_F(DialogsAssetTest, EscClosesTheAddComponentDialogAndItOpensAgain) {
        ASSERT_NO_FATAL_FAILURE(UseScene());
        ASSERT_NO_FATAL_FAILURE(Start(kSceneDialogsAsset));

        SceneAddComponentRequestEvent::Emit(_scene, _parent);
        Settle();
        ASSERT_TRUE(Shows("Cancel"));
        PressKey(ImGuiKey_Escape);
        EXPECT_FALSE(Shows("Cancel"));

        SceneAddComponentRequestEvent::Emit(_scene, _parent);
        Settle();
        EXPECT_TRUE(Shows("Cancel"));
    }

}  // namespace BECore::Tests
