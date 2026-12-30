#include <BECore/Config/ConfigManager.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/RefCounted/New.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr StringView kPanelConfigName = "PreferencesPanel";
        constexpr StringView kWindowLabel = "Preferences###Preferences";
        constexpr StringView kRebindButton = "##rebind";
        constexpr StringView kCancelButton = "Cancel";
        constexpr float kSliderEdgeInset = 3.0f;
        /// Not the default chord of any command, and a key a bare press may bind
        constexpr KeyChord kNewChord{ImGuiKey_F12, 0};

        Path ShippedAssetFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "PreferencesPanel.xml";
        }

        bool Contains(StringView text, StringView part) {
            return text.find(part) != StringView::npos;
        }

        /// The row of the Hotkeys table of the first command whose shortcut can be changed; the table lists what the host offers
        size_t FirstRebindableRow() {
            size_t row = 0;
            for (const EditorCommand& command : GetEditorCommands()) {
                if (!IsEditorCommandAvailable(command.id.ToStringView())) {
                    continue;
                }
                if (command.rebindable) {
                    return row;
                }
                ++row;
            }
            return row;
        }

        PoolString FirstRebindableCommand() {
            for (const EditorCommand& command : GetEditorCommands()) {
                if (command.rebindable && IsEditorCommandAvailable(command.id.ToStringView())) {
                    return command.id;
                }
            }
            return {};
        }

    }  // namespace

    /// The shipped `PreferencesPanel.xml` hosted by a real `AssetPanelWidget` over the real `PreferencesPanelModel` and a fake editor host, in an ImGui context with
    /// no backend and the keyboard navigation of the editor, driven by the labels of `ImGuiItemIndex` with the mouse and the keyboard of ImGui
    class PreferencesPanelAssetTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("prefs_asset_config");
            _settingsDir = TestTempDirectory("prefs_asset_settings");
            MakeEmptyDirectory(_dir);
            MakeEmptyDirectory(_settingsDir);
            WriteFile(_dir / "PreferencesPanel.xml", ReadFile(ShippedAssetFile()));
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _host.emplace(_settingsDir);
            _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*_host);

            StartImGui({.displaySize = kDisplaySize, .configFlags = ImGuiConfigFlags_NavEnableKeyboard});

            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kPanelConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            Settle();
        }

        void TearDown() override {
            _widget.Reset();
            StopImGui();
            _hostHandle.Reset();
            _host.reset();
            RemoveDirectory(_dir);
            RemoveDirectory(_settingsDir);
        }

        void OnDraw() override {
            _widget->Update();
        }

        /// Shows the window the way the menu item and Ctrl+, do
        void OpenWindow() {
            EditorCommandEvent::Emit(EditorCommandIds::kViewPreferences);
            Settle();
        }

        /// The Rebind button of row @p row; the buttons of the rows share their label
        void ClickRebind(size_t row) {
            const ImGuiItemRecord* const button = FindNth(kRebindButton, row);
            ASSERT_NE(button, nullptr) << row;
            ClickItem(*button);
        }

        /// The second tab of the bar, found by ImGui's own tab list: a tab item is not in the item index
        void ClickHotkeysTab() {
            const ImGuiWindow* window = ImGui::FindWindowByName(String(kWindowLabel).c_str());
            ASSERT_NE(window, nullptr);
            const ImGuiTabBar* bar = nullptr;
            for (const ImGuiTabBar& candidate : ImGui::GetCurrentContext()->TabBars.Buf) {
                bar = &candidate;
            }
            ASSERT_NE(bar, nullptr);
            ASSERT_EQ(bar->Tabs.Size, 2);
            const ImGuiTabItem& tab = bar->Tabs[1];
            ClickAt(ImVec2(bar->BarRect.Min.x + tab.Offset + tab.Width * 0.5f, (bar->BarRect.Min.y + bar->BarRect.Max.y) * 0.5f));
        }

        /// The Rebind dialog is open while its Cancel button was drawn
        bool RebindDialogOpen() {
            return Shows(kCancelButton);
        }

        EditorPreferences StoredPreferences() const {
            EditorSettings settings(_settingsDir);
            settings.Load();
            return settings.GetPreferences();
        }

        Optional<KeyChord> StoredChord(PoolString command) const {
            EditorSettings settings(_settingsDir);
            settings.Load();
            return settings.GetHotkeys().GetChord(command);
        }

        Path _dir;
        Path _settingsDir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _hostHandle;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(PreferencesPanelAssetTest, TheFileLoadsWithNoIssueAndTheWindowStartsHiddenAndOpensWithTheViewPreferencesCommand) {
        EXPECT_TRUE(_widget->GetHolder().Issues().empty());
        EXPECT_FALSE(_widget->IsOpen());
        EXPECT_FALSE(Shows("##fontScale"));

        OpenWindow();
        EXPECT_TRUE(_widget->IsOpen());
        EXPECT_TRUE(Shows("##fontScale"));
        EXPECT_TRUE(Shows("##externalEditor")) << "a desktop can start the program";
        const ImGuiWindow* window = ImGui::FindWindowByName(String(kWindowLabel).c_str());
        ASSERT_NE(window, nullptr);
        EXPECT_EQ(window->DockId, 0u) << "a window of its own";

        // The same command closes it: the menu item and Ctrl+, toggle the window
        EditorCommandEvent::Emit(EditorCommandIds::kViewPreferences);
        Settle();
        EXPECT_FALSE(_widget->IsOpen());
    }

    /// The same panel in the browser editor: the host is set before the fixture makes the widget
    class PreferencesPanelBrowserTest : public PreferencesPanelAssetTest {
    protected:
        ScopedEditorHost _browser{EditorHostKind::Browser};
    };

    TEST_F(PreferencesPanelBrowserTest, ThePageThatCannotStartAProgramAsksForNoneToOpenFiles) {
        OpenWindow();
        EXPECT_TRUE(Shows("##viewportGrid"));
        EXPECT_FALSE(Shows("##externalEditor"));
        EXPECT_FALSE(Shows("Autostart MCP")) << "a page serves no socket";
    }

    TEST_F(PreferencesPanelAssetTest, ReleasingTheFontScaleSliderAppliesTheValueAndSavesItThroughTheCommand) {
        OpenWindow();
        const ImGuiItemRecord* slider = Find("##fontScale");
        ASSERT_NE(slider, nullptr);
        const float stored = StoredPreferences().fontScale;

        ClickAt(ImVec2(slider->maxX - kSliderEdgeInset, slider->CenterY()));

        EXPECT_FLOAT_EQ(_host->settings->GetPreferences().fontScale, kMaxFontScale);
        EXPECT_GT(_host->preferencesNotified, 0);
        EXPECT_NE(StoredPreferences().fontScale, stored);
        EXPECT_FLOAT_EQ(StoredPreferences().fontScale, kMaxFontScale);
    }

    TEST_F(PreferencesPanelAssetTest, TheGridStepSliderIsThereOnlyWhileTheGridIsOn) {
        OpenWindow();
        ASSERT_FALSE(Shows("##viewportGridStep"));

        ASSERT_NO_FATAL_FAILURE(Click("Show a grid over the image"));
        EXPECT_TRUE(Shows("##viewportGridStep"));
        EXPECT_TRUE(StoredPreferences().viewportGrid) << "a checkbox is saved at once";
    }

    TEST_F(PreferencesPanelAssetTest, TheAutostartMcpCheckboxIsFoundByItsLabelAndStoresThePreference) {
        OpenWindow();
        ASSERT_FALSE(StoredPreferences().autostartMcp);
        ASSERT_NO_FATAL_FAILURE(Click("Autostart MCP"));
        EXPECT_TRUE(StoredPreferences().autostartMcp);
    }

    TEST_F(PreferencesPanelAssetTest, ThePickedLayoutIsAppliedAndSavedAtOnce) {
        OpenWindow();
        ASSERT_EQ(_host->settings->GetPreferences().layout, EditorLayoutChoice::Auto);
        // A combo's own item has no label in the index: it is the one drawn right after the font scale slider
        const ImGuiItemRecord* slider = Find("##fontScale");
        ASSERT_NE(slider, nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickItem(*(slider + 1)));
        ASSERT_NO_FATAL_FAILURE(Click("Phone"));

        EXPECT_EQ(_host->settings->GetPreferences().layout, EditorLayoutChoice::Phone);
        EXPECT_GT(_host->preferencesNotified, 0);
        EXPECT_EQ(StoredPreferences().layout, EditorLayoutChoice::Phone);
    }

    TEST_F(PreferencesPanelAssetTest, TextTypedIntoAFieldIsStoredWhenTheCommandClosesTheWindow) {
        OpenWindow();
        ASSERT_NO_FATAL_FAILURE(Click("##externalEditor"));
        ImGui::GetIO().AddInputCharactersUTF8("code {file}");
        Frame();

        EditorCommandEvent::Emit(EditorCommandIds::kViewPreferences);
        Settle();

        ASSERT_FALSE(_widget->IsOpen());
        EXPECT_EQ(StoredPreferences().externalEditor, "code {file}");
    }

    TEST_F(PreferencesPanelAssetTest, TheTabsSwitchBetweenTheGeneralFieldsAndTheHotkeyTable) {
        OpenWindow();
        ASSERT_TRUE(Shows("##fontScale"));
        EXPECT_FALSE(Shows("Reset all"));

        ASSERT_NO_FATAL_FAILURE(ClickHotkeysTab());
        EXPECT_FALSE(Shows("##fontScale"));
        EXPECT_TRUE(Shows("Reset all"));
        EXPECT_TRUE(Shows(kRebindButton));
    }

    TEST_F(PreferencesPanelAssetTest, ARebindClickOpensTheDialogAndAPressedChordIsBoundAndSaved) {
        OpenWindow();
        ASSERT_NO_FATAL_FAILURE(ClickHotkeysTab());
        const PoolString command = FirstRebindableCommand();
        ASSERT_NO_FATAL_FAILURE(ClickRebind(FirstRebindableRow()));
        ASSERT_TRUE(RebindDialogOpen());

        PressKey(kNewChord.key);

        EXPECT_FALSE(RebindDialogOpen());
        ASSERT_TRUE(StoredChord(command).has_value());
        EXPECT_EQ(*StoredChord(command), kNewChord);
    }

    TEST_F(PreferencesPanelAssetTest, EscClosesTheRebindDialogAndTheNextRebindOpensItAgain) {
        OpenWindow();
        ASSERT_NO_FATAL_FAILURE(ClickHotkeysTab());
        ASSERT_NO_FATAL_FAILURE(ClickRebind(FirstRebindableRow()));
        ASSERT_TRUE(RebindDialogOpen());

        PressKey(ImGuiKey_Escape);
        EXPECT_FALSE(RebindDialogOpen());

        ASSERT_NO_FATAL_FAILURE(ClickRebind(FirstRebindableRow()));
        EXPECT_TRUE(RebindDialogOpen());
    }

    TEST_F(PreferencesPanelAssetTest, SpaceAndEnterWhileCapturingAreRefusedAsChordsAndDoNotPressTheCancelButton) {
        OpenWindow();
        ASSERT_NO_FATAL_FAILURE(ClickHotkeysTab());
        ASSERT_NO_FATAL_FAILURE(ClickRebind(FirstRebindableRow()));
        ASSERT_TRUE(RebindDialogOpen());

        // A key of the keyboard navigation shows its cursor, which is what lets Space and Enter press the focused item
        PressKey(ImGuiKey_DownArrow);
        ASSERT_TRUE(RebindDialogOpen());
        PressKey(ImGuiKey_Space);
        EXPECT_TRUE(RebindDialogOpen()) << "Space pressed the focused Cancel button";
        PressKey(ImGuiKey_Enter);
        EXPECT_TRUE(RebindDialogOpen()) << "Enter pressed the focused Cancel button";
    }

}  // namespace BECore::Tests
