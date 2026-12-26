#include <Apps/AppEditorTools.h>
#include <Apps/AppManager.h>
#include <BECore/AppControlTest.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/PanelHotReloadProbe.h>
#include <BECore/RefCounted/New.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/ConfigEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Generated/PanelHotReloadProbe.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr float kSearchStep = 6.0f;
        constexpr const char* kWindowName = "###Hot";
        constexpr const char* kBannerWindowName = "###HotPanel";
        constexpr StringView kConfigName = "HotPanel";
        const PoolString kConfig = "HotPanel"_intern;

        /// `{}` slots: the window title, the button text, the model class of the source, the name of the source
        constexpr const char* kAsset = R"(<PanelAsset id="Hot" title="{}" command="view.fileChanges" open="true" width="300" height="200">
  <sources><source name="{}" model="{}"/></sources>
  <elements>
    <element type="PanelButton" id="go" text="{}" command="fileChanges.rescan"/>
  </elements>
</PanelAsset>)";

        constexpr const char* kBadAsset = R"(<PanelAsset id="Hot" title="Broken" command="view.fileChanges" open="true">
  <elements>
    <element type="PanelNobody" id="go"/>
  </elements>
</PanelAsset>)";

        constexpr const char* kClosedAsset = R"(<PanelAsset id="Hot" title="Closed" command="view.fileChanges" open="false">
  <sources><source name="a" model="CountingPanelModel"/></sources>
  <elements>
    <element type="PanelButton" id="go" text="Go" command="fileChanges.rescan"/>
  </elements>
</PanelAsset>)";

        /// `{}` slot: the binding of `titleBind`; the source `a` is a `ProbePanelModel`, whose text field `lastCommand` is the last command it was told
        constexpr const char* kTitledAsset = R"(<PanelAsset id="Hot" title="Plain" titleBind="{}" command="view.fileChanges" open="true" width="300" height="200">
  <sources><source name="a" model="ProbePanelModel"/></sources>
  <elements>
    <element type="PanelButton" id="go" text="Go" command="fileChanges.rescan"/>
  </elements>
</PanelAsset>)";

        /// `{}` slots: the title and the `open` attribute; the source `a` is a `HookPanelModel`
        constexpr const char* kHookAsset = R"(<PanelAsset id="Hot" title="{}" command="view.fileChanges" open="{}" width="300" height="200">
  <sources><source name="a" model="HookPanelModel"/></sources>
  <elements>
    <element type="PanelButton" id="go" text="Go" command="fileChanges.rescan"/>
  </elements>
</PanelAsset>)";

        /// `{}` slots: the `window` kind and the `command` of the asset; the source `a` is a `DialogPanelModel` whose bool is true, so the popup is open at once
        constexpr const char* kWindowKindAsset = R"(<PanelAsset id="Hot" title="Kinds" window="{}" command="{}" open="true" width="300" height="200">
  <sources><source name="a" model="DialogPanelModel"/></sources>
  <elements>
    <element type="PanelPopup" id="dialog" title="Sure?" open="a.dialog">
      <elements><element type="PanelButton" id="yes" text="Yes" command="fileChanges.rescan"/></elements>
    </element>
  </elements>
</PanelAsset>)";
        constexpr const char* kPopupWindowName = "Sure?##dialog";

        /// The host of `kWindowKindAsset` before it has its dialog
        constexpr const char* kEmptyDialogsAsset = R"(<PanelAsset id="Hot" title="Kinds" window="Dialogs" open="true">
  <sources><source name="a" model="DialogPanelModel"/></sources>
  <elements/>
</PanelAsset>)";

        constexpr const char* kBarHostName = "###BarHost";
        constexpr ImVec2 kBarHostSize{300.0f, 120.0f};

        /// `{}` slots: the source's model and the element's button text; a `Bar` has no window and no command
        constexpr const char* kBarAsset = R"(<PanelAsset id="Hot" title="Bar" window="Bar" open="true">
  <sources><source name="a" model="{}"/></sources>
  <elements>
    <element type="PanelButton" id="go" text="{}" command="fileChanges.rescan"/>
  </elements>
</PanelAsset>)";

        /// `{}` slot: the command of the button; the source `a` is a model a game would make, and its text is the title
        constexpr const char* kGameAsset = R"(<PanelAsset id="Hot" title="Plain" titleBind="a.status" command="view.fileChanges" open="true" width="300" height="200">
  <sources><source name="a" model="GameStylePanelModel"/></sources>
  <elements>
    <element type="PanelButton" id="go" text="Deal" command="{}"/>
  </elements>
</PanelAsset>)";

        constexpr StringView kDeal = "fakecontrollable.deal";

        constexpr int kSteadyFrames = 8;

        /// Desktop coordinates of `FakeViewportPlatform`: its one monitor, and the main window before and after a move, away from the desktop's origin
        constexpr ImVec2 kMonitorSize{4000.0f, 3000.0f};
        constexpr ImVec2 kMainWindowPos{600.0f, 400.0f};
        constexpr ImVec2 kMovedMainWindowPos{1500.0f, 900.0f};

        /// ImGui's multi-viewport platform with no OS behind it, for the current context, which has had no `NewFrame` yet and outlives this object
        class FakeViewportPlatform {
        public:
            FakeViewportPlatform() {
                ImGuiIO& io = ImGui::GetIO();
                io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
                io.BackendFlags |= ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports;
                ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
                ImGuiPlatformMonitor monitor;
                monitor.MainSize = monitor.WorkSize = kMonitorSize;
                platform.Monitors.push_back(monitor);
                platform.Platform_CreateWindow = [](ImGuiViewport*) { ++Installed().createdWindows; };
                platform.Platform_DestroyWindow = [](ImGuiViewport* viewport) { viewport->PlatformUserData = viewport->PlatformHandle = nullptr; };
                platform.Platform_ShowWindow = [](ImGuiViewport*) {};
                platform.Platform_SetWindowTitle = [](ImGuiViewport*, const char*) {};
                platform.Platform_SetWindowPos = [](ImGuiViewport*, ImVec2) {};
                platform.Platform_GetWindowPos = [](ImGuiViewport* viewport) { return viewport == ImGui::GetMainViewport() ? Installed().mainPos : viewport->Pos; };
                platform.Platform_SetWindowSize = [](ImGuiViewport*, ImVec2) {};
                platform.Platform_GetWindowSize = [](ImGuiViewport* viewport) { return viewport->Size; };
                ImGui::GetMainViewport()->PlatformUserData = this;
            }

            FakeViewportPlatform(const FakeViewportPlatform&) = delete;
            FakeViewportPlatform& operator=(const FakeViewportPlatform&) = delete;

            /// ImGui refuses to end a context that still holds platform data
            ~FakeViewportPlatform() {
                ImGui::DestroyPlatformWindows();
            }

            /// Where the main window stands; the next `NewFrame` reads it
            ImVec2 mainPos = kMainWindowPos;
            int createdWindows = 0;

        private:
            static FakeViewportPlatform& Installed() {
                return *static_cast<FakeViewportPlatform*>(ImGui::GetMainViewport()->PlatformUserData);
            }
        };

        String Asset(StringView title, StringView button, StringView model = "CountingPanelModel", StringView source = "a") {
            return Format(kAsset, title, source, model, button);
        }

    }  // namespace

    /// The widget in an ImGui context of its own with no backend, reading a config folder of its own through a `ConfigManager` of its own
    class PanelAssetHotReloadTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            DialogPanelModel::commands = 0;
            CountingPanelModel::Reset();
            ReloadingPanelModel::Reset();
            _dir = TestTempDirectory("panel_hot");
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

        /// Writes the file, then starts the manager and the widget over it
        void Start(StringView text) {
            WriteFile(_dir / "HotPanel.xml", text);
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(kConfigName);
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            Settle();
        }

        /// A saved edit of the file, as the file watcher would deliver it
        void Edit(StringView text) {
            WriteFile(_dir / "HotPanel.xml", text);
            ASSERT_TRUE(_manager.ReloadConfig(kConfig));
            Settle();
        }

        void Settle() {
            Frame();
            Frame();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            if (_hostBar) {
                // What a C++ window does: its own window, the bar drawn into it
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kBarHostSize);
                if (ImGui::Begin(kBarHostName)) {
                    _barDrawn = PanelBarsRegistry::Draw(kConfigName);
                }
                ImGui::End();
            }
            ImGui::Render();
            // `NewFrame` asserts that the frame before it did this
            if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
                ImGui::UpdatePlatformWindows();
            }
        }

        static ImGuiWindow* Window() {
            return ImGui::FindWindowByName(kWindowName);
        }

        static float ContentHeight() {
            const ImGuiWindow* window = Window();
            return window != nullptr ? window->ContentSize.y : 0.0f;
        }

        static ImGuiWindow* BarHost() {
            return ImGui::FindWindowByName(kBarHostName);
        }

        /// The id of a control: the element id and the label hashed onto the id of the window
        static ImGuiID ButtonId(const char* label, const ImGuiWindow* window = Window()) {
            if (window == nullptr) {
                return 0;
            }
            return ImHashStr(label, 0, ImHashStr("go", 0, window->ID));
        }

        /// A point of the window where the mouse is over the control @p id, found by moving it over the window; none when no point is
        Optional<ImVec2> TryLocate(ImGuiID id, const ImGuiWindow* window = Window()) {
            if (window == nullptr || id == 0) {
                return std::nullopt;
            }
            const ImVec2 from = window->Pos;
            const ImVec2 to(from.x + window->Size.x, from.y + window->Size.y);
            ImGuiIO& io = ImGui::GetIO();
            for (float y = from.y; y < to.y; y += kSearchStep) {
                for (float x = from.x; x < to.x; x += kSearchStep) {
                    io.AddMousePosEvent(x, y);
                    Settle();
                    if (ImGui::GetCurrentContext()->HoveredId == id) {
                        return ImVec2(x, y);
                    }
                }
            }
            return std::nullopt;
        }

        void ClickAt(ImVec2 point) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(point.x, point.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Frame();
        }

        static void Command(PoolString id) {
            EditorCommandEvent::Emit(id);
        }

        /// Whether a window of the test draws the bar of the asset each frame, and what `PanelBarsRegistry::Draw` answered last
        bool _hostBar = false;
        bool _barDrawn = false;
        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(PanelAssetHotReloadTest, AGoodFileIsDrawnAndAClickReachesTheModelThroughTheCommand) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset("Good title", "Go")));
        ASSERT_NE(Window(), nullptr);
        EXPECT_TRUE(_widget->GetHolder().Issues().empty());
        EXPECT_EQ(CountingPanelModel::created, 1);

        const Optional<ImVec2> point = TryLocate(ButtonId("Go"));
        ASSERT_TRUE(point.has_value()) << "the button is not at the id of its asset's ids";
        ClickAt(*point);

        EXPECT_EQ(CountingPanelModel::commands, 1);
    }

    TEST_F(PanelAssetHotReloadTest, AChangedFileShowsTheNewTextAfterTheChangeEvent) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset("Old title", "Go")));
        ASSERT_NE(Window(), nullptr);
        EXPECT_TRUE(TryLocate(ButtonId("Go")).has_value());

        ASSERT_NO_FATAL_FAILURE(Edit(Asset("New title", "Run")));

        ASSERT_NE(Window(), nullptr);
        EXPECT_TRUE(TryLocate(ButtonId("Run")).has_value());
        EXPECT_FALSE(TryLocate(ButtonId("Go")).has_value());
    }

    TEST_F(PanelAssetHotReloadTest, ABrokenFileShowsTheBannerAndTheOldContentBelowItAndARestoredOneClearsIt) {
        const String good = Asset("Good title", "Go");
        ASSERT_NO_FATAL_FAILURE(Start(good));
        const float clean = ContentHeight();

        ASSERT_NO_FATAL_FAILURE(Edit(kBadAsset));
        EXPECT_FALSE(_widget->GetHolder().Issues().empty());
        EXPECT_GT(ContentHeight(), clean) << "no banner";
        EXPECT_TRUE(TryLocate(ButtonId("Go")).has_value()) << "the last good asset is not drawn below the banner";

        // A file that could not be read at all: the manager tells the panel why
        ConfigEvents::ConfigReloadFailedEvent::Emit(kConfig, String("not well-formed"));
        EXPECT_EQ(_widget->GetHolder().Failure(), "not well-formed");

        ASSERT_NO_FATAL_FAILURE(Edit(good));
        EXPECT_TRUE(_widget->GetHolder().Issues().empty());
        EXPECT_TRUE(_widget->GetHolder().Failure().empty());
        EXPECT_FLOAT_EQ(ContentHeight(), clean);
    }

    TEST_F(PanelAssetHotReloadTest, AFailureToldAfterAGoodEditWithinOneFrameStillShowsTheBanner) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset("Good title", "Go")));

        // Both events arrive before the panel's next Update: the load of the good file must not wipe the failure that came after it
        WriteFile(_dir / "HotPanel.xml", Asset("Newer title", "Run"));
        ASSERT_TRUE(_manager.ReloadConfig(kConfig));
        ConfigEvents::ConfigReloadFailedEvent::Emit(kConfig, String("not well-formed"));
        Settle();

        EXPECT_EQ(_widget->GetHolder().Failure(), "not well-formed");
        EXPECT_TRUE(TryLocate(ButtonId("Run")).has_value()) << "the good edit was lost";
    }

    TEST_F(PanelAssetHotReloadTest, AFirstLoadThatFailedShowsTheBannerAloneAndAFixedFileDrawsTheAsset) {
        ASSERT_NO_FATAL_FAILURE(Start(kBadAsset));
        // Without an asset the window has no asset id to be named by: the config name stands in
        EXPECT_NE(ImGui::FindWindowByName(kBannerWindowName), nullptr);
        EXPECT_TRUE(_widget->IsOpen());
        EXPECT_FALSE(_widget->GetHolder().Current());
        EXPECT_FALSE(TryLocate(ButtonId("Go")).has_value());

        ASSERT_NO_FATAL_FAILURE(Edit(Asset("Fixed", "Go")));
        EXPECT_TRUE(TryLocate(ButtonId("Go")).has_value());
    }

    TEST_F(PanelAssetHotReloadTest, AModelOfAnUnchangedSourceKeepsItsInstanceAcrossAReload) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset("One", "Go")));
        ASSERT_EQ(CountingPanelModel::created, 1);

        ASSERT_NO_FATAL_FAILURE(Edit(Asset("Two", "Go")));
        EXPECT_EQ(CountingPanelModel::created, 1) << "the model was made again";
        EXPECT_EQ(CountingPanelModel::alive, 1);

        ASSERT_NO_FATAL_FAILURE(Edit(Asset("Two", "Go", "CountingPanelModel", "renamed")));
        EXPECT_EQ(CountingPanelModel::created, 2);
        EXPECT_EQ(CountingPanelModel::alive, 1) << "the model of the old source name lives on";

        ASSERT_NO_FATAL_FAILURE(Edit(Asset("Two", "Go", "ProbePanelModel", "renamed")));
        EXPECT_EQ(CountingPanelModel::alive, 0);
    }

    TEST_F(PanelAssetHotReloadTest, AReloadThatDropsTheModelDuringItsCommandDoesNotDestroyItWhileItRuns) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset("One", "Go", "ReloadingPanelModel")));
        ASSERT_EQ(ReloadingPanelModel::alive, 1);
        // What applying the panel's own file does from a command: the file changes and the manager announces it from inside the command
        ReloadingPanelModel::hook = [this] {
            WriteFile(_dir / "HotPanel.xml", Asset("Two", "Go", "CountingPanelModel", "renamed"));
            EXPECT_TRUE(_manager.ReloadConfig(kConfig));
        };

        Command(EditorCommandIds::kFileChangesRescan);

        EXPECT_EQ(ReloadingPanelModel::commandsFinished, 1);
        EXPECT_EQ(ReloadingPanelModel::destroyedInCommand, 0) << "the model was destroyed while its command ran";
        EXPECT_EQ(ReloadingPanelModel::alive, 0) << "the reload was not applied after the command";
        EXPECT_EQ(CountingPanelModel::alive, 1);
    }

    TEST_F(PanelAssetHotReloadTest, ClosedDrawsNothingAndNoCommandReachesAModelButTheOpenCommandOpens) {
        ASSERT_NO_FATAL_FAILURE(Start(kClosedAsset));
        EXPECT_FALSE(_widget->IsOpen());
        EXPECT_EQ(Window(), nullptr);
        EXPECT_EQ(CountingPanelModel::updates, 0);

        Command(EditorCommandIds::kFileChangesRescan);
        EXPECT_EQ(CountingPanelModel::commands, 0);

        Command(EditorCommandIds::kViewFileChanges);
        Settle();
        EXPECT_TRUE(_widget->IsOpen());
        EXPECT_NE(Window(), nullptr);
        EXPECT_GT(CountingPanelModel::updates, 0);
        Command(EditorCommandIds::kFileChangesRescan);
        EXPECT_EQ(CountingPanelModel::commands, 1);

        Command(EditorCommandIds::kViewFileChanges);
        EXPECT_FALSE(_widget->IsOpen());
        Command(EditorCommandIds::kFileChangesRescan);
        EXPECT_EQ(CountingPanelModel::commands, 1);
    }

    TEST_F(PanelAssetHotReloadTest, TheModelsAreToldEveryChangeOfTheOpenFlagAndEveryDrawnFrameEnds) {
        HookPanelModel::log.clear();
        ASSERT_NO_FATAL_FAILURE(Start(String(Format(kHookAsset, "Hook", "false"))));
        Settle();
        EXPECT_EQ(HookPanelModel::log, "") << "a closed panel is neither updated nor told anything";

        Command(EditorCommandIds::kViewFileChanges);
        Settle();
        EXPECT_EQ(HookPanelModel::log, "+UEUE");

        HookPanelModel::log.clear();
        Command(EditorCommandIds::kViewFileChanges);
        Settle();
        EXPECT_EQ(HookPanelModel::log, "-");
    }

    TEST_F(PanelAssetHotReloadTest, AnAssetThatOpensAtStartTellsTheModelOnTheFirstFrame) {
        HookPanelModel::log.clear();
        ASSERT_NO_FATAL_FAILURE(Start(String(Format(kHookAsset, "Hook", "true"))));
        EXPECT_EQ(HookPanelModel::log, "+UEUE");
    }

    TEST_F(PanelAssetHotReloadTest, TheCloseButtonOfTheWindowIsToldOnceAndStopsTheUpdates) {
        HookPanelModel::log.clear();
        ASSERT_NO_FATAL_FAILURE(Start(String(Format(kHookAsset, "Hook", "true"))));
        ImGuiWindow* window = Window();
        ASSERT_NE(window, nullptr);

        const Optional<ImVec2> point = TryLocate(window->GetID("#CLOSE"));
        ASSERT_TRUE(point.has_value()) << "the close button was not found";
        HookPanelModel::log.clear();
        ClickAt(*point);
        EXPECT_FALSE(_widget->IsOpen());
        EXPECT_EQ(HookPanelModel::log.find('-'), HookPanelModel::log.rfind('-')) << "told twice: " << HookPanelModel::log;
        EXPECT_NE(HookPanelModel::log.find('-'), String::npos);

        HookPanelModel::log.clear();
        Settle();
        EXPECT_EQ(HookPanelModel::log, "") << "the panel went on after its close button";
    }

    TEST_F(PanelAssetHotReloadTest, AReloadThatKeepsTheModelDoesNotTellItAgainAndOneThatDropsOrAddsOneTellsIt) {
        HookPanelModel::log.clear();
        ASSERT_NO_FATAL_FAILURE(Start(String(Format(kHookAsset, "Hook", "true"))));
        HookPanelModel::log.clear();

        ASSERT_NO_FATAL_FAILURE(Edit(String(Format(kHookAsset, "Reloaded", "true"))));
        EXPECT_EQ(HookPanelModel::log, "UEUE");

        HookPanelModel::log.clear();
        ASSERT_NO_FATAL_FAILURE(Edit(Asset("Other", "Go", "CountingPanelModel", "other")));
        EXPECT_EQ(HookPanelModel::log, "-");
    }

    TEST_F(PanelAssetHotReloadTest, AWidgetThatDiesOpenTellsItsModelsItClosed) {
        HookPanelModel::log.clear();
        ASSERT_NO_FATAL_FAILURE(Start(String(Format(kHookAsset, "Hook", "true"))));
        HookPanelModel::log.clear();

        _widget.Reset();
        EXPECT_EQ(HookPanelModel::log, "-");
    }

    TEST_F(PanelAssetHotReloadTest, ABoundTitleFollowsTheTextAndKeepsTheIdAfterTheMarker) {
        ASSERT_NO_FATAL_FAILURE(Start(Format(kTitledAsset, "a.lastCommand")));
        // The model has told nothing yet: its text is empty and readable, so the title is the empty text
        EXPECT_EQ(_widget->GetWindowTitle(), "###Hot");

        Command("probe.first"_intern);
        Settle();
        EXPECT_EQ(_widget->GetWindowTitle(), "probe.first###Hot");

        Command("probe.second"_intern);
        Settle();
        EXPECT_EQ(_widget->GetWindowTitle(), "probe.second###Hot");
        EXPECT_EQ(ImGui::FindWindowByName(kWindowName), Window()) << "the window is found by its id after the title changed";
    }

    TEST_F(PanelAssetHotReloadTest, AnUnreadableBoundTitleKeepsThePlainTitleAndAReloadRebindsIt) {
        ASSERT_NO_FATAL_FAILURE(Start(Format(kTitledAsset, "nobody.text")));
        EXPECT_EQ(_widget->GetWindowTitle(), "Plain###Hot");

        ASSERT_NO_FATAL_FAILURE(Edit(Format(kTitledAsset, "a.lastCommand")));
        Command("probe.third"_intern);
        Settle();
        EXPECT_EQ(_widget->GetWindowTitle(), "probe.third###Hot");

        ASSERT_NO_FATAL_FAILURE(Edit(Asset("Another", "Go")));
        EXPECT_EQ(_widget->GetWindowTitle(), "Another###Hot") << "the bound text outlived the binding";
    }

    TEST_F(PanelAssetHotReloadTest, ASteadyFrameWithABoundTitleAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start(Format(kTitledAsset, "a.lastCommand")));
        Command("probe.steady"_intern);
        for (int i = 0; i < kSteadyFrames; ++i) {
            Frame();
        }
        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(PanelAssetHotReloadTest, ADialogsAssetIsAnInvisibleAlwaysOpenHostWhoseModalIsDrawnAndTakesClicks) {
        ASSERT_NO_FATAL_FAILURE(Start(Format(kWindowKindAsset, "Dialogs", "view.fileChanges")));
        const ImGuiWindow* host = Window();
        ASSERT_NE(host, nullptr);
        constexpr ImGuiWindowFlags kInvisible = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings;
        EXPECT_EQ(host->Flags & kInvisible, kInvisible);
        EXPECT_FALSE(host->HasCloseButton);

        const ImGuiWindow* popup = ImGui::FindWindowByName(kPopupWindowName);
        ASSERT_NE(popup, nullptr) << "the modal of the host is not drawn";
        const Optional<ImVec2> yes = TryLocate(ImHashStr("Yes", 0, ImHashStr("yes", 0, popup->ID)), popup);
        ASSERT_TRUE(yes.has_value());
        ClickAt(*yes);
        EXPECT_EQ(DialogPanelModel::commands, 1);

        // Its own command does not close it, and it is always open
        Command(EditorCommandIds::kViewFileChanges);
        Settle();
        EXPECT_TRUE(_widget->IsOpen());
        EXPECT_NE(Window(), nullptr);
    }

    TEST_F(PanelAssetHotReloadTest, ADialogsHostStaysInTheMainViewportWhereverTheMainWindowStands) {
        FakeViewportPlatform platform;
        ASSERT_NO_FATAL_FAILURE(Start(kEmptyDialogsAsset));
        // As in the editor, the dialog opens after its host was drawn: ImGui centres such a modal on the viewport of the host
        ASSERT_NO_FATAL_FAILURE(Edit(Format(kWindowKindAsset, "Dialogs", "view.fileChanges")));
        ASSERT_TRUE(ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) << "ImGui dropped the viewports, so nothing below is checked";
        const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        const ImGuiWindow* host = Window();
        ASSERT_NE(host, nullptr);
        EXPECT_EQ(host->ViewportId, mainViewport->ID);
        EXPECT_EQ(host->Pos.x, kMainWindowPos.x);
        EXPECT_EQ(host->Pos.y, kMainWindowPos.y);
        EXPECT_EQ(ImGui::GetPlatformIO().Viewports.Size, 1);
        EXPECT_EQ(platform.createdWindows, 0);

        const ImGuiWindow* popup = ImGui::FindWindowByName(kPopupWindowName);
        ASSERT_NE(popup, nullptr);
        EXPECT_EQ(popup->ViewportId, mainViewport->ID);
        const ImRect mainRect(mainViewport->Pos, ImVec2(mainViewport->Pos.x + mainViewport->Size.x, mainViewport->Pos.y + mainViewport->Size.y));
        EXPECT_TRUE(mainRect.Contains(popup->Rect())) << "the modal at " << popup->Pos.x << ", " << popup->Pos.y << " is outside the main window";
        const Optional<ImVec2> yes = TryLocate(ImHashStr("Yes", 0, ImHashStr("yes", 0, popup->ID)), popup);
        ASSERT_TRUE(yes.has_value());
        ClickAt(*yes);
        EXPECT_EQ(DialogPanelModel::commands, 1);

        platform.mainPos = kMovedMainWindowPos;
        Settle();
        EXPECT_EQ(host->ViewportId, mainViewport->ID);
        EXPECT_EQ(host->Pos.x, kMovedMainWindowPos.x);
        EXPECT_EQ(host->Pos.y, kMovedMainWindowPos.y);
        EXPECT_EQ(ImGui::GetPlatformIO().Viewports.Size, 1);
        EXPECT_EQ(platform.createdWindows, 0);
    }

    TEST_F(PanelAssetHotReloadTest, ADialogsAssetWithNoCommandHasItsModelsUpdatedEveryFrame) {
        HookPanelModel::log.clear();
        ASSERT_NO_FATAL_FAILURE(Start(R"(<PanelAsset id="Hot" title="Hooks" window="Dialogs" open="true">
  <sources><source name="a" model="HookPanelModel"/></sources>
  <elements/>
</PanelAsset>)"));
        EXPECT_EQ(HookPanelModel::log, "+UEUE");
        EXPECT_TRUE(_widget->IsOpen());
    }

    TEST_F(PanelAssetHotReloadTest, AFloatingWindowThePersonCanOpenMayBeDockedAndOneWithNoCommandNever) {
        ASSERT_NO_FATAL_FAILURE(Start(Format(kWindowKindAsset, "Floating", "view.fileChanges")));
        ASSERT_NE(Window(), nullptr);
        EXPECT_EQ(Window()->Flags & ImGuiWindowFlags_NoDocking, 0) << "a panel of the catalogue stands where the person puts it";

        ASSERT_NO_FATAL_FAILURE(Edit(Format(kWindowKindAsset, "Floating", "")));
        EXPECT_NE(Window()->Flags & ImGuiWindowFlags_NoDocking, 0);

        ASSERT_NO_FATAL_FAILURE(Edit(Format(kWindowKindAsset, "Docked", "")));
        EXPECT_EQ(Window()->Flags & ImGuiWindowFlags_NoDocking, 0);
    }

    TEST_F(PanelAssetHotReloadTest, ABarAssetHasNoWindowAndIsDrawnByTheCallerWhoseClickReachesTheModel) {
        _hostBar = true;
        ASSERT_NO_FATAL_FAILURE(Start(Format(kBarAsset, "CountingPanelModel", "Go")));
        EXPECT_EQ(Window(), nullptr) << "a bar made a window of its own";
        EXPECT_TRUE(_widget->IsOpen()) << "a bar is always open";
        EXPECT_TRUE(_barDrawn);
        const ImGuiWindow* host = BarHost();
        ASSERT_NE(host, nullptr);

        const Optional<ImVec2> point = TryLocate(ButtonId("Go", host), host);
        ASSERT_TRUE(point.has_value()) << "the button is not at the ids of the host window and the asset";
        EXPECT_EQ(CountingPanelModel::commands, 0);
        ClickAt(*point);
        EXPECT_EQ(CountingPanelModel::commands, 1);
        EXPECT_EQ(CountingPanelModel::alive, 1);
    }

    TEST_F(PanelAssetHotReloadTest, ABarAssetIgnoresItsCommandAndStaysOpen) {
        _hostBar = true;
        ASSERT_NO_FATAL_FAILURE(Start(Format(kBarAsset, "CountingPanelModel", "Go")));
        Command(EditorCommandIds::kViewFileChanges);
        Settle();
        EXPECT_TRUE(_widget->IsOpen());
        EXPECT_TRUE(_barDrawn);
    }

    TEST_F(PanelAssetHotReloadTest, ABarsModelsEndTheFrameWhenTheBarIsDrawnOrWhenTheNextUpdateFindsItUndrawn) {
        HookPanelModel::log.clear();
        _hostBar = true;
        ASSERT_NO_FATAL_FAILURE(Start(Format(kBarAsset, "HookPanelModel", "Go")));
        EXPECT_EQ(HookPanelModel::log, "+UEUE") << "Update, then the caller's draw ends the frame";

        HookPanelModel::log.clear();
        _hostBar = false;
        Frame();
        EXPECT_EQ(HookPanelModel::log, "U");
        Frame();
        EXPECT_EQ(HookPanelModel::log, "UEU") << "the frame nobody drew was ended by the next Update";
    }

    TEST_F(PanelAssetHotReloadTest, AReloadThatBreaksABarKeepsTheLastGoodAssetAndShowsOneLine) {
        _hostBar = true;
        const String good = Format(kBarAsset, "CountingPanelModel", "Go");
        ASSERT_NO_FATAL_FAILURE(Start(good));
        const ImGuiWindow* host = BarHost();
        ASSERT_NE(host, nullptr);
        const float clean = host->ContentSize.y;

        ASSERT_NO_FATAL_FAILURE(Edit(R"(<PanelAsset id="Hot" title="Bar" window="Bar" open="true">
  <elements><element type="PanelNobody" id="go"/></elements>
</PanelAsset>)"));
        EXPECT_FALSE(_widget->GetHolder().Issues().empty());
        EXPECT_GT(host->ContentSize.y, clean) << "no banner line in the host";
        EXPECT_TRUE(TryLocate(ButtonId("Go", host), host).has_value()) << "the last good asset is not drawn below the line";

        ASSERT_NO_FATAL_FAILURE(Edit(good));
        EXPECT_FLOAT_EQ(host->ContentSize.y, clean);
    }

    TEST_F(PanelAssetHotReloadTest, ABarIsFoundByTheConfigNameOnlyWhileItsAssetIsABar) {
        _hostBar = true;
        const String bar = Format(kBarAsset, "CountingPanelModel", "Go");
        ASSERT_NO_FATAL_FAILURE(Start(bar));
        EXPECT_TRUE(_barDrawn);

        ASSERT_NO_FATAL_FAILURE(Edit(Asset("Docked now", "Go")));
        EXPECT_FALSE(_barDrawn) << "a reload to another kind left the registration";
        EXPECT_NE(Window(), nullptr);

        ASSERT_NO_FATAL_FAILURE(Edit(bar));
        EXPECT_TRUE(_barDrawn);
        // ImGui keeps the window of the Docked days by name; it is not submitted any more
        ASSERT_NE(Window(), nullptr);
        EXPECT_FALSE(Window()->WasActive);

        _widget.Reset();
        EXPECT_FALSE(PanelBarsRegistry::Draw(kConfigName)) << "the widget's death left the registration";
    }

    TEST_F(PanelAssetHotReloadTest, AWidgetThatDiesWithABarFrameOwedEndsItForItsModels) {
        HookPanelModel::log.clear();
        ASSERT_NO_FATAL_FAILURE(Start(Format(kBarAsset, "HookPanelModel", "Go")));
        HookPanelModel::log.clear();
        Frame();
        EXPECT_EQ(HookPanelModel::log, "EU");
        _widget.Reset();
        EXPECT_EQ(HookPanelModel::log, "EU"
                                       "E-");
    }

    TEST_F(PanelAssetHotReloadTest, ASteadyBarFrameAllocatesNothing) {
        _hostBar = true;
        ASSERT_NO_FATAL_FAILURE(Start(Format(kBarAsset, "CountingPanelModel", "Go")));
        for (int i = 0; i < kSteadyFrames; ++i) {
            Frame();
        }
        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    namespace {

        /// The ids of the commands emitted while it lives
        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            Vector<String> ids;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                ids.push_back(String(event.commandId.ToStringView()));
            }
        };

    }  // namespace

    /// The widget while the games run: `AppManager` is initialized, so its registry is empty and inactive until a test makes a game active, and is empty again at the end
    class PanelAssetAppCommandTest : public PanelAssetHotReloadTest {
    protected:
        void SetUp() override {
            PanelAssetHotReloadTest::SetUp();
            AppManager::GetInstance().Initialize();
        }

        void TearDown() override {
            PanelAssetHotReloadTest::TearDown();
            AppManager::GetInstance().Shutdown();
        }

        static void SwitchTo(PoolString game) {
            AppManager::GetInstance().SwitchTo(game);
        }

        /// Makes the fake game active, with a command `deal` when @p withDeal
        static void ActivateFake(bool withDeal) {
            SwitchTo("FakePlain"_intern);
            for (const IntrusivePtr<IApp>& game : AppManager::GetInstance().GetAll()) {
                if (auto* fake = game->Cast<FakeControllableGame>()) {
                    fake->editorTools = [withDeal](AppEditorTools& tools) {
                        if (!withDeal) {
                            return;
                        }
                        AppToolCommand deal;
                        deal.name = "deal";
                        deal.run = [](JsonView, JsonWriter& result) -> std::expected<void, ControlError> {
                            result.Null();
                            return {};
                        };
                        tools.AddCommand(std::move(deal));
                    };
                }
            }
            SwitchTo("FakeControllable"_intern);
        }

        void ClickGo(const char* label) {
            const Optional<ImVec2> point = TryLocate(ButtonId(label));
            ASSERT_TRUE(point.has_value()) << "the button '" << label << "' is not drawn";
            ClickAt(*point);
        }

        CommandRecorder _recorder;
    };

    TEST_F(PanelAssetAppCommandTest, AButtonNamingAnActiveGamesCommandIsValidAndItsClickEmitsTheMethodId) {
        ActivateFake(true);
        ASSERT_NO_FATAL_FAILURE(Start(Format(kGameAsset, kDeal)));

        EXPECT_TRUE(_widget->GetHolder().Issues().empty());
        ASSERT_NO_FATAL_FAILURE(ClickGo("Deal"));

        ASSERT_EQ(_recorder.ids.size(), 1U);
        EXPECT_EQ(StringView(_recorder.ids.front()), kDeal);
    }

    TEST_F(PanelAssetAppCommandTest, AnEditorCommandStillEmitsItsOwnRowWhileAGameIsActive) {
        ActivateFake(true);
        ASSERT_NO_FATAL_FAILURE(Start(Asset("Plain", "Go")));

        ASSERT_NO_FATAL_FAILURE(ClickGo("Go"));

        ASSERT_EQ(_recorder.ids.size(), 1U);
        EXPECT_EQ(_recorder.ids.front(), "fileChanges.rescan");
    }

    TEST_F(PanelAssetAppCommandTest, AnActiveGameThatLacksTheNameIsAnIssueAndTheLastGoodAssetStays) {
        ActivateFake(false);
        ASSERT_NO_FATAL_FAILURE(Start(Asset("Good", "Go")));
        const float clean = ContentHeight();

        ASSERT_NO_FATAL_FAILURE(Edit(Format(kGameAsset, kDeal)));

        const Vector<PanelIssue>& issues = _widget->GetHolder().Issues();
        ASSERT_EQ(issues.size(), 1U);
        EXPECT_NE(issues.front().message.find("unknown command"), String::npos);
        EXPECT_GT(ContentHeight(), clean) << "no banner";
        EXPECT_TRUE(TryLocate(ButtonId("Go")).has_value()) << "the last good asset is not drawn below the banner";
    }

    TEST_F(PanelAssetAppCommandTest, WithNoGameTheNameIsAnIssueUntilAGameThatRegistersItStarts) {
        // The scenes are being edited: no game is active
        AppManager::GetInstance().Shutdown();
        ASSERT_FALSE(AppManager::GetInstance().GetEditorTools().IsActive());
        ASSERT_NO_FATAL_FAILURE(Start(Format(kGameAsset, kDeal)));
        ASSERT_EQ(_widget->GetHolder().Issues().size(), 1U);
        EXPECT_NE(_widget->GetHolder().Issues().front().message.find("unknown command"), String::npos);
        EXPECT_FALSE(TryLocate(ButtonId("Deal")).has_value()) << "a first load that failed shows the banner alone";
        EXPECT_TRUE(_recorder.ids.empty());

        const uint32_t before = _widget->GetHolder().Version();
        AppManager::GetInstance().Initialize();
        ActivateFake(true);
        Settle();
        EXPECT_TRUE(_widget->GetHolder().Issues().empty());
        EXPECT_NE(_widget->GetHolder().Version(), before) << "the asset was not read again";
        ASSERT_NO_FATAL_FAILURE(ClickGo("Deal"));
        ASSERT_EQ(_recorder.ids.size(), 1U);
        EXPECT_EQ(StringView(_recorder.ids.front()), kDeal);

        _recorder.ids.clear();
        ActivateFake(false);
        Settle();
        EXPECT_FALSE(_widget->GetHolder().Issues().empty());
        ASSERT_NO_FATAL_FAILURE(ClickGo("Deal"));
        EXPECT_TRUE(_recorder.ids.empty()) << "the game that registered the command is gone";
    }

    TEST_F(PanelAssetAppCommandTest, AnAssetWithEditorCommandsOnlyIsNotReadAgainWhenTheRegistryMoves) {
        ASSERT_NO_FATAL_FAILURE(Start(Asset("Plain", "Go")));
        const uint32_t before = _widget->GetHolder().Version();

        ActivateFake(true);
        Settle();
        ActivateFake(false);
        Settle();

        EXPECT_EQ(_widget->GetHolder().Version(), before);
    }

    TEST_F(PanelAssetAppCommandTest, AModelMadeAsAGameWouldIsCreatedFromTheAssetAndDrawnBesideAGameCommandButton) {
        GameStylePanelModel::created = 0;
        ActivateFake(true);
        ASSERT_NO_FATAL_FAILURE(Start(Format(kGameAsset, kDeal)));

        EXPECT_EQ(GameStylePanelModel::created, 1);
        EXPECT_EQ(_widget->GetWindowTitle(), "Dealt 7###Hot");
        EXPECT_TRUE(TryLocate(ButtonId("Deal")).has_value());
    }

}  // namespace BECore::Tests
