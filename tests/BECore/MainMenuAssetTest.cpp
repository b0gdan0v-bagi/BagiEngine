#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/ReleaseServicesProbe.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/TestAppDocument.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/AllocCheck.h>
#include <Common/AppFakeUpdate.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/PanelTreeHelpers.h>
#include <Common/Printers.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorChordText.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr int kSteadyFrames = 10;
        constexpr StringView kAsset = "MainMenuPanel";
        constexpr const char* kHostName = "##Host";
        constexpr StringView kAlpha = "Alpha";
        constexpr StringView kBeta = "Beta";
        constexpr StringView kPauseId = "play.pause";

        /// The commands a panel's subscriber would see, with their arguments
        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            [[nodiscard]] size_t Count(PoolString id) const {
                size_t count = 0;
                for (const EditorCommandEvent& seen : events) {
                    count += seen.commandId == id ? 1 : 0;
                }
                return count;
            }

            Vector<EditorCommandEvent> events;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                events.push_back(event);
            }
        };

        /// The menu of each command category: its element id in the shipped asset
        struct CategoryMenu {
            EditorCommandCategory category;
            StringView id;
        };

        constexpr CategoryMenu kCategoryMenus[] = {
            {EditorCommandCategory::File, "file"},     {EditorCommandCategory::Edit, "edit"},   {EditorCommandCategory::Scene, "scene"},
            {EditorCommandCategory::Assets, "assets"}, {EditorCommandCategory::App, "app"},     {EditorCommandCategory::Agents, "agents"},
            {EditorCommandCategory::Build, "build"},   {EditorCommandCategory::Tools, "tools"}, {EditorCommandCategory::View, "view"},
        };

        Path ShippedFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "MainMenuPanel.xml";
        }

    }  // namespace

    /// The shipped menu asset hosted by a real `AssetPanelWidget` over its real models and a fake editor host, drawn into the menu bar of a host window, which
    /// stands in for the popup of the toolbar's menu button; items are found by the labels of `ImGuiItemIndex` and clicked with the mouse
    class MainMenuAssetTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetSceneEditHistory().Clear();
            _dir = TestTempDirectory("main_menu_config");
            _settingsDir = TestTempDirectory("main_menu_settings");
            MakeEmptyDirectory(_dir);
            MakeEmptyDirectory(_settingsDir);
            WriteFile(_dir / "MainMenuPanel.xml", ReadFile(ShippedFile()));
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _host.emplace(_settingsDir);
            _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*_host);

            StartImGui({.displaySize = kDisplaySize});
        }

        void TearDown() override {
            _widget.Reset();
            AppDocuments::DestroyInstance();
            AppUpdater::DestroyInstance();
            ReleaseCheck::DestroyInstance();
            StopImGui();
            _hostHandle.Reset();
            _host.reset();
            CoreManager::GetSceneEditHistory().Clear();
            RemoveDirectory(_dir);
            RemoveDirectory(_settingsDir);
        }

        /// Hosts the shipped asset; a test that skips it plays an app whose `WidgetsConfig.xml` lacks the line
        void StartWidget() {
            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kAsset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kAsset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            for (const PanelIssue& issue : _widget->GetHolder().Issues()) {
                ADD_FAILURE() << issue.where.c_str() << ": " << issue.message.c_str();
            }
            ASSERT_TRUE(_widget->GetHolder().Issues().empty());
            Settle();
        }

        void SaveLayout(StringView name) {
            ASSERT_TRUE(_host->layouts->Save(name, kProbeLayoutText).has_value());
        }

        /// A frame in the editor's order: the widget updates its models before anything draws the bar
        void OnDraw() override {
            if (_widget) {
                _widget->Update();
            }
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kDisplaySize);
            constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_MenuBar;
            if (ImGui::Begin(kHostName, nullptr, hostFlags)) {
                if (ImGui::BeginMenuBar()) {
                    PanelBarsRegistry::Draw(kAsset);
                    ImGui::EndMenuBar();
                }
            }
            ImGui::End();
        }

        /// The text the bar and its open menus draw in one more frame: a text of a menu is no item of the index
        String DrawnText() {
            String drawn;
            Frame(&drawn);
            return drawn;
        }

        /// The visible item whose label has the element id @p id
        const ImGuiItemRecord* FindElement(StringView id) const {
            return ImGuiHarness::Find("###{}"_format(id));
        }

        /// The visible item of a row of a `PanelMenuItems`, whose label is the row's text
        const ImGuiItemRecord* FindRow(StringView text) const {
            return Only([text](const ImGuiItemRecord& item) { return item.MatchesLabel(text); }, text);
        }

        void ClickFound(const ImGuiItemRecord* item) {
            ASSERT_NE(item, nullptr);
            ClickItem(*item);
        }

        void ClickElement(StringView id) {
            const ImGuiItemRecord* item = FindElement(id);
            ASSERT_NE(item, nullptr) << String(id.data(), id.size()).c_str();
            ClickItem(*item);
        }

        /// A click on the title of the menu @p id in the bar; rows of an open menu may carry the same id
        void ClickTitle(StringView id) {
            const String link = "###{}"_format(id);
            const ImGuiItemRecord* const item = Only([&link](const ImGuiItemRecord& record) { return LabelHolds(record, link) && record.window == kHostName; }, link);
            ASSERT_NE(item, nullptr) << String(id.data(), id.size()).c_str();
            ClickItem(*item);
        }

        /// Opens View and then its submenu @p submenu, the way a user does
        void OpenLayoutMenu(StringView submenu) {
            ASSERT_NO_FATAL_FAILURE(ClickTitle("view"));
            ASSERT_NO_FATAL_FAILURE(ClickElement(submenu));
        }

        Path _dir;
        Path _settingsDir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _hostHandle;
        IntrusivePtr<AssetPanelWidget> _widget;
        CommandRecorder _commands;
    };

    TEST_F(MainMenuAssetTest, TheMenusAreTitlesInTheBarAndQuitRunsItsCommandAfterFileOpens) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_NE(FindElement("file"), nullptr);
        EXPECT_NE(FindElement("edit"), nullptr);
        for (const CategoryMenu& menu : kCategoryMenus) {
            EXPECT_NE(FindElement(menu.id), nullptr) << String(menu.id.data(), menu.id.size()).c_str();
        }
        EXPECT_EQ(FindElement("quit"), nullptr) << "a closed menu draws no items";

        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));
        ASSERT_NE(FindElement("quit"), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickElement("quit"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kFileQuit), 1u);
    }

    TEST_F(MainMenuAssetTest, TheFileMenuOffersExportChangesAndDiscardMyEditsBeforeQuitInABrowser) {
        const ScopedEditorHost host(EditorHostKind::Browser);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));

        const ImGuiItemRecord* exportEdits = FindElement("exportEdits");
        const ImGuiItemRecord* discard = FindElement("discardEdits");
        const ImGuiItemRecord* quit = FindElement("quit");
        ASSERT_NE(exportEdits, nullptr);
        ASSERT_NE(discard, nullptr);
        ASSERT_NE(quit, nullptr);
        EXPECT_LT(exportEdits->minY, discard->minY);
        EXPECT_LT(discard->minY, quit->minY);
        ASSERT_NO_FATAL_FAILURE(ClickElement("exportEdits"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditLayerExport), 1u);
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("discardEdits"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditLayerDiscard), 1u);
    }

    TEST_F(MainMenuAssetTest, TheFileMenuOffersOpenProjectBesideNewAppWhereTheProgramHasTemplates) {
        const ScopedProjectTemplates templates(true);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));
        EXPECT_NE(FindElement("newApp"), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickElement("openProject"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kProjectOpen), 1u);
    }

    TEST_F(MainMenuAssetTest, ADesktopFileMenuHasNoPageLayerToExportOrDiscard) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));

        EXPECT_NE(FindElement("quit"), nullptr);
        EXPECT_EQ(FindElement("discardEdits"), nullptr);
        EXPECT_EQ(FindElement("exportEdits"), nullptr);
    }

    TEST_F(MainMenuAssetTest, TheFileMenuOfAPackageThatCannotMakeAnAppOffersTheEditorThatCan) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedProjectTemplates templates(false);
        const ScopedSealedPackage sealed(true);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));

        EXPECT_NE(FindElement("getEditor"), nullptr);
        EXPECT_EQ(FindElement("newApp"), nullptr);
    }

    TEST_F(MainMenuAssetTest, AProgramThatMakesAppsOffersNoDownloadOfAnEditor) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedProjectTemplates templates(true);
        const ScopedSealedPackage sealed(true);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));

        EXPECT_NE(FindElement("quit"), nullptr);
        EXPECT_EQ(FindElement("getEditor"), nullptr);
    }

    TEST_F(MainMenuAssetTest, TheFileMenuOffersDocumentsOnlyWithAKindAndSaveAndCloseOnlyWithOneOpen) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));
        EXPECT_EQ(FindElement("openDocument"), nullptr);
        EXPECT_EQ(FindElement("saveDocument"), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));

        IntrusivePtr<TestAppDocument> added = New<TestAppDocument>("number"_intern);
        TestAppDocument& document = *added;
        document.files[String("first")] = 1;
        ASSERT_TRUE(AppDocuments::GetInstance().Add(std::move(added)));
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("saveDocument"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kDocumentSave), 0u) << "nothing is open";
        ASSERT_NO_FATAL_FAILURE(ClickElement("openDocument"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kDocumentBrowse), 1u);

        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(document, "first").has_value());
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickTitle("file"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("closeDocument"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kDocumentClose), 1u);
    }

    TEST_F(MainMenuAssetTest, TheUpdateMenuIsThereOnlyWithANewerReleaseAndOpensItsPage) {
        ProbeReleaseServices& services = FreshReleaseCheck();
        ReleaseSettings release;
        release.url = "https://releases.example/latest.json";
        ReleaseCheck::GetInstance().Start(release);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_EQ(FindElement("release"), nullptr);

        services.answer = String(R"({"version": "999.0.0", "url": "https://releases.example/download"})");
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickElement("release"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("openRelease"));
        EXPECT_EQ(services.opened.size(), 1u);
    }

    TEST_F(MainMenuAssetTest, TheUpdateMenuOffersTheNextStepOfTheUpdate) {
        const TestTempFolder folder{"menu_update"};
        FakeUpdateWorld world;
        world.app = Path(folder.PathOf("Editor.app"));
        world.sessionFile = Path(folder.PathOf("session.txt"));
        AppUpdater::GetInstance().SetServices(MakeUnique<FakeAppUpdateServices>(world));
        ProbeReleaseServices& services = FreshReleaseCheck();
        ReleaseSettings release;
        release.url = kUpdateAddress;
        release.build = 1;
        ReleaseCheck::GetInstance().Start(release);
        services.answer = Format(R"({{"version": "999.0.0", "url": "{}", "build": 2}})", kUpdatePage);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        const auto settleUntil = [this](AppUpdateState state) {
            WaitUntil([&] {
                Settle();
                return AppUpdater::GetInstance().GetState() == state;
            });
            Settle();
            return AppUpdater::GetInstance().GetState() == state;
        };

        ASSERT_TRUE(settleUntil(AppUpdateState::NeedsSignIn));
        ASSERT_NO_FATAL_FAILURE(ClickElement("release"));
        EXPECT_NE(FindElement("openRelease"), nullptr);
        EXPECT_EQ(FindElement("updateApp"), nullptr);
        EXPECT_EQ(FindElement("cancelUpdate"), nullptr);

        world.hold = true;
        ASSERT_NO_FATAL_FAILURE(ClickElement("signInToUpdate"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("release"));
        EXPECT_EQ(FindElement("signInToUpdate"), nullptr);
        EXPECT_NE(FindElement("openRelease"), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickElement("cancelUpdate"));
        ASSERT_TRUE(settleUntil(AppUpdateState::NeedsSignIn));

        world.hold = false;
        ASSERT_NO_FATAL_FAILURE(ClickElement("release"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("signInToUpdate"));
        ASSERT_TRUE(settleUntil(AppUpdateState::Ready));
        ASSERT_NO_FATAL_FAILURE(ClickElement("release"));
        EXPECT_NE(FindElement("updateApp"), nullptr);
        EXPECT_EQ(FindElement("signInToUpdate"), nullptr);
    }

    TEST_F(MainMenuAssetTest, ACategoryMenuListsItsExplicitItemsAndThenTheRowsOfTheTableInTheOrderOfTheTable) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        for (const CategoryMenu& menu : kCategoryMenus) {
            ASSERT_NO_FATAL_FAILURE(ClickTitle(menu.id));
            float previous = -1.0f;
            size_t listed = 0;
            for (const EditorCommand& command : GetEditorCommands()) {
                if (!command.inMenu || command.category != menu.category) {
                    continue;
                }
                const ImGuiItemRecord* row = FindRow(command.title);
                ASSERT_NE(row, nullptr) << String(command.title).c_str();
                EXPECT_GT(row->minY, previous) << String(command.title).c_str() << " is out of the table's order";
                previous = row->minY;
                ++listed;
            }
            if (menu.category == EditorCommandCategory::App) {
                const ImGuiItemRecord* step = FindElement("step");
                ASSERT_NE(step, nullptr);
                EXPECT_LT(step->minY, previous) << "the explicit items come before the rows of the table";
            }
            if (menu.category == EditorCommandCategory::Scene) {
                EXPECT_GT(listed, 0u);
            }
            ASSERT_NO_FATAL_FAILURE(ClickTitle(menu.id));
        }
    }

    TEST_F(MainMenuAssetTest, EveryRowOfTheTableThatBelongsInAMenuIsInTheMenuOfItsCategoryAndInNoOther) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        for (const CategoryMenu& menu : kCategoryMenus) {
            ASSERT_NO_FATAL_FAILURE(ClickTitle(menu.id));
            for (const EditorCommand& command : GetEditorCommands()) {
                if (!command.inMenu) {
                    continue;
                }
                const bool expected = command.category == menu.category && IsEditorCommandAvailable(command.id.ToStringView());
                EXPECT_EQ(FindRow(command.title) != nullptr, expected) << String(command.title).c_str() << " in the menu " << String(menu.id.data(), menu.id.size()).c_str();
            }
            ASSERT_NO_FATAL_FAILURE(ClickTitle(menu.id));
        }
    }

    TEST_F(MainMenuAssetTest, NoRowThatTheMenusListByThemselvesIsAlsoAnExplicitItemOfTheAsset) {
        const PanelLoadResult loaded = LoadPanelAsset(ReadFile(ShippedFile()));
        ASSERT_TRUE(loaded.asset);
        Vector<String> explicitCommands;
        CollectExplicitCommands(loaded.asset->elements, explicitCommands);
        ASSERT_FALSE(explicitCommands.empty());
        for (const EditorCommand& command : GetEditorCommands()) {
            if (command.inMenu) {
                EXPECT_TRUE(std::ranges::find(explicitCommands, String(command.id.ToStringView())) == explicitCommands.end()) << command.id.CStr() << " would be in its menu twice";
            }
        }
    }

    TEST_F(MainMenuAssetTest, TheViewMenuHoldsThePaletteAndThePreferencesAndTheLayoutItemsInThatOrderAndNoPanel) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("view"));

        float previous = -1.0f;
        for (const StringView id : {"commandPalette", "preferences", "layouts", "saveLayout", "deleteLayout", "resetLayout", "layoutKind"}) {
            const ImGuiItemRecord* item = FindElement(id);
            ASSERT_NE(item, nullptr) << String(id.data(), id.size()).c_str();
            EXPECT_GT(item->minY, previous) << String(id.data(), id.size()).c_str();
            previous = item->minY;
        }
        for (const EditorCommand& command : GetEditorCommands()) {
            if (command.inMenu && command.category != EditorCommandCategory::View) {
                EXPECT_EQ(FindRow(command.title), nullptr) << String(command.title).c_str() << " is not a View item";
            }
        }
    }

    TEST_F(MainMenuAssetTest, TheEditMenuTakesBackAndRepeatsOnlyWhatTheHistoryHoldsAndOpensItsPanel) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(SceneConfigText("").c_str()));
        const IntrusivePtr<SceneManager> scenes = LoadTestScenes(deserializer);
        scenes->Initialize();
        Scene* const scene = scenes->GetActiveScene();
        ASSERT_NE(scene, nullptr);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickElement("edit"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("undo"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditUndo), 0u) << "a disabled item gives no click";

        // The click left the menu open
        ASSERT_TRUE(CoreManager::GetSceneEditHistory().AddNode(*scene, "Added"_intern));
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickElement("redo"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditRedo), 0u);
        ASSERT_NO_FATAL_FAILURE(ClickElement("undo"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditUndo), 1u);

        // Nothing here answers the command, so the step is taken back by hand
        CoreManager::GetSceneEditHistory().Undo(*scene);
        ASSERT_NO_FATAL_FAILURE(ClickElement("edit"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("redo"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditRedo), 1u);

        ASSERT_NO_FATAL_FAILURE(ClickElement("edit"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("history"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewHistory), 1u);
    }

    TEST_F(MainMenuAssetTest, TheSceneMenuOpensTheScenesPanel) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("scene"));
        ASSERT_NO_FATAL_FAILURE(ClickFound(FindRow("Scenes")));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewScenes), 1u);
    }

    TEST_F(MainMenuAssetTest, TheAppMenuOpensTheAttachPanel) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickElement("app"));
        ASSERT_NO_FATAL_FAILURE(ClickFound(FindRow("Attach to a Running App")));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewAttach), 1u);
    }

    TEST_F(MainMenuAssetTest, StepOneFrameIsDisabledWhileTheModelCannotStepAndRunsItsCommandOnceItCan) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickElement("app"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("step"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayStep), 0u) << "a disabled item gives no click";

        // The click left the menu open
        _host->playModel.Sync(false, true, 1.0);
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickElement("step"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayStep), 1u);
    }

    TEST_F(MainMenuAssetTest, TheAppMenuPlaysAndStopsAndPausesOnlyARunningApp) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickElement("app"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("pause"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPause), 0u) << "a disabled item gives no click";

        // The click left the menu open
        _host->playModel.Sync(false, false, 1.0);
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickElement("pause"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPause), 1u);

        ASSERT_NO_FATAL_FAILURE(ClickElement("app"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("playStop"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPlay), 1u);
    }

    TEST_F(MainMenuAssetTest, WithoutALayoutsFolderTheThreeLayoutItemsAreDisabled) {
        _host->layouts.reset();
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("view"));

        ASSERT_NO_FATAL_FAILURE(ClickElement("saveLayout"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewSaveLayout), 0u);
        ASSERT_NO_FATAL_FAILURE(ClickElement("layouts"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("deleteLayout"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kLayoutsMenuOpened), 0u) << "a disabled menu does not open";
    }

    TEST_F(MainMenuAssetTest, TheLayoutsMenuRescansWhenItOpensAndAClickLoadsTheLayoutByName) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(OpenLayoutMenu("layouts"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kLayoutsMenuOpened), 1u);
        EXPECT_EQ(FindRow(kAlpha), nullptr);

        // Saved behind the menu's back: it shows the next time the menu opens
        ASSERT_NO_FATAL_FAILURE(SaveLayout(kAlpha));
        ASSERT_NO_FATAL_FAILURE(SaveLayout(kBeta));
        ASSERT_NO_FATAL_FAILURE(ClickTitle("view"));
        ASSERT_NO_FATAL_FAILURE(OpenLayoutMenu("layouts"));
        EXPECT_NE(FindRow(kAlpha), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickFound(FindRow(kBeta)));

        ASSERT_EQ(_host->loadedLayouts.size(), 1u);
        EXPECT_EQ(_host->loadedLayouts.front(), kBeta);
    }

    TEST_F(MainMenuAssetTest, ADeleteLayoutRowRunsTheDeleteCommandWithTheNameAndTheFileGoes) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(SaveLayout(kAlpha));
        ASSERT_NO_FATAL_FAILURE(SaveLayout(kBeta));
        ASSERT_NO_FATAL_FAILURE(OpenLayoutMenu("deleteLayout"));
        ASSERT_NO_FATAL_FAILURE(ClickFound(FindRow(kAlpha)));

        ASSERT_EQ(_commands.Count(EditorCommandIds::kLayoutsDelete), 1u);
        for (const EditorCommandEvent& event : _commands.events) {
            if (event.commandId == EditorCommandIds::kLayoutsDelete) {
                EXPECT_EQ(event.argument, kAlpha);
            }
        }
        const Vector<String> left = _host->layouts->List();
        ASSERT_EQ(left.size(), 1u);
        EXPECT_EQ(left.front(), kBeta);
    }

    TEST_F(MainMenuAssetTest, TheLayoutMenuRunsTheLayoutCommandsAndDisablesTheChoiceInForce) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(OpenLayoutMenu("layoutKind"));
        ASSERT_NE(FindElement("layoutDesktop"), nullptr);
        ASSERT_NE(FindElement("layoutAuto"), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickElement("layoutPhone"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewLayoutPhone), 1u);

        // The host stores the choice; the menu follows it and no longer offers the one in force
        EditorPreferences preferences = _host->settings->GetPreferences();
        preferences.layout = EditorLayoutChoice::Phone;
        _host->settings->SetPreferences(preferences);
        Settle();
        ASSERT_NO_FATAL_FAILURE(OpenLayoutMenu("layoutKind"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("layoutPhone"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewLayoutPhone), 1u) << "the layout in force is disabled";
        ASSERT_NO_FATAL_FAILURE(ClickElement("layoutDesktop"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewLayoutDesktop), 1u);
    }

    TEST_F(MainMenuAssetTest, WithoutTheAssetTheMenuBarIsEmpty) {
        Settle();

        EXPECT_EQ(FindElement("file"), nullptr);
        EXPECT_EQ(FindElement("view"), nullptr);
    }

    TEST_F(MainMenuAssetTest, TheBuildMenuSaysWhyThereIsNoExport) {
        const ScopedEngineTools tools(false);
        const ScopedExportPackage package(false);
        const ScopedProjectTemplates templates(true);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        const Optional<StringView> reason = FindEditorCommandUnavailableReason("view.export");
        ASSERT_TRUE(reason);
        const StringView firstLine = reason->substr(0, reason->find('\n'));

        ASSERT_NO_FATAL_FAILURE(ClickTitle("build"));
        const String drawn = DrawnText();
        EXPECT_NE(drawn.find(firstLine.data(), 0, firstLine.size()), String::npos) << drawn.c_str();
    }

    TEST_F(MainMenuAssetTest, TheBuildMenuGivesNoReasonWhereExportIsOffered) {
        const ScopedEngineTools tools(true);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("build"));

        const String drawn = DrawnText();
        const EditorCommand* const row = FindEditorCommand(EditorCommandIds::kViewExport);
        ASSERT_NE(row, nullptr);
        EXPECT_NE(drawn.find(row->title.data(), 0, row->title.size()), String::npos) << drawn.c_str();
        EXPECT_EQ(drawn.find("export tool"), String::npos) << drawn.c_str();
    }

    TEST_F(MainMenuAssetTest, ASteadyFrameWithACategoryMenuOpenAllocatesNothing) {
        EditorChordText chords;
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickTitle("assets"));
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    /// The chord text of the menus, over the hotkey map of the registered host
    class EditorChordTextTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _dir = TestTempDirectory("chord_text_settings");
            MakeEmptyDirectory(_dir);
            _host.emplace(_dir);
            _handle = EditorLayoutHostRegistry::GetInstance().Register(*_host);
        }

        void TearDown() override {
            _handle.Reset();
            _host.reset();
            RemoveDirectory(_dir);
        }

        Path _dir;
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _handle;
    };

    TEST_F(EditorChordTextTest, ShowsTheChordOfTheCommandAndFollowsARebindWithoutAskingTheMapAgain) {
        EditorChordText chords;
        const String before(chords.ChordOf(kPauseId));
        EXPECT_FALSE(before.empty());

        const KeyChord moved{ImGuiKey_K, kChordModCtrl};
        ASSERT_EQ(_host->settings->GetHotkeys().Assign(EditorCommandIds::kPlayPause, moved).status, AssignStatus::Assigned);
        EXPECT_EQ(String(chords.ChordOf(kPauseId)), ToString(moved));

        _host->settings->GetHotkeys().Unbind(EditorCommandIds::kPlayPause);
        EXPECT_TRUE(chords.ChordOf(kPauseId).empty());
    }

    TEST_F(EditorChordTextTest, AnUnknownCommandAndAMissingHostHaveNoChord) {
        EditorChordText chords;
        EXPECT_TRUE(chords.ChordOf("no.such.command").empty());

        _handle.Reset();
        EXPECT_TRUE(chords.ChordOf(kPauseId).empty());
    }

    TEST_F(EditorChordTextTest, APanelIsOpenAsTheHostsListSaysAndTheAgentByTheShownChatColumn) {
        PanelListRow console;
        console.command = EditorCommandIds::kViewConsole.View();
        console.open = true;
        PanelListRow profiler;
        profiler.command = EditorCommandIds::kViewProfiler.View();
        _host->places = {console, profiler};
        EditorChordText chords;

        EXPECT_TRUE(chords.IsPanelOpen(EditorCommandIds::kViewConsole.View()));
        EXPECT_FALSE(chords.IsPanelOpen(EditorCommandIds::kViewProfiler.View()));
        EXPECT_FALSE(chords.IsPanelOpen(EditorCommandIds::kPlayPause.View())) << "a command that shows no panel";

        _host->hasChatColumn = true;
        _host->chatColumnShown = true;
        EXPECT_TRUE(chords.IsPanelOpen(EditorCommandIds::kViewAgent.View()));
        _host->chatColumnShown = false;
        EXPECT_FALSE(chords.IsPanelOpen(EditorCommandIds::kViewAgent.View()));

        _handle.Reset();
        EXPECT_FALSE(chords.IsPanelOpen(EditorCommandIds::kViewConsole.View()));
    }

    TEST_F(EditorChordTextTest, InstallsItselfForThePanelsAndUninstallsWhenItEnds) {
        EXPECT_EQ(PanelChordTextRegistry::GetInstance().Get(), nullptr);
        {
            EditorChordText chords;
            EXPECT_EQ(PanelChordTextRegistry::GetInstance().Get(), &chords);
        }
        EXPECT_EQ(PanelChordTextRegistry::GetInstance().Get(), nullptr);
    }

}  // namespace BECore::Tests
