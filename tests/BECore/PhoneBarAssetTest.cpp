#include <BECore/Config/ConfigManager.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/TestAppDocument.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/FakeEditorPanel.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/MainToolbar.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDesktopDisplay{1280.0f, 720.0f};
        constexpr ImVec2 kPhoneDisplay{360.0f, 640.0f};
        constexpr int kTooltipFrames = 60;  // longer than a tooltip waits for a resting pointer
        constexpr StringView kAsset = "PhoneBarPanel";
        constexpr StringView kScenesAsset = "ScenesPanel";
        constexpr StringView kScenes = R"(<SceneManager><scenes><scene type="Scene" name="MainMenu"/><scene type="Scene" name="Credits"/></scenes></SceneManager>)";
        constexpr const char* kHostName = "##Host";
        constexpr auto kViewport = "Viewport"_intern;
        constexpr auto kConsole = "Console"_intern;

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

        Path ShippedFile(StringView asset = kAsset) {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / Format("{}.xml", asset).c_str();
        }

    }  // namespace

    /// The shipped Phone bar hosted by a real `AssetPanelWidget` over its real models and a fake editor host, drawn through `PanelBarsRegistry` into a host window in an ImGui
    /// context with no backend; the buttons are found by the labels of `ImGuiItemIndex` and clicked with the mouse
    class PhoneBarAssetTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("phone_bar_config");
            _settingsDir = TestTempDirectory("phone_bar_settings");
            MakeEmptyDirectory(_dir);
            MakeEmptyDirectory(_settingsDir);
            WriteFile(_dir / "PhoneBarPanel.xml", ReadFile(ShippedFile()));
            WriteFile(_dir / "ScenesPanel.xml", ReadFile(ShippedFile(kScenesAsset)));
            _scenesSlot = PanelSlots::GetInstance().Register(MainToolbar::kSceneSwitcherSlot, [] { MainToolbar::DrawSceneSwitcher(); });
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _host.emplace(_settingsDir);
            _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*_host);
            _viewportHandle = EditorPanelRegistry::GetInstance().Register(kViewport, _viewport);
            _consoleHandle = EditorPanelRegistry::GetInstance().Register(kConsole, _console);
            _sceneEditorHandle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kSceneEditor, _sceneEditor);

            StartImGui({.displaySize = _displaySize});
        }

        void TearDown() override {
            SetActiveEditorLayout(EditorLayoutKind::Desktop);
            _widget.Reset();
            _scenes.Reset();
            _scenesSlot.Reset();
            EngineEnvironment::UseSceneManager({});
            AppDocuments::DestroyInstance();
            StopImGui();
            _sceneEditorHandle.Reset();
            _consoleHandle.Reset();
            _viewportHandle.Reset();
            _hostHandle.Reset();
            _host.reset();
            RemoveDirectory(_dir);
            RemoveDirectory(_settingsDir);
        }

        void StartWidget() {
            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kAsset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kAsset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            ASSERT_TRUE(_widget->GetHolder().Issues().empty());
            Settle();
        }

        /// Hosts the scene switcher over two loaded scenes
        void StartScenes() {
            XmlDeserializer scenes;
            ASSERT_TRUE(scenes.LoadFromString(kScenes));
            auto manager = LoadTestScenes(scenes);
            manager->Initialize();
            EngineEnvironment::UseSceneManager(manager);
            manager->SetActiveScene("MainMenu"_intern);
            _scenes = New<AssetPanelWidget>();
            _scenes->SetConfigManager(_manager);
            _scenes->SetAsset(kScenesAsset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kScenesAsset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_scenes->Initialize(*deserializer));
            ASSERT_TRUE(_scenes->GetHolder().Issues().empty());
            Settle();
        }

        void OnDraw() override {
            if (_widget) {
                _widget->Update();
            }
            if (_scenes) {
                _scenes->Update();
            }
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(_displaySize);
            constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;
            // The editor's host has no padding, so its bar is as wide as the screen
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            const bool hostShown = ImGui::Begin(kHostName, nullptr, hostFlags);
            ImGui::PopStyleVar();
            if (hostShown) {
                // As EditorLayoutWidget::DrawPagedBar draws it
                constexpr ImGuiWindowFlags barFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
                _frameHeight = ImGui::GetFrameHeight();
                _barHeight = MainToolbar::GetHeight();
                if (ImGui::BeginChild("##PhoneBar", ImVec2(0.0f, _barHeight), ImGuiChildFlags_AlwaysUseWindowPadding, barFlags)) {
                    if (_logFrame) {
                        ImGui::LogBegin(ImGuiLogFlags_OutputBuffer, 0);
                    }
                    PanelBarsRegistry::Draw(kAsset);
                    if (_logFrame) {
                        _log = ImGui::GetCurrentContext()->LogBuffer.c_str();
                        ImGui::LogFinish();
                    }
                    const ImGuiWindow* bar = ImGui::GetCurrentWindow();
                    _barSize = bar->Size;
                    _barScrollMax = bar->ScrollMax;
                }
                ImGui::EndChild();
            }
            ImGui::End();
        }

        /// The profile of the Phone layout on a phone's display: 360 by 640, the Touch sizes and their font factor
        void UseTouchPhone() {
            SetActiveEditorLayout(EditorLayoutKind::Phone);
            _displaySize = kPhoneDisplay;
            ImGui::GetIO().DisplaySize = kPhoneDisplay;
            ImGuiStyle& style = ImGui::GetStyle();
            ApplyImGuiTheme(style, 1.0f, ImGuiSizeProfile::Touch);
            style.FontScaleDpi = GetImGuiFontFactor(ImGuiSizeProfile::Touch);
        }

        /// The visible item of the element @p id: its label carries `##id`
        const ImGuiItemRecord* FindElement(StringView id) const {
            return Find("##{}"_format(id));
        }

        bool ShowsElement(StringView id) const {
            return Shows("##{}"_format(id));
        }

        /// The visible item whose label starts with @p text (a selectable's label carries its element id after the text)
        const ImGuiItemRecord* FindLabelled(StringView text) const {
            return Only([text](const ImGuiItemRecord& item) { return StringView(item.label).starts_with(text); }, "starting with '{}'"_format(text));
        }

        /// The visible item whose label ends with @p text: the label of an icon-and-text button is its glyph, a space and the text
        const ImGuiItemRecord* FindEnding(StringView text) const {
            return Only([text](const ImGuiItemRecord& item) { return StringView(item.label).ends_with(text); }, "ending with '{}'"_format(text));
        }

        void ClickText(StringView text) {
            const ImGuiItemRecord* item = FindEnding(text);
            ASSERT_NE(item, nullptr) << String(text.data(), text.size()).c_str();
            ClickItem(*item);
        }

        void ClickElement(StringView id) {
            const ImGuiItemRecord* item = FindElement(id);
            ASSERT_NE(item, nullptr) << String(id.data(), id.size()).c_str();
            ClickItem(*item);
        }

        Path _dir;
        Path _settingsDir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _hostHandle;
        FakeEditorPanel _viewport{true};
        FakeEditorPanel _console{false};
        FakeEditorPanel _sceneEditor{false};
        EditorPanelHandle _viewportHandle;
        EditorPanelHandle _consoleHandle;
        EditorPanelHandle _sceneEditorHandle;
        ImVec2 _displaySize = kDesktopDisplay;
        ImVec2 _barSize;
        float _frameHeight = 0.0f;
        float _barHeight = 0.0f;
        ImVec2 _barScrollMax;
        IntrusivePtr<AssetPanelWidget> _widget;
        IntrusivePtr<AssetPanelWidget> _scenes;
        PanelSlotHandle _scenesSlot;
        CommandRecorder _commands;
        String _log;
        bool _logFrame = false;
    };

    TEST_F(PhoneBarAssetTest, PlayIsShownWhileStoppedAndStopWhileRunningAndBothRunThePlayCommand) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_TRUE(ShowsElement("play"));
        EXPECT_FALSE(ShowsElement("stop"));
        ASSERT_NO_FATAL_FAILURE(ClickElement("play"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPlay), 1u);

        _host->playModel.Sync(false, false, 1.0);
        Settle();
        EXPECT_FALSE(ShowsElement("play"));
        EXPECT_TRUE(ShowsElement("stop"));
    }

    TEST_F(PhoneBarAssetTest, PauseNeedsARunningGameAndThePaletteIsInTheMoreDropdown) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickElement("pause"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPause), 0u);
        _host->playModel.Sync(false, false, 1.0);
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickElement("pause"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPlayPause), 1u);

        EXPECT_EQ(FindEnding(" Find"), nullptr) << "the Find button is in the closed dropdown";
        ASSERT_NO_FATAL_FAILURE(ClickElement("more"));
        ASSERT_NO_FATAL_FAILURE(ClickText(" Find"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewCommandPalette), 1u);
        EXPECT_EQ(FindEnding(" Find"), nullptr) << "a pick closes the dropdown";
    }

    TEST_F(PhoneBarAssetTest, ADisabledPauseSaysThatPlayComesFirst) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        const ImGuiItemRecord& pause = Require(FindElement("pause"));
        ImGui::GetIO().AddMousePosEvent(pause.CenterX(), pause.CenterY());
        for (int i = 0; i < kTooltipFrames; ++i) {
            Frame();
        }
        _logFrame = true;
        Frame();
        _logFrame = false;
        EXPECT_NE(_log.find("Press Play first"), String::npos);
    }

    TEST_F(PhoneBarAssetTest, TheMoreDropdownOffersDocumentsOnlyWithAKind) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickElement("more"));
        EXPECT_EQ(FindEnding("Documents..."), nullptr);

        ASSERT_TRUE(AppDocuments::GetInstance().Add(New<TestAppDocument>("number"_intern)));
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickText("Documents..."));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kDocumentBrowse), 1u);
    }

    TEST_F(PhoneBarAssetTest, UndoAndRedoAreDisabledWhileTheUndoTargetHasNoStep) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickElement("more"));
        ASSERT_NO_FATAL_FAILURE(ClickText("Undo"));
        ASSERT_NO_FATAL_FAILURE(ClickText("Redo"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditUndo), 0u);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kEditRedo), 0u);
        EXPECT_NE(FindEnding("Undo"), nullptr) << "a disabled button leaves the dropdown open";
    }

    TEST_F(PhoneBarAssetTest, ThePanelListNamesTheCurrentPageAndAPickOpensAClosedPanelAndClosesTheList) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        EXPECT_EQ(FindLabelled("Console"), nullptr) << "the list is closed";

        ASSERT_NO_FATAL_FAILURE(ClickElement("pages"));
        const ImGuiItemRecord* console = FindLabelled("Console");
        ASSERT_NE(console, nullptr);
        ClickItem(*console);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kPhoneOpen), 1u);
        EXPECT_EQ(StringView(_commands.lastArgument), "Console");
        EXPECT_TRUE(_console.isOpen);
        EXPECT_EQ(_host->phonePages.GetCurrent(), kConsole);
        EXPECT_EQ(FindLabelled("Viewport"), nullptr) << "the pick closed the list";
    }

    TEST_F(PhoneBarAssetTest, TheMoreDropdownRunsTheLayoutCommands) {
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        struct Row {
            StringView id;
            PoolString command;
        };
        const Row rows[] = {{"Layout: Auto", EditorCommandIds::kViewLayoutAuto}, {"Layout: Desktop", EditorCommandIds::kViewLayoutDesktop}, {"Layout: Phone", EditorCommandIds::kViewLayoutPhone}};
        for (const Row& row : rows) {
            ASSERT_NO_FATAL_FAILURE(ClickElement("more"));
            ASSERT_NO_FATAL_FAILURE(ClickText(row.id));
            EXPECT_EQ(_commands.Count(row.command), 1u) << String(row.id.data(), row.id.size()).c_str();
        }
    }

    TEST_F(PhoneBarAssetTest, AtTouchSizesOnA360UnitScreenTheBarFitsItsHeightAndScrollsNowhereWithTheLongestPageTitle) {
        UseTouchPhone();
        ASSERT_NO_FATAL_FAILURE(StartScenes());
        ASSERT_NO_FATAL_FAILURE(StartWidget());
        ASSERT_NO_FATAL_FAILURE(ClickElement("pages"));
        const ImGuiItemRecord* sceneEditor = FindLabelled("Scene Editor");
        ASSERT_NE(sceneEditor, nullptr);
        ClickItem(*sceneEditor);
        ASSERT_EQ(_host->phonePages.GetCurrent(), EditorPanelIds::kSceneEditor);

        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.visible) {
                printf("DBG %s %f %f\n", item.label.c_str(), item.minX, item.maxX);
            }
        }
        EXPECT_GE(_frameHeight, 40.0f);
        EXPECT_EQ(_barSize.y, _barHeight);
        EXPECT_LE(_barSize.x, kPhoneDisplay.x);
        EXPECT_EQ(_barScrollMax.x, 0.0f) << "the bar scrolls sideways";
        EXPECT_EQ(_barScrollMax.y, 0.0f) << "the bar's content is taller than the bar";
        for (const StringView id : {"pages", "switcher", "play", "pause", "more"}) {
            const ImGuiItemRecord* item = FindElement(id);
            ASSERT_NE(item, nullptr) << String(id.data(), id.size()).c_str();
            EXPECT_GE(item->minX, 0.0f) << String(id.data(), id.size()).c_str();
            EXPECT_LE(item->maxX, kPhoneDisplay.x) << String(id.data(), id.size()).c_str();
        }
    }

    TEST_F(PhoneBarAssetTest, TheSceneListOfThePhoneBarOpensInsideTheScreen) {
        UseTouchPhone();
        ASSERT_NO_FATAL_FAILURE(StartScenes());
        ASSERT_NO_FATAL_FAILURE(StartWidget());

        ASSERT_NO_FATAL_FAILURE(ClickElement("switcher"));

        // Every scene row has these two; the first row stands for them
        for (const ImGuiItemRecord* item : {FindNth("##open", 0), FindNth("##delete", 0), FindElement("newName"), FindElement("templateRef"), FindEnding(" Create")}) {
            ASSERT_NE(item, nullptr);
            EXPECT_GE(item->minX, 0.0f) << item->label.c_str();
            EXPECT_LE(item->maxX, kPhoneDisplay.x) << item->label.c_str();
        }
    }

}  // namespace BECore::Tests
