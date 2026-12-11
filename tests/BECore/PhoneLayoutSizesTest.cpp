// The Phone layout drawn at the shapes of a phone and of a narrow browser window: the real layout widget with the shipped bar, a docked page, a floating asset, an
// inspector window and a game's panels, in an ImGui context with no backend and the Touch sizes the layout puts in force. Every case builds its own editor at one
// display size: a display that shrinks while a popup is open does not refit it, and no editor starts that way.

#include <BECore/AssetInspectorProbe.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameControlTest.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorVariable.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/RenderEvents.h>
#include <Games/GameEditorTools.h>
#include <Games/GameManager.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/MainToolbar.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/ImGuiTouchInput.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        struct DisplayShape {
            const char* name;
            ImVec2 size;
        };

        constexpr DisplayShape kShapes[] = {
            {"Phone360x640", {360.0f, 640.0f}},     {"Phone412x915", {412.0f, 915.0f}},  {"Landscape640x360", {640.0f, 360.0f}},
            {"Landscape915x412", {915.0f, 412.0f}}, {"Narrow480x800", {480.0f, 800.0f}}, {"Narrow800x480", {800.0f, 480.0f}},
        };

        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 6;
        constexpr float kMinFrameHeight = 40.0f;
        // The font of a popup is not exactly the one its margin was taken from
        constexpr float kTolerance = 1.0f;
        constexpr StringView kBarAsset = "PhoneBarPanel";
        constexpr StringView kPageA = "SizesPageA";
        constexpr StringView kPageB = "SizesPageB";
        constexpr StringView kFloating = "SizesFloating";
        constexpr const char* kBoard = "assets/board.png";
        constexpr const char* kModal = "A modal##PhoneLayoutSizes";
        constexpr const char* kStateWindow = "State###GamePanel/fakecontrollable/state";
        constexpr const char* kHandsWindow = "hands###GamePanel/fakecontrollable/hands";
        constexpr const char* kLongText =
            "A text that is far longer than a phone is wide: it has to wrap at the edge of the work area, and the window must not grow past it, however many words follow.";
        constexpr float kLongWrapWidth = 900.0f;

        /// `{}` slots: the id and the `window` kind; a line of text and a button wider than a small screen's half
        constexpr const char* kProbeAsset = R"(<PanelAsset id="{0}" title="{0}" window="{1}" open="true" width="300" height="200">
  <elements>
    <element type="PanelEmptyState" id="line" text="A line of a page"/>
    <element type="PanelButton" id="go" text="A button with a rather long label" command="fileChanges.rescan"/>
  </elements>
</PanelAsset>)";

        /// A bar with one button far wider than any of the displays
        constexpr const char* kWideBar = R"(<PanelAsset id="PhoneBar" title="Phone bar" open="true" window="Bar">
  <elements>
    <element type="PanelRow" id="buttons">
      <elements>
        <element type="PanelButton" id="wide" text="A button wider than a phone" width="90" command="fileChanges.rescan"/>
      </elements>
    </element>
  </elements>
</PanelAsset>)";
        constexpr float kDragUnits = 120.0f;
        constexpr float kFingerStepUnits = 6.0f;
        constexpr float kScrollTolerance = 1.0f;
        constexpr int kMaxDrainFrames = 30;

        Path ShippedBar() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "PhoneBarPanel.xml";
        }

        const char* PrintName(const ::testing::TestParamInfo<DisplayShape>& info) {
            return info.param.name;
        }

    }  // namespace

    class PhoneLayoutSizesTest : public ::testing::TestWithParam<DisplayShape> {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _size = GetParam().size;
            _defaultLayout = DefaultEditorLayout();
            _directory = TestTempDirectory("PhoneLayoutSizes");
            _configDirectory = TestTempDirectory("PhoneLayoutSizesConfig");
            _contentDirectory = TestTempDirectory("PhoneLayoutSizesContent");
            MakeEmptyDirectory(_directory);
            MakeEmptyDirectory(_configDirectory);
            MakeEmptyDirectory(_contentDirectory);
            WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"phone"})");
            WriteFile(_configDirectory / "PhoneBarPanel.xml", ReadFile(ShippedBar()));
            WriteFile(_configDirectory / "SizesPageA.xml", Format(kProbeAsset, kPageA, "Docked"));
            WriteFile(_configDirectory / "SizesPageB.xml", Format(kProbeAsset, kPageB, "Docked"));
            WriteFile(_configDirectory / "SizesFloating.xml", Format(kProbeAsset, kFloating, "Floating"));
            WriteFile(_contentDirectory / kBoard, "x");
            WriteFile(_contentDirectory / "config/SceneConfig.xml", "<root/>");
            _variable.emplace();
            ScopedEditorVariable::Set(_directory.CStr());
            EngineEnvironment::UseSceneManager(New<SceneManager>());

            GameManager::GetInstance().Initialize();
            GameManager::GetInstance().SwitchTo("FakePlain"_intern);
            for (const IntrusivePtr<IGame>& game : GameManager::GetInstance().GetAll()) {
                if (auto* fake = game->Cast<FakeControllableGame>()) {
                    fake->editorTools = [](GameEditorTools& tools) {
                        GameToolPanel state;
                        state.id = "state";
                        state.title = "State";
                        state.draw = [] { ImGui::TextUnformatted("state"); };
                        tools.AddPanel(std::move(state));
                        GameToolPanel hands;
                        hands.id = "hands";
                        hands.draw = [] { ImGui::TextUnformatted("hands"); };
                        tools.AddPanel(std::move(hands));
                    };
                }
            }

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = _size;
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);

            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _configDirectory));
            _manager.Initialize();
            _contentFileSystem.AddContentRoot(_contentDirectory);
            _contentFileSystem.Initialize();

            _layout = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(_layout->Initialize(deserializer));
            // The layout and its sizes are in force from the second frame on; the sizes are what ImGuiWidget would put in
            Frame();
            ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
            ASSERT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Touch);
            ImGuiStyle& style = ImGui::GetStyle();
            ApplyImGuiTheme(style, 1.0f, ImGuiSizeProfile::Touch);
            style.FontScaleDpi = GetImGuiFontFactor(ImGuiSizeProfile::Touch);

            _bar = StartAsset(kBarAsset);
            _pageA = StartAsset(kPageA);
            _pageB = StartAsset(kPageB);
            _floating = StartAsset(kFloating);
            _inspectors = New<AssetInspectorWidget>();
            _inspectors->GetHost().SetFileSystem(_contentFileSystem);
            _inspectors->GetHost().SetRegistry(_registry);
            _registry.RegisterKind("probe"_intern, AssetKind::Texture, _probes.Factory());
            XmlDeserializer inspectorDeserializer;
            ASSERT_TRUE(inspectorDeserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_inspectors->Initialize(inspectorDeserializer));
            GameManager::GetInstance().SwitchTo("FakeControllable"_intern);
            Settle();
        }

        void TearDown() override {
            _inspectors.Reset();
            _floating.Reset();
            _pageB.Reset();
            _pageA.Reset();
            _bar.Reset();
            _layout.Reset();
            EngineEnvironment::UseSceneManager({});
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            GameManager::GetInstance().Shutdown();
            SetDefaultEditorLayout(_defaultLayout);
            SetActiveEditorLayout(_defaultLayout);
            ClearPhonePageArea();
            _variable.reset();
            RemoveDirectory(_contentDirectory);
            RemoveDirectory(_configDirectory);
            RemoveDirectory(_directory);
        }

        IntrusivePtr<AssetPanelWidget> StartAsset(StringView asset) {
            IntrusivePtr<AssetPanelWidget> widget = New<AssetPanelWidget>();
            widget->SetConfigManager(_manager);
            widget->SetAsset(asset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(asset));
            EXPECT_TRUE(deserializer);
            if (deserializer) {
                EXPECT_TRUE(widget->Initialize(*deserializer));
                EXPECT_TRUE(widget->GetHolder().Issues().empty()) << asset.data();
            }
            return widget;
        }

        /// The order of the editor: the layout widget first, which tells the windows the page and the bar, then the windows
        void Frame(FunctionRef<void()> inFrame = [] {}) {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            RenderEvents::ImGuiNewFrameEvent::Emit();
            ImGui::NewFrame();
            // The widget steps the adapter right after NewFrame, before any window of the frame begins
            if (_stepTouch) {
                _touch.Update(ImGui::GetIO());
            }
            // Read where SyncPhonePages reads it: ImGui's font size outside a frame is not the one inside
            _barHeight = MainToolbar::GetHeight();
            _layout->Update();
            for (AssetPanelWidget* const widget : {_bar.Get(), _pageA.Get(), _pageB.Get(), _floating.Get()}) {
                if (widget != nullptr) {
                    widget->Update();
                }
            }
            if (_inspectors) {
                _inspectors->Update();
            }
            inFrame();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        static const ImGuiWindow* Drawn(const char* name) {
            const ImGuiWindow* const window = ImGui::FindWindowByName(name);
            return window != nullptr && window->Active && window->LastFrameActive == ImGui::GetFrameCount() ? window : nullptr;
        }

        [[nodiscard]] float BarHeight() const {
            return _barHeight;
        }

        void ExpectInsideDisplay(const ImGuiWindow& window, const char* what) const {
            EXPECT_GE(window.Pos.x, 0.0f) << what;
            EXPECT_GE(window.Pos.y, 0.0f) << what;
            EXPECT_LE(window.Pos.x + window.Size.x, _size.x) << what;
            EXPECT_LE(window.Pos.y + window.Size.y, _size.y) << what;
        }

        /// Inside the area by the margin the layout keeps for popups
        void ExpectInsideWorkArea(const ImGuiWindow& window, const char* what) const {
            const float margin = ImGui::GetFontSize() * kPhonePopupMarginEm;
            EXPECT_GE(window.Pos.x, margin - kTolerance) << what;
            EXPECT_GE(window.Pos.y, margin - kTolerance) << what;
            EXPECT_LE(window.Pos.x + window.Size.x, _size.x - margin + kTolerance) << what;
            EXPECT_LE(window.Pos.y + window.Size.y, _size.y - margin + kTolerance) << what;
        }

        /// The child window that holds the bar
        static const ImGuiWindow* BarWindow() {
            for (const ImGuiWindow* const window : ImGui::GetCurrentContext()->Windows) {
                if (window->ParentWindow != nullptr && window->Name != nullptr && std::strstr(window->Name, "PhoneBar") != nullptr && window->Active) {
                    return window;
                }
            }
            return nullptr;
        }

        /// Frames until ImGui has taken the whole input queue (it takes one change per frame)
        void Drain() {
            for (int frames = 0; ImGui::GetCurrentContext()->InputEventsQueue.Size != 0 && frames < kMaxDrainFrames; ++frames) {
                Frame();
            }
            ASSERT_EQ(ImGui::GetCurrentContext()->InputEventsQueue.Size, 0);
        }

        ImGuiTouchInput _touch;
        bool _stepTouch = false;
        ImVec2 _size;
        float _barHeight = 0.0f;
        EditorLayoutKind _defaultLayout = EditorLayoutKind::Desktop;
        Path _directory;
        Path _configDirectory;
        Path _contentDirectory;
        Optional<ScopedEditorVariable> _variable;
        FileSystem _fileSystem;
        FileSystem _contentFileSystem;
        ConfigManager _manager{_fileSystem};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        InspectorProbes _probes;
        AssetInspectorRegistry _registry;
        IntrusivePtr<EditorLayoutWidget> _layout;
        IntrusivePtr<AssetPanelWidget> _bar;
        IntrusivePtr<AssetPanelWidget> _pageA;
        IntrusivePtr<AssetPanelWidget> _pageB;
        IntrusivePtr<AssetPanelWidget> _floating;
        IntrusivePtr<AssetInspectorWidget> _inspectors;
    };

    TEST_P(PhoneLayoutSizesTest, TheCurrentPageFillsTheAreaUnderTheBarAndNoOtherPageIsDrawn) {
        const StringView current = _layout->GetPhonePages()->GetCurrent().ToStringView();
        ASSERT_TRUE(current == kPageA || current == kPageB) << String(current.data(), current.size()).c_str();
        const StringView other = current == kPageA ? kPageB : kPageA;

        const ImGuiWindow* const page = Drawn(Format("###{}", current).c_str());
        ASSERT_NE(page, nullptr);
        EXPECT_EQ(page->Pos.x, 0.0f);
        EXPECT_EQ(page->Pos.y, BarHeight());
        EXPECT_EQ(page->Size.x, _size.x);
        EXPECT_EQ(page->Size.y, _size.y - BarHeight());
        EXPECT_GT(page->ContentRegionRect.GetWidth(), 0.0f) << "the content of the page has no width";
        EXPECT_EQ(Drawn(Format("###{}", other).c_str()), nullptr);
    }

    TEST_P(PhoneLayoutSizesTest, TheTouchSizesGiveAFrameOfAtLeastFortyUnits) {
        ImGui::NewFrame();
        const float frameHeight = ImGui::GetFrameHeight();
        ImGui::EndFrame();
        EXPECT_GE(frameHeight, kMinFrameHeight);
    }

    TEST_P(PhoneLayoutSizesTest, TheBarIsNoWiderThanTheDisplayAndItsContentDoesNotScrollSideways) {
        const ImGuiWindow* const bar = BarWindow();
        ASSERT_NE(bar, nullptr);
        EXPECT_GE(bar->Pos.x, 0.0f);
        EXPECT_LE(bar->Pos.x + bar->Size.x, _size.x);
        EXPECT_EQ(bar->Size.y, BarHeight());
        EXPECT_EQ(bar->ScrollMax.x, 0.0f) << "the bar scrolls sideways";
        EXPECT_EQ(bar->ScrollMax.y, 0.0f);
        EXPECT_LE(BarHeight(), _size.y);
    }

    TEST_P(PhoneLayoutSizesTest, ABarWiderThanTheDisplayMovesSidewaysUnderAFingersDragAndDrawsNoScrollbar) {
        WriteFile(_configDirectory / "PhoneBarPanel.xml", kWideBar);
        ASSERT_TRUE(_manager.ReloadConfig(PoolString::Intern(kBarAsset)));
        _bar.Reset();
        _bar = StartAsset(kBarAsset);
        _stepTouch = true;
        Settle();
        const ImGuiWindow* const bar = BarWindow();
        ASSERT_NE(bar, nullptr);
        ASSERT_GT(bar->ScrollMax.x, 0.0f) << "the bar is not wider than the display";
        EXPECT_FALSE(bar->ScrollbarX);

        ImGuiIO& io = ImGui::GetIO();
        const float y = bar->Pos.y + bar->Size.y * 0.5f;
        const float x = _size.x * 0.5f;
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(x, y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        ASSERT_NO_FATAL_FAILURE(Drain());
        for (float travelled = kFingerStepUnits; travelled <= kDragUnits; travelled += kFingerStepUnits) {
            io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
            io.AddMousePosEvent(x - travelled, y);
            ASSERT_NO_FATAL_FAILURE(Drain());
        }
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        ASSERT_NO_FATAL_FAILURE(Drain());
        Settle();

        EXPECT_NEAR(BarWindow()->Scroll.x, kDragUnits, kScrollTolerance);
        EXPECT_EQ(BarWindow()->Scroll.y, 0.0f);
    }

    TEST_P(PhoneLayoutSizesTest, AFloatingAssetAnInspectorWindowAndAGamesPanelsAreInsideTheDisplayUnderTheBar) {
        AssetOpenRequestEvent::Emit(PoolString::Intern(kBoard));
        Settle();

        const AssetInspectorWindow* const inspectorWindow = _inspectors->GetHost().Find(kBoard);
        ASSERT_NE(inspectorWindow, nullptr);
        const ImGuiWindow* const inspector = Drawn(inspectorWindow->title.c_str());
        const struct {
            const ImGuiWindow* window;
            const char* what;
        } windows[] = {{Drawn("###SizesFloating"), "floating asset"}, {inspector, "inspector"}, {Drawn(kStateWindow), "game panel State"}, {Drawn(kHandsWindow), "game panel hands"}};
        for (const auto& [window, what] : windows) {
            ASSERT_NE(window, nullptr) << what;
            ExpectInsideDisplay(*window, what);
            EXPECT_GE(window->Pos.y, BarHeight()) << what;
            EXPECT_GT(window->ContentRegionRect.GetWidth(), 0.0f) << what;
        }
    }

    TEST_P(PhoneLayoutSizesTest, TheCommandPaletteIsInsideTheWorkArea) {
        EditorCommandEvent::Emit(EditorCommandIds::kViewCommandPalette);
        Settle();

        const ImGuiContext& context = *ImGui::GetCurrentContext();
        ASSERT_FALSE(context.OpenPopupStack.empty());
        const ImGuiWindow* const palette = context.OpenPopupStack[0].Window;
        ASSERT_NE(palette, nullptr);
        ExpectInsideWorkArea(*palette, "palette");
    }

    TEST_P(PhoneLayoutSizesTest, ALongModalIsInsideTheWorkArea) {
        const auto modalFrame = [] {
            ImGui::OpenPopup(kModal);
            ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
            ConstrainNextPopup();
            if (ImGui::BeginPopupModal(kModal, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
                ImGui::PushTextWrapPos(PhonePopupWrapPos(kLongWrapWidth));
                ImGui::TextUnformatted(kLongText);
                ImGui::PopTextWrapPos();
                ImGui::Button("OK");
                ImGui::EndPopup();
            }
        };
        for (int i = 0; i < kSettleFrames; ++i) {
            Frame(modalFrame);
        }

        const ImGuiWindow* const modal = ImGui::FindWindowByName(kModal);
        ASSERT_NE(modal, nullptr);
        ExpectInsideWorkArea(*modal, "modal");
    }

    TEST_P(PhoneLayoutSizesTest, AToastIsInsideTheWorkArea) {
        EditorToastEvent::Emit(ToastLevel::Warning, "A toast with a text long enough to be wider than a phone");
        Frame();
        Frame();

        const ImGuiWindow* const toasts = Drawn("##Toasts");
        ASSERT_NE(toasts, nullptr);
        ExpectInsideDisplay(*toasts, "toasts");
    }

    INSTANTIATE_TEST_SUITE_P(Shapes, PhoneLayoutSizesTest, ::testing::ValuesIn(kShapes), PrintName);

}  // namespace BECore::Tests
