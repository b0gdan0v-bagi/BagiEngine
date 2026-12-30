#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/ReleaseServicesProbe.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UndoTargetProbe.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/Find/FindField.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/EditorLayout/MainToolbar.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr ImVec2 kWideDisplaySize{1920.0f, 1080.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kTooltipFrames = 60;  // at kFrameSeconds, longer than a tooltip waits for a resting pointer
        constexpr int kSteadyFrames = 10;
        /// Long enough at the frame time of the fixture for ImGui's button repeat to start and fire
        constexpr int kHoldFrames = 60;
        constexpr StringView kAsset = "MainToolbarPanel";
        constexpr StringView kMenuAsset = "MainMenuPanel";
        constexpr StringView kScenesAsset = "ScenesPanel";
        // Play and Stop carry no element id in their label: an icon and the word
        constexpr StringView kPlayWord = " Play";
        constexpr StringView kStopWord = " Stop";
        constexpr StringView kFindWords = " Find a file, node or scene###findField";
        constexpr const char* kHostName = "##Host";
        constexpr float kPixelTolerance = 2.0f;
        /// The element ids of the menus of the shipped menu asset
        constexpr StringView kMenus[] = {"file", "edit", "scene", "assets", "app", "agents", "build", "tools", "view"};

        /// The commands a panel's subscriber would see
        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            [[nodiscard]] size_t Count(PoolString id) const {
                size_t count = 0;
                for (const PoolString seen : ids) {
                    count += seen == id ? 1 : 0;
                }
                return count;
            }

            Vector<PoolString> ids;
            String lastArgument;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                ids.push_back(event.commandId);
                lastArgument = event.argument;
            }
        };

        struct SpeedButton {
            StringView label;
            StringView argument;
            double speed;
        };
        const Array<SpeedButton, 6> kSpeedButtons{{
            {"0.1x", "0.1", 0.1},
            {"0.25x", "0.25", 0.25},
            {"0.5x", "0.5", 0.5},
            {"1x", "1", 1.0},
            {"2x", "2", 2.0},
            {"4x", "4", 4.0},
        }};

        Path ShippedFile(StringView asset = kAsset) {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / Format("{}.xml", asset).c_str();
        }

    }  // namespace

    /// The shipped toolbar asset hosted by a real `AssetPanelWidget` over its real model and a fake editor host, drawn by `MainToolbar` into a host window in an ImGui
    /// context with no backend; the buttons are found by the labels of `ImGuiItemIndex` and clicked with the mouse
    class MainToolbarAssetTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetSceneEditHistory().Clear();
            _dir = TestTempDirectory("main_toolbar_config");
            _settingsDir = TestTempDirectory("main_toolbar_settings");
            MakeEmptyDirectory(_dir);
            MakeEmptyDirectory(_settingsDir);
            WriteFile(_dir / "MainToolbarPanel.xml", ReadFile(ShippedFile()));
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            // Hosted only by the tests that open the menus or the scene list
            WriteFile(_dir / "MainMenuPanel.xml", ReadFile(ShippedFile(kMenuAsset)));
            WriteFile(_dir / "ScenesPanel.xml", ReadFile(ShippedFile(kScenesAsset)));
            _manager.Initialize();
            _host.emplace(_settingsDir);
            _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*_host);
            _slot = PanelSlots::GetInstance().Register(MainToolbar::kAppWorkspacesSlot, [] { MainToolbar::DrawAppWorkspaces(); });
            _scenesSlot = PanelSlots::GetInstance().Register(MainToolbar::kSceneSwitcherSlot, [] { MainToolbar::DrawSceneSwitcher(); });
            _findSlot = PanelSlots::GetInstance().Register(MainToolbar::kFindFieldSlot, [this] { _findField.Draw(_hotkeys); });

            StartImGui({.displaySize = kDisplaySize, .frameSeconds = kFrameSeconds});
        }

        void TearDown() override {
            _widget.Reset();
            _menu.Reset();
            _scenes.Reset();
            AppDocuments::DestroyInstance();
            ReleaseCheck::DestroyInstance();
            StopImGui();
            _scenesSlot.Reset();
            EngineEnvironment::UseSceneManager({});
            _slot.Reset();
            _hostHandle.Reset();
            _host.reset();
            RemoveDirectory(_dir);
            RemoveDirectory(_settingsDir);
        }

        /// Hosts the shipped asset; a test that skips it plays a game whose `WidgetsConfig.xml` lacks the line
        void StartWidget() {
            ASSERT_NO_FATAL_FAILURE(Host(_widget, kAsset));
        }

        /// Hosts the shipped menus too, which the popup of the menu button draws
        void StartMenu() {
            ASSERT_NO_FATAL_FAILURE(Host(_menu, kMenuAsset));
        }

        void Host(IntrusivePtr<AssetPanelWidget>& widget, StringView asset) {
            widget = New<AssetPanelWidget>();
            widget->SetConfigManager(_manager);
            widget->SetAsset(asset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(asset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(widget->Initialize(*deserializer));
            ASSERT_TRUE(widget->GetHolder().Issues().empty());
            Settle();
        }

        /// What the editor does in a frame: the widgets update, then the host window draws the toolbar
        void OnDraw() override {
            if (_widget) {
                _widget->Update();
            }
            if (_menu) {
                _menu->Update();
            }
            if (_scenes) {
                _scenes->Update();
            }
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;
            if (ImGui::Begin(kHostName, nullptr, hostFlags)) {
                MainToolbar::Draw();
            }
            ImGui::End();
        }

        /// The visible menu item of the text @p text
        const ImGuiItemRecord* FindRow(StringView text) const {
            return Only([text](const ImGuiItemRecord& item) { return item.MatchesLabel(text); }, text);
        }

        /// Hosts the scene switcher over a scene manager with no scene, which its model reads in every frame
        void StartScenes() {
            EngineEnvironment::UseSceneManager(New<SceneManager>());
            ASSERT_NO_FATAL_FAILURE(Host(_scenes, kScenesAsset));
        }

        /// The visible button whose label has the element id @p id
        const ImGuiItemRecord* FindControl(StringView id) const {
            return ImGuiHarness::Find("##{}"_format(id));
        }

        [[nodiscard]] const ImGuiWindow* Bar() const {
            for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
                if (window->Name != nullptr && std::strstr(window->Name, "MainToolbar") != nullptr) {
                    return window;
                }
            }
            return nullptr;
        }

        /// The visible button labelled @p label alone: a button with a text and no icon carries no element id in its label
        const ImGuiItemRecord* FindExact(StringView label) const {
            return Only([label](const ImGuiItemRecord& item) { return StringView(item.label) == label; }, label);
        }

        /// The visible button whose label (an icon glyph and the text) ends with @p suffix
        const ImGuiItemRecord* FindEndingWith(StringView suffix) const {
            return Only([suffix](const ImGuiItemRecord& item) { return StringView(item.label).ends_with(suffix); }, suffix);
        }

        /// Whether something of @p color is drawn inside the rect of @p item
        [[nodiscard]] static bool HasColor(const ImGuiItemRecord& item, ImVec4 color) {
            // A speed button is drawn by the popup of the dropdown, not by the bar
            const ImGuiWindow* window = ImGui::FindWindowByName(item.window.c_str());
            if (window == nullptr) {
                ADD_FAILURE() << "no window " << item.window.c_str();
                return false;
            }
            const ImU32 packed = ImGui::GetColorU32(color);
            for (const ImDrawVert& vertex : window->DrawList->VtxBuffer) {
                if (vertex.col == packed && vertex.pos.x >= item.minX && vertex.pos.x <= item.maxX && vertex.pos.y >= item.minY && vertex.pos.y <= item.maxY) {
                    return true;
                }
            }
            return false;
        }

        /// Whether the button labelled @p label is painted with the fill of an active tab
        [[nodiscard]] bool IsFilled(StringView label) {
            const ImGuiItemRecord* item = FindExact(label);
            if (item == nullptr) {
                ADD_FAILURE() << "no button " << String(label).c_str();
                return false;
            }
            return HasColor(*item, GetImGuiPalette().accentMuted);
        }

        void ClickControl(StringView id) {
            const ImGuiItemRecord* item = FindControl(id);
            ASSERT_NE(item, nullptr) << String(id.data(), id.size()).c_str();
            ClickItem(*item);
        }

        void ClickEndingWith(StringView suffix) {
            const ImGuiItemRecord* item = FindEndingWith(suffix);
            ASSERT_NE(item, nullptr) << String(suffix.data(), suffix.size()).c_str();
            ClickItem(*item);
        }

        void ClickExact(StringView label) {
            const ImGuiItemRecord* item = FindExact(label);
            ASSERT_NE(item, nullptr) << String(label.data(), label.size()).c_str();
            ClickItem(*item);
        }

        /// The text of a frame in which the pointer has rested on the button @p id, its tooltip included
        String TextOver(StringView id) {
            const ImGuiItemRecord& item = Require(FindControl(id));
            ImGui::GetIO().AddMousePosEvent(item.CenterX(), item.CenterY());
            for (int i = 0; i < kTooltipFrames; ++i) {
                Frame();
            }
            String log;
            Frame(&log);
            return log;
        }

        /// Opens the speed dropdown unless it is open; a disabled dropdown stays closed
        void OpenSpeed() {
            if (FindExact(kSpeedButtons.front().label) == nullptr) {
                ClickControl("speed");
            }
        }

        /// Clicks a speed button, opening the dropdown first (a click closes it again)
        void ClickSpeed(StringView label) {
            OpenSpeed();
            ClickExact(label);
        }

        Path _dir;
        Path _settingsDir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _hostHandle;
        PanelSlotHandle _slot;
        PanelSlotHandle _scenesSlot;
        PanelSlotHandle _findSlot;
        HotkeyMap _hotkeys;
        FindField _findField;
        IntrusivePtr<AssetPanelWidget> _scenes;
        IntrusivePtr<AssetPanelWidget> _widget;
        IntrusivePtr<AssetPanelWidget> _menu;
        CommandRecorder _commands;
    };

    TEST_F(MainToolbarAssetTest, PlayIsShownWhileStoppedAndStopWhileRunningAndBothRunThePlayCommand) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_NE(FindEndingWith(kPlayWord), nullptr);
        EXPECT_EQ(FindEndingWith(kStopWord), nullptr);

        ASSERT_NO_FATAL_FAILURE(ClickEndingWith(kPlayWord));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPlay), 1u);

        _host->playModel.Sync(false, false, 1.0);
        Settle();
        EXPECT_EQ(FindEndingWith(kPlayWord), nullptr);
        EXPECT_NE(FindEndingWith(kStopWord), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickEndingWith(kStopWord));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPlay), 2u);
    }

    TEST_F(MainToolbarAssetTest, PlayAndStopSayTheirWordAndTheSpeedButtonShowsTheSpeedInForce) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_NE(FindEndingWith(kPlayWord), nullptr);
        EXPECT_EQ(FindEndingWith(kStopWord), nullptr);
        EXPECT_NE(FindExact("1x###speed"), nullptr) << "the label follows the speed, the id does not";

        _host->playModel.Sync(false, false, 0.25);
        Settle();
        EXPECT_NE(FindEndingWith(kStopWord), nullptr);
        EXPECT_EQ(FindEndingWith(kPlayWord), nullptr);
        EXPECT_NE(FindExact("0.25x###speed"), nullptr);
    }

    TEST_F(MainToolbarAssetTest, ADisabledPlayButtonSaysWhatItNeeds) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        for (const StringView id : {"pause", "step", "speed"}) {
            EXPECT_NE(TextOver(id).find("Press Play first"), String::npos) << String(id.data(), id.size()).c_str();
        }

        _host->playModel.Sync(false, false, 1.0);
        Settle();
        EXPECT_NE(TextOver("step").find("Pause the running app first"), String::npos);
        EXPECT_EQ(TextOver("pause").find("first"), String::npos) << "an enabled button says what it does";
    }

    TEST_F(MainToolbarAssetTest, PauseIsDisabledWhileStoppedAndRunsItsCommandWhileTheGameRuns) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickControl("pause"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPause), 0u) << "a disabled button gives no click";

        _host->playModel.Sync(false, false, 1.0);
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickControl("pause"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPause), 1u);
    }

    TEST_F(MainToolbarAssetTest, ASpeedButtonRunsTheCommandWithItsNumberOnlyWhileTheGameRuns) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickControl("speed"));
        for (const SpeedButton& button : kSpeedButtons) {
            EXPECT_EQ(FindExact(button.label), nullptr) << "a disabled dropdown does not open: " << String(button.label).c_str();
        }
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayTimeScale), 0u);

        _host->playModel.Sync(false, false, 1.0);
        Settle();
        size_t clicks = 0;
        for (const SpeedButton& button : kSpeedButtons) {
            ASSERT_NO_FATAL_FAILURE(ClickSpeed(button.label));
            EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayTimeScale), ++clicks) << String(button.label).c_str();
            EXPECT_EQ(StringView(_commands.lastArgument), button.argument);
            EXPECT_EQ(FindExact(button.label), nullptr) << "a click closes the dropdown";
        }
    }

    TEST_F(MainToolbarAssetTest, OnlyTheButtonOfTheCurrentSpeedIsFilledInTheOpenDropdown) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        _host->playModel.Sync(false, false, 1.0);
        Settle();
        ASSERT_NO_FATAL_FAILURE(OpenSpeed());
        for (const SpeedButton& current : kSpeedButtons) {
            _host->playModel.Sync(false, false, current.speed);
            // The pointer stays on the dropdown button: a hovered speed button is painted differently
            Settle();
            for (const SpeedButton& button : kSpeedButtons) {
                EXPECT_EQ(IsFilled(button.label), button.speed == current.speed) << String(button.label).c_str() << " at " << String(current.label).c_str();
            }
        }
    }

    TEST_F(MainToolbarAssetTest, StepIsDisabledUntilPausedAndRepeatsWhileTheButtonIsHeld) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickControl("step"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayStep), 0u);

        _host->playModel.Sync(false, true, 1.0);
        Settle();
        const ImGuiItemRecord* step = FindControl("step");
        ASSERT_NE(step, nullptr);
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(step->CenterX(), step->CenterY());
        Frame();
        io.AddMouseButtonEvent(0, true);
        for (int i = 0; i < kHoldFrames; ++i) {
            Frame();
        }
        io.AddMouseButtonEvent(0, false);
        Frame();

        EXPECT_GT(_commands.Count(EditorCommandIds::kPlayStep), 1u);
    }

    TEST_F(MainToolbarAssetTest, TheRowRunsFromTheMenuButtonToTheAgentButtonWithTheSearchBetweenEqualGaps) {
        _host->hasChatColumn = true;
        ASSERT_NO_FATAL_FAILURE(StartScenes());
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        const ImGuiItemRecord& menu = Require(FindControl("mainMenu"));
        const ImGuiItemRecord& scenes = Require(FindControl("switcher"));
        const ImGuiItemRecord& undo = Require(FindControl("undo"));
        const ImGuiItemRecord& save = Require(FindEndingWith(" Saved###save"));
        const ImGuiItemRecord& search = Require(FindEndingWith(kFindWords));
        const ImGuiItemRecord& play = Require(FindEndingWith(kPlayWord));
        const ImGuiItemRecord& speed = Require(FindControl("speed"));
        const ImGuiItemRecord& newChat = Require(FindControl("newChat"));
        const ImGuiItemRecord& agent = Require(FindEndingWith(" Agent"));
        EXPECT_EQ(FindControl("todo"), nullptr);

        const ImGuiItemRecord* row[] = {&menu, &scenes, &undo, &save, &search, &play, &Require(FindControl("pause")), &Require(FindControl("step")), &speed, &newChat, &agent};
        for (size_t i = 1; i < std::size(row); ++i) {
            EXPECT_LE(row[i - 1]->maxX, row[i]->minX) << row[i]->label.c_str();
            EXPECT_EQ(row[i]->minY, menu.minY) << row[i]->label.c_str();
        }
        EXPECT_NEAR(search.minX - save.maxX, play.minX - search.maxX, kPixelTolerance);
        const ImGuiWindow* bar = Bar();
        ASSERT_NE(bar, nullptr);
        EXPECT_NEAR(agent.maxX, bar->Pos.x + bar->Size.x - ImGui::GetStyle().WindowPadding.x, kPixelTolerance);
    }

    TEST_F(MainToolbarAssetTest, EverythingStaysOnOneLineInsideASmallAndAWideWindowWithTheWorkspacesOfAnApp) {
        _host->hasChatColumn = true;
        _host->appWorkspaces = {WorkspaceId("Lab"_intern), WorkspaceId("Bench"_intern)};
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        for (const ImVec2 size : {kDisplaySize, kWideDisplaySize}) {
            ImGui::GetIO().DisplaySize = size;
            Settle();
            const ImGuiItemRecord& menu = Require(FindControl("mainMenu"));
            const ImGuiItemRecord& agent = Require(FindEndingWith(" Agent"));
            EXPECT_EQ(agent.minY, menu.minY) << size.x;
            EXPECT_LE(agent.maxX, size.x) << size.x;
        }
    }

    TEST_F(MainToolbarAssetTest, AnAppsWorkspacesHaveAButtonEachThatRunsItsCommandAndTheLastAppliedIsFilled) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_EQ(FindExact("Lab"), nullptr);
        EXPECT_EQ(FindExact("Scene"), nullptr) << "the engine's workspaces have no button";

        _host->appWorkspaces = {WorkspaceId("Lab"_intern), WorkspaceId("Bench"_intern)};
        _host->workspace = WorkspaceId("Lab"_intern);
        Settle();

        const ImGuiItemRecord& lab = Require(FindExact("Lab"));
        const ImGuiItemRecord& bench = Require(FindExact("Bench"));
        EXPECT_LT(Require(FindEndingWith(kFindWords)).maxX, lab.minX);
        EXPECT_LT(lab.maxX, bench.minX);
        EXPECT_LT(bench.maxX, Require(FindEndingWith(kPlayWord)).minX);
        EXPECT_EQ(lab.minY, Require(FindEndingWith(kPlayWord)).minY) << "one row";
        EXPECT_TRUE(IsFilled("Lab"));
        EXPECT_FALSE(IsFilled("Bench"));

        ASSERT_NO_FATAL_FAILURE(ClickExact("Bench"));
        EXPECT_EQ(_commands.Count("workspace.app.Bench"_intern), 1u);
        EXPECT_EQ(_commands.Count("workspace.app.Lab"_intern), 0u);
    }

    TEST_F(MainToolbarAssetTest, UndoIsDisabledWithNothingToUndoAndFollowsTheUndoTarget) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickControl("undo"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditUndo), 0u) << "a disabled button gives no click";

        UndoTargetProbe target;
        target.AddStep();
        EditorUndoRegistry::GetInstance().Focus(target);
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickControl("undo"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditUndo), 1u);
    }

    TEST_F(MainToolbarAssetTest, TheSaveButtonCountsTheUnsavedFilesAfterAClickAndRunsSaveAll) {
        bool dirty = false;
        const EditorDocumentsHandle documents = CoreManager::GetEditorDocuments().Add(
            [&dirty](Vector<EditorDocumentState>& out) {
                out.push_back(MakeDocumentRow(EditorDocumentKind::Config, "A", dirty));
                out.push_back(MakeDocumentRow(EditorDocumentKind::Config, "B", dirty));
            },
            [](StringView) {});
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickControl("save"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kFileSaveAll), 0u) << "a disabled button gives no click";

        dirty = true;
        ASSERT_NO_FATAL_FAILURE(ClickControl("undo"));  // any released click is a reason to read the documents again
        Settle();
        ASSERT_NE(FindEndingWith(" Save 2###save"), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickControl("save"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kFileSaveAll), 1u);
    }

    TEST_F(MainToolbarAssetTest, TheSearchFieldRunsTheCommandThatOpensTheSearch) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        const ImGuiItemRecord* search = FindEndingWith(kFindWords);
        ASSERT_NE(search, nullptr);
        ClickItem(*search);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewCommandPalette), 1u);
    }

    TEST_F(MainToolbarAssetTest, EveryMenuIsInThePopupOfTheMenuButtonAndAnItemRunsItsCommandAndClosesIt) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(StartMenu());
        EXPECT_EQ(FindControl("file"), nullptr) << "the menus are not drawn before the button is pressed";

        ASSERT_NO_FATAL_FAILURE(ClickControl("mainMenu"));
        for (const StringView menu : kMenus) {
            EXPECT_NE(FindControl(menu), nullptr) << String(menu.data(), menu.size()).c_str();
        }

        ASSERT_NO_FATAL_FAILURE(ClickControl("view"));
        ASSERT_NO_FATAL_FAILURE(ClickControl("commandPalette"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewCommandPalette), 1u);
        EXPECT_EQ(FindControl("view"), nullptr) << "a click on an item closes the menu and the popup";
    }

    TEST_F(MainToolbarAssetTest, TheScenesRowOfTheSceneMenuOpensTheListOfTheSwitcher) {
        ASSERT_NO_FATAL_FAILURE(StartScenes());
        ASSERT_NO_FATAL_FAILURE(StartMenu());
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_EQ(FindControl("newName"), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickControl("mainMenu"));
        ASSERT_NO_FATAL_FAILURE(ClickControl("scene"));

        ClickItem(Require(FindRow("Scenes")));

        EXPECT_NE(FindControl("newName"), nullptr) << "the list is open";
        EXPECT_EQ(FindRow("Scenes"), nullptr) << "the menu closed";
    }

    TEST_F(MainToolbarAssetTest, TheMenuButtonIsMarkedWhileAReleaseIsOffered) {
        ProbeReleaseServices& services = FreshReleaseCheck();
        ReleaseSettings release;
        release.url = "https://releases.example/latest.json";
        ReleaseCheck::GetInstance().Start(release);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_FALSE(HasColor(Require(FindControl("mainMenu")), GetImGuiPalette().warning));

        services.answer = String(R"({"version": "999.0.0", "url": "https://releases.example/download"})");
        // The model of the menus does this in the editor
        ReleaseCheck::GetInstance().Update();
        Settle();
        EXPECT_TRUE(HasColor(Require(FindControl("mainMenu")), GetImGuiPalette().warning));
    }

    TEST_F(MainToolbarAssetTest, AnAppsCopyOfTheAssetKeepsAWorkspaceButtonThatIsFilledAsTheLastApplied) {
        constexpr StringView kSlot = R"(<element type="PanelSlot" id="appWorkspaces")";
        constexpr StringView kButton = R"(<element type="PanelButton" id="chat" text="Chat" enableWhen="play.hasWorkspace" fill="Muted" )"
                                       R"(fillWhen="play.hasWorkspace and play.workspace == Chat" command="workspace.chat"/>)";
        String asset = ReadFile(ShippedFile());
        const size_t slot = asset.find(kSlot.data(), 0, kSlot.size());
        ASSERT_NE(slot, String::npos);
        asset.insert(slot, kButton.data(), kButton.size());
        WriteFile(_dir / "MainToolbarPanel.xml", asset);
        // The manager read the shipped text when it was made
        ASSERT_TRUE(_manager.ReloadConfig(PoolString::Intern(kAsset)));
        _host->workspace = WorkspaceId(PoolString());
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_FALSE(IsFilled("Chat")) << "a start layout has no last applied workspace";

        _host->workspace = EditorWorkspace::Chat;
        Settle();
        EXPECT_TRUE(IsFilled("Chat"));
        ASSERT_NO_FATAL_FAILURE(ClickExact("Chat"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kWorkspaceChat), 1u);
    }

    TEST_F(MainToolbarAssetTest, ThePlusButtonOpensANewChat) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickControl("newChat"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kTerminalNewChat), 1u);
    }

    TEST_F(MainToolbarAssetTest, TheAgentButtonShowsOnlyWithAChatColumnAndRunsTheAgentCommand) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_EQ(FindEndingWith(" Agent"), nullptr);

        _host->hasChatColumn = true;
        Settle();
        const ImGuiItemRecord* agent = FindEndingWith(" Agent");
        ASSERT_NE(agent, nullptr);
        ClickItem(*agent);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewAgent), 1u);
    }

    TEST_F(MainToolbarAssetTest, WithoutTheAssetTheBarHasTheMenuButtonAloneAndItsMenusStillOpen) {
        ASSERT_NO_FATAL_FAILURE(StartMenu());

        EXPECT_EQ(FindEndingWith(kPlayWord), nullptr);
        EXPECT_EQ(FindControl("undo"), nullptr);
        EXPECT_EQ(FindControl("speed"), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickControl("mainMenu"));
        EXPECT_NE(FindControl("file"), nullptr);
    }

    TEST_F(MainToolbarAssetTest, ASteadyFrameWithTheSpeedDropdownOpenAllocatesNothing) {
        _host->appWorkspaces = {WorkspaceId("Lab"_intern)};
        _host->workspace = WorkspaceId("Lab"_intern);
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        _host->playModel.Sync(false, false, 2.0);
        Settle();
        ASSERT_NO_FATAL_FAILURE(OpenSpeed());
        ASSERT_NE(FindExact(kSpeedButtons.front().label), nullptr);
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(MainToolbarAssetTest, ASteadyFrameAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
