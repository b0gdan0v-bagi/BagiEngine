#include <BECore/Config/ConfigManager.h>
#include <BECore/Cook/ContentCook.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/RefCounted/New.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PanelAssets/PanelControl.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr StringView kConfigName = "ControlPanel";
        constexpr StringView kOpenCommand = "view.fileChanges";
        constexpr StringView kRescan = "fileChanges.rescan";
        constexpr StringView kApplyAll = "fileChanges.applyAll";

        /// `{}` slots: the window kind, the `open` attribute, the `command` attribute and the command of the one button
        constexpr const char* kAsset = R"(<PanelAsset id="Control" title="Control title" window="{}" open="{}" {}>
  <sources><source name="a" model="CountingPanelModel"/></sources>
  <elements>
    <element type="PanelButton" id="go" text="Go" command="{}"/>
  </elements>
</PanelAsset>)";

        String Asset(StringView command = kRescan, StringView window = "Docked", StringView open = "true", StringView commandAttribute = R"(command="view.fileChanges")") {
            return Format(kAsset, window, open, commandAttribute, command);
        }

        bool Names(Span<const String> commands, StringView id) {
            for (const String& command : commands) {
                if (StringView(command) == id) {
                    return true;
                }
            }
            return false;
        }

        bool Names(const Vector<String>& commands, StringView id) {
            return Names(Span<const String>(commands.data(), commands.size()), id);
        }

    }  // namespace

    /// The widget in an ImGui context of its own with no backend, reading a config folder of its own
    class PanelControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("panel_control");
            MakeEmptyDirectory(_dir);
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
        }

        void TearDown() override {
            _widget.Reset();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            RemoveDirectory(_dir);
        }

        void Start(StringView text) {
            WriteFile(_dir / "ControlPanel.xml", text);
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(kConfigName);
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            Frame();
        }

        /// A saved edit of the file, as the file watcher would deliver it
        void Edit(StringView text) {
            WriteFile(_dir / "ControlPanel.xml", text);
            ASSERT_TRUE(_manager.ReloadConfig(PoolString::Intern(kConfigName)));
            Frame();
            Frame();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Render();
        }

        static IPanelControl* Panel() {
            return PanelControlRegistry::GetInstance().Find(kConfigName);
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(PanelControlTest, AWidgetJoinsWithWhatItsAssetSaysAndLeavesWithItsLife) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset()));

        const IPanelControl* panel = Panel();
        ASSERT_NE(panel, nullptr);
        EXPECT_EQ(panel, static_cast<const IPanelControl*>(_widget.Get()));
        EXPECT_EQ(StringView(panel->GetPanelId()), kConfigName);
        EXPECT_EQ(StringView(panel->GetPanelTitle()), "Control title");
        EXPECT_EQ(panel->GetWindowKind(), PanelWindowKind::Docked);
        EXPECT_EQ(StringView(panel->GetOpenCommand()), kOpenCommand);
        EXPECT_TRUE(panel->IsPanelOpen());
        EXPECT_TRUE(Names(panel->GetPanelCommands(), kRescan));
        EXPECT_TRUE(Names(panel->GetPanelCommands(), kOpenCommand));
        ASSERT_NE(panel->GetPanelAsset(), nullptr);
        EXPECT_EQ(panel->GetPanelAsset()->title, "Control title");
        EXPECT_TRUE(panel->GetPanelSources().Contains("a")) << "the sources its models registered, not the global ones";
        EXPECT_FALSE(PanelDataSources::GetInstance().Contains("a"));

        _widget.Reset();
        EXPECT_EQ(Panel(), nullptr);
        EXPECT_TRUE(PanelControlRegistry::GetInstance().GetEntries().empty());
    }

    TEST_F(PanelControlTest, TheOpenFlagFollowsTheOpenCommand) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset(kRescan, "Docked", "false")));
        ASSERT_NE(Panel(), nullptr);
        EXPECT_FALSE(Panel()->IsPanelOpen());

        EditorCommandEvent::Emit(PoolString::Intern(kOpenCommand));
        EXPECT_TRUE(Panel()->IsPanelOpen());

        EditorCommandEvent::Emit(PoolString::Intern(kOpenCommand));
        EXPECT_FALSE(Panel()->IsPanelOpen());
    }

    TEST_F(PanelControlTest, ADialogsHostIsAlwaysOpenAndSaysNoOpenCommand) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset(kRescan, "Dialogs", "true", "")));
        ASSERT_NE(Panel(), nullptr);
        EXPECT_EQ(Panel()->GetWindowKind(), PanelWindowKind::Dialogs);
        EXPECT_TRUE(Panel()->IsPanelOpen());
        EXPECT_TRUE(Panel()->GetOpenCommand().empty());
    }

    TEST_F(PanelControlTest, FindOwnersFindsTheAssetThatNamesACommandAndNobodyForAnotherOne) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset(kRescan, "Docked", "false")));
        const PanelControlRegistry& registry = PanelControlRegistry::GetInstance();

        const Vector<IPanelControl*> owners = registry.FindOwners(kRescan);
        ASSERT_EQ(owners.size(), 1u);
        EXPECT_EQ(owners.front(), Panel());
        EXPECT_TRUE(registry.FindOwners(kApplyAll).empty());
        // The open command of a closed panel is what makes it open, so the panel does not own it
        EXPECT_TRUE(registry.FindOwners(kOpenCommand).empty());
    }

    TEST_F(PanelControlTest, AReloadedAssetThatNamesAnotherCommandUpdatesTheList) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset(kRescan)));
        ASSERT_TRUE(Names(Panel()->GetPanelCommands(), kRescan));

        ASSERT_NO_FATAL_FAILURE(Edit(Asset(kApplyAll)));

        ASSERT_NE(Panel(), nullptr);
        EXPECT_TRUE(Names(Panel()->GetPanelCommands(), kApplyAll));
        EXPECT_FALSE(Names(Panel()->GetPanelCommands(), kRescan));
        EXPECT_EQ(PanelControlRegistry::GetInstance().GetEntries().size(), 1u);
    }

    TEST_F(PanelControlTest, APanelTheHostDoesNotOfferNeverJoins) {
        // A browser cannot watch files, so `view.fileChanges` is no command there and the asset that names it is not hosted
        const ScopedEditorHost browser(EditorHostKind::Browser);
        ASSERT_NO_FATAL_FAILURE(Start(Asset()));

        EXPECT_EQ(Panel(), nullptr);
        EXPECT_TRUE(PanelControlRegistry::GetInstance().GetEntries().empty());
    }

    TEST_F(PanelControlTest, EveryCommandAnAssetNamesIsCollectedOnceWhateverTheElement) {
        const PanelLoadResult loaded = LoadPanelAsset(R"(<PanelAsset id="Test" title="T" command="x.toggle" open="true">
  <elements>
    <element type="PanelButton" id="b1" text="One" command="x.button"/>
    <element type="PanelButton" id="b2" text="Two" command="x.button"/>
    <element type="PanelInput" id="in" bind="s.text" submitCommand="x.submit" commitCommand="x.commitInput"/>
    <element type="PanelNumber" id="num" bind="s.n" commitCommand="x.commitNumber"/>
    <element type="PanelPopup" id="p" title="P" open="s.flag" closeCommand="x.closePopup"/>
    <element type="PanelDropdown" id="d" text="D" openCommand="x.openDropdown"/>
    <element type="PanelTable" id="t" source="s.rows">
      <columns><column type="Button" id="cell" field="name" command="x.cell"/></columns>
    </element>
  </elements>
</PanelAsset>)");
        ASSERT_TRUE(loaded.asset);

        const Vector<String> commands = CollectPanelCommands(*loaded.asset);

        const StringView expected[] = {"x.toggle", "x.button", "x.submit", "x.commitInput", "x.commitNumber", "x.closePopup", "x.openDropdown", "x.cell"};
        EXPECT_EQ(commands.size(), std::size(expected));
        for (const StringView id : expected) {
            EXPECT_TRUE(Names(commands, id)) << String(id).c_str();
        }
    }

    TEST_F(PanelControlTest, TheCommandsOfAMenuBarAreCollected) {
        const PanelLoadResult loaded = LoadPanelAsset(R"(<PanelAsset id="Test" title="T" window="Bar" open="true">
  <elements>
    <element type="PanelMenu" id="m" title="Menu" openCommand="x.menuOpened"><elements>
      <element type="PanelMenuItem" id="one" text="One" command="x.item"/>
      <element type="PanelMenuItems" id="rows" source="s.rows" itemField="name" command="x.row"/>
    </elements></element>
  </elements>
</PanelAsset>)");
        ASSERT_TRUE(loaded.asset);

        const Vector<String> commands = CollectPanelCommands(*loaded.asset);

        EXPECT_EQ(commands.size(), 3u);
        EXPECT_TRUE(Names(commands, "x.menuOpened"));
        EXPECT_TRUE(Names(commands, "x.item"));
        EXPECT_TRUE(Names(commands, "x.row"));
    }

    /// The shipped panels name rows of the table, which the loader checks; the helper must see the same names
    TEST_F(PanelControlTest, EveryShippedPanelYieldsOnlyRowsOfTheCommandTable) {
        String error;
        const Path folder = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
        const Vector<Path> files = ListContentFiles(folder, error);
        ASSERT_TRUE(error.empty()) << error.c_str();
        ASSERT_FALSE(files.empty());

        for (const Path& file : files) {
            const String name(file.View());
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(folder / file.View()));
            ASSERT_TRUE(loaded.asset) << name.c_str();
            const Vector<String> commands = CollectPanelCommands(*loaded.asset);
            for (const String& command : commands) {
                EXPECT_NE(FindEditorCommand(command), nullptr) << name.c_str() << ": " << command.c_str();
            }
            if (!loaded.asset->command.empty()) {
                EXPECT_TRUE(Names(commands, loaded.asset->command)) << name.c_str();
            }
        }
    }

}  // namespace BECore::Tests
