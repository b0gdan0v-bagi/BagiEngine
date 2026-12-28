#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/Render3D/RenderQuality.h>
#include <BECore/UI/UIPreview.h>
#include <BECore/Widgets/PanelAssets/PanelAsset.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/PanelTreeHelpers.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/PhysicsDebugDraw.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/Viewport/ViewportToolbarState.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1600.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr int kSteadyFrames = 10;
        constexpr int kMaxScrolls = 20;
        // The range and the drag speed of each step of the Snap popup, as `ViewportToolbarPanel.xml` writes them
        constexpr float kMinSnapStep = 0.01f;
        constexpr float kMaxPositionStep = 1024.0f;
        constexpr float kMaxAngleStep = 180.0f;
        constexpr float kMaxScaleStep = 1.0f;
        constexpr float kPositionStepSpeed = 0.5f;
        constexpr float kAngleStepSpeed = 0.5f;
        constexpr float kScaleStepSpeed = 0.01f;
        constexpr StringView kAsset = "ViewportToolbarPanel";
        constexpr const char* kHostName = "##Host";
        constexpr const char* kRowId = "tools";
        constexpr const char* kCustomRowText = "Custom...";
        constexpr const char* kFreeRowText = "Free";
        // A button with a text is labelled with its icon and text, under the element's id
        constexpr const char* kAppClicksText = "Clicks: App";
        constexpr const char* kEditorClicksText = "Clicks: Editor";
        constexpr const char* kSavePictureText = "Save picture";  // a button with a text is found by it, not by an id in its label
        // The whole label: the ids of the layers start like the id of the switch
        constexpr const char* kPhysicsText = "Physics###physics";
        constexpr ImVec2 kOutside{kDisplaySize.x - 4.0f, kDisplaySize.y - 4.0f};
        constexpr const char* kWorldText = "World";
        // Far enough that a drag at any snap step's speed runs past its maximum
        constexpr float kLongDrag = 1000.0f;
        constexpr int kDragSteps = 10;
        constexpr float kPhoneWidth = 390.0f;
        constexpr float kNarrowWidth = 300.0f;
        constexpr float kSameLine = 1.0f;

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

        private:
            void OnCommand(const EditorCommandEvent& event) {
                ids.push_back(event.commandId);
            }
        };

        Path ShippedFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "ViewportToolbarPanel.xml";
        }

    }  // namespace

    /// The shipped Viewport toolbar hosted by a real `AssetPanelWidget` over its real model, drawn through `PanelBarsRegistry` into a host window as `ViewportWidget`
    /// draws it, in an ImGui context with no backend; the controls are found by the labels of `ImGuiItemIndex` and clicked with the mouse, and the choices are read
    /// through `IViewportToolbar`, the way the viewport reads them
    class ViewportToolbarAssetTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _physics = PhysicsDebugDraw::GetInstance().GetOptions();
            PhysicsDebugDraw::GetInstance().GetOptions() = {};
            _dir = TestTempDirectory("viewport_toolbar_config");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / "ViewportToolbarPanel.xml", ReadFile(ShippedFile()));
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();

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
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kAsset);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kAsset));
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
            PhysicsDebugDraw::GetInstance().GetOptions() = _physics;
        }

        /// The model the widget made, as the viewport sees it
        static IViewportToolbar& Toolbar() {
            IViewportToolbar* toolbar = ViewportToolbarRegistry::GetInstance().Get();
            EXPECT_NE(toolbar, nullptr);
            return toolbar != nullptr ? *toolbar : ViewportToolbarRegistry::GetInstance().GetOrDefault();
        }

        /// What the editor does in a frame: the widget updates, then the viewport's window draws the bar
        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(ImVec2(_hostWidth, kDisplaySize.y));
            constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;
            if (ImGui::Begin(kHostName, nullptr, hostFlags)) {
                PanelBarsRegistry::Draw(kAsset);
            }
            ImGui::End();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The visible item whose label holds @p text (an element id is written `##<id>`)
        const ImGuiItemRecord* FindText(StringView text) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find(text.data(), 0, text.size()) != String::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// The visible item of the control @p id in the row @p row of the window @p window: a combo and a number are recorded with no label, so they are found by
        /// the chain of ids the interpreter pushes (the row, the element, the control's own `##<id>`)
        const ImGuiItemRecord* FindInRow(const ImGuiWindow* window, StringView row, StringView id) {
            if (window == nullptr) {
                return nullptr;
            }
            const String rowId(row.data(), row.size());
            const String element(id.data(), id.size());
            const String control = Format("##{}", id);
            const ImGuiID wanted = ImHashStr(control.c_str(), 0, ImHashStr(element.c_str(), 0, ImHashStr(rowId.c_str(), 0, window->ID)));
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.id == wanted) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// The visible item of the control @p id that stands alone in the open popup, as the elements of the "..." menu do
        const ImGuiItemRecord* FindInPopup(StringView id) {
            const ImGuiContext& context = *ImGui::GetCurrentContext();
            if (context.OpenPopupStack.empty() || context.OpenPopupStack.back().Window == nullptr) {
                return nullptr;
            }
            const String element(id.data(), id.size());
            const String control = Format("##{}", id);
            const ImGuiID wanted = ImHashStr(control.c_str(), 0, ImHashStr(element.c_str(), 0, context.OpenPopupStack.back().Window->ID));
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.id == wanted) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// The visible item of the element @p id of the row or of the open menu by its chain of ids; a button, a dropdown, a checkbox and a table cell by the `##<id>` of their label
        const ImGuiItemRecord* Find(StringView id) {
            if (const ImGuiItemRecord* item = FindInRow(ImGui::FindWindowByName(kHostName), kRowId, id)) {
                return item;
            }
            if (const ImGuiItemRecord* item = FindInPopup(id)) {
                return item;
            }
            return FindText(Format("##{}", id));
        }

        void OpenMenu() {
            ASSERT_NO_FATAL_FAILURE(Click("more"));
            ASSERT_NE(Find("size"), nullptr);
        }

        /// The control @p id in the row @p row of the dropdown that is open
        const ImGuiItemRecord* FindInDropdown(StringView row, StringView id) {
            const ImGuiContext& context = *ImGui::GetCurrentContext();
            return context.OpenPopupStack.empty() ? nullptr : FindInRow(context.OpenPopupStack.back().Window, row, id);
        }

        void ClickAt(float x, float y) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(x, y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        void ClickText(StringView text) {
            const ImGuiItemRecord* item = FindText(text);
            ASSERT_NE(item, nullptr) << String(text.data(), text.size()).c_str();
            ClickAt(item->CenterX(), item->CenterY());
        }

        void Click(StringView id) {
            const ImGuiItemRecord* item = Find(id);
            ASSERT_NE(item, nullptr) << String(id.data(), id.size()).c_str();
            ClickAt(item->CenterX(), item->CenterY());
        }

        /// A press on @p item, the mouse moved right by @p dx in steps and released: a drag of the control
        void DragRight(const ImGuiItemRecord& item, float dx) {
            const ImVec2 from(item.CenterX(), item.CenterY());
            ImGuiIO& io = ImGui::GetIO();
            // A second press inside the double click time would turn a drag into a text field
            const int pauseFrames = static_cast<int>(io.MouseDoubleClickTime / kFrameSeconds) + 1;
            for (int i = 0; i < pauseFrames; ++i) {
                Frame();
            }
            io.AddMousePosEvent(from.x, from.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            for (int step = 1; step <= kDragSteps; ++step) {
                io.AddMousePosEvent(from.x + dx * static_cast<float>(step) / kDragSteps, from.y);
                Frame();
            }
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        /// In the open "..." menu, opens the size combo and clicks the row whose text holds @p text; @p last scrolls the list to its end first, where Custom... is
        void PickSize(StringView text, bool last = false) {
            ASSERT_NO_FATAL_FAILURE(Click("size"));
            if (last) {
                const ImGuiItemRecord* first = FindText(kFreeRowText);
                ASSERT_NE(first, nullptr);
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(first->CenterX(), first->CenterY());
                for (int i = 0; i < kMaxScrolls; ++i) {
                    io.AddMouseWheelEvent(0.0f, -1.0f);
                    Frame();
                }
                Settle();
            }
            ASSERT_NO_FATAL_FAILURE(ClickText(text));
        }

        float _hostWidth = kDisplaySize.x;  // the width of the window the bar is drawn into
        PhysicsDebugDrawOptions _physics;   // the switch of the process as the case found it
        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _widget;
        CommandRecorder _commands;
    };

    TEST_F(ViewportToolbarAssetTest, ADeviceRowOfTheSizeComboIsTheShapeAndBringsTheDeviceSafeArea) {
        const Span<const PreviewDevice> devices = UIPreview::GetDevices();
        ASSERT_FALSE(devices.empty());
        ASSERT_NO_FATAL_FAILURE(OpenMenu());
        ASSERT_NO_FATAL_FAILURE(PickSize(devices[0].name));

        const PreviewSettings preview = Toolbar().GetPreview();
        EXPECT_EQ(preview.shape.device, 0);
        EXPECT_FALSE(preview.shape.custom);
        EXPECT_EQ(preview.safeArea, SafeAreaSimulation::Device);

        ASSERT_NO_FATAL_FAILURE(PickSize(kFreeRowText));
        EXPECT_EQ(Toolbar().GetPreview().shape.device, -1);
        EXPECT_EQ(Toolbar().GetPreview().safeArea, SafeAreaSimulation::None) << "another size drops the device's safe area";
    }

    TEST_F(ViewportToolbarAssetTest, RotateDoesNothingForTheFreeShapeAndTurnsAnAspect) {
        ASSERT_NO_FATAL_FAILURE(OpenMenu());
        ASSERT_NO_FATAL_FAILURE(Click("rotate"));
        EXPECT_FALSE(Toolbar().GetPreview().shape.rotated) << "Rotate is disabled for Free";

        ASSERT_NO_FATAL_FAILURE(PickSize("16:9"));
        ASSERT_NO_FATAL_FAILURE(Click("rotate"));
        EXPECT_TRUE(Toolbar().GetPreview().shape.rotated);
    }

    TEST_F(ViewportToolbarAssetTest, TheCustomSidesAreShownOnlyForCustomAndATypedSideIsClampedOnEnter) {
        ASSERT_NO_FATAL_FAILURE(OpenMenu());
        EXPECT_EQ(Find("customWidth"), nullptr);
        EXPECT_EQ(Find("customHeight"), nullptr);

        ASSERT_NO_FATAL_FAILURE(PickSize(kCustomRowText, true));
        ASSERT_TRUE(Toolbar().GetPreview().shape.custom);
        ASSERT_NE(Find("customHeight"), nullptr);
        ASSERT_NO_FATAL_FAILURE(Click("customWidth"));
        ImGuiIO& io = ImGui::GetIO();
        io.AddInputCharactersUTF8("9999");
        Settle();
        EXPECT_EQ(Toolbar().GetPreview().shape.customWidth, PreviewShape{}.customWidth) << "typing alone changes nothing";

        io.AddKeyEvent(ImGuiKey_Enter, true);
        Frame();
        io.AddKeyEvent(ImGuiKey_Enter, false);
        Settle();
        EXPECT_EQ(Toolbar().GetPreview().shape.customWidth, kMaxPreviewSide);
    }

    TEST_F(ViewportToolbarAssetTest, TheOverlaysDropdownOpensOnItsButtonAndASwitchInItChangesThePreview) {
        EXPECT_EQ(Find("viewBounds"), nullptr);
        ASSERT_NO_FATAL_FAILURE(Click("overlays"));
        ASSERT_NE(Find("viewBounds"), nullptr);
        EXPECT_NE(Find("landscape"), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click("viewBounds"));
        EXPECT_TRUE(Toolbar().GetPreview().overlays.viewBounds);
        EXPECT_NE(Find("viewBounds"), nullptr) << "a click inside keeps the popup open";

        ClickAt(kOutside.x, kOutside.y);
        EXPECT_EQ(Find("viewBounds"), nullptr);
    }

    TEST_F(ViewportToolbarAssetTest, SavePictureInTheMenuRunsTheCaptureCommandAndClosesIt) {
        const CommandRecorder recorder;

        ASSERT_NO_FATAL_FAILURE(OpenMenu());
        ASSERT_NO_FATAL_FAILURE(ClickText(kSavePictureText));

        EXPECT_EQ(recorder.Count(EditorCommandIds::kViewportCapture), 1u);
        EXPECT_EQ(Find("size"), nullptr);
    }

    TEST_F(ViewportToolbarAssetTest, ThePhysicsSwitchOfTheOverlaysTurnsTheDebugDrawOnAndShowsItsLayers) {
        const PhysicsDebugDrawOptions& options = PhysicsDebugDraw::GetInstance().GetOptions();
        ASSERT_NO_FATAL_FAILURE(Click("overlays"));
        EXPECT_EQ(Find("physicsBounds"), nullptr) << "no layers while the debug draw is off";

        ASSERT_NO_FATAL_FAILURE(ClickText(kPhysicsText));
        EXPECT_TRUE(options.enabled);
        ASSERT_NO_FATAL_FAILURE(Click("physicsBounds"));
        EXPECT_TRUE(options.bounds);
    }

    TEST_F(ViewportToolbarAssetTest, ADeviceSwitchOfTheOverlaysChecksItsShape) {
        const Span<const PreviewDevice> devices = UIPreview::GetDevices();
        ASSERT_FALSE(devices.empty());
        ASSERT_NO_FATAL_FAILURE(Click("overlays"));
        ASSERT_NO_FATAL_FAILURE(ClickText(Format("{}##checked", devices[0].name)));

        EXPECT_EQ(Toolbar().GetShapeMask(), uint64_t{1});
    }

    TEST_F(ViewportToolbarAssetTest, TheBarIsOneRowAndTheSizeSafeAreaRotateAndPictureAreInItsMenu) {
        const ImGuiItemRecord* tool = Find("toolMove");
        ASSERT_NE(tool, nullptr);
        const float line = tool->CenterY();
        for (const char* id : {"toolRotate", "toolScale", "toolCollider", "snap", "overlays", "more"}) {
            const ImGuiItemRecord* item = Find(id);
            ASSERT_NE(item, nullptr) << id;
            EXPECT_NEAR(item->CenterY(), line, kSameLine) << id;
        }
        for (const char* id : {"size", "safeArea", "rotate"}) {
            EXPECT_EQ(Find(id), nullptr) << id;
        }
        EXPECT_EQ(FindText(kSavePictureText), nullptr);

        ASSERT_NO_FATAL_FAILURE(OpenMenu());
        for (const char* id : {"size", "safeArea", "rotate"}) {
            EXPECT_NE(Find(id), nullptr) << id;
        }
        EXPECT_NE(FindText(kSavePictureText), nullptr);
    }

    TEST_F(ViewportToolbarAssetTest, TheClicksButtonNamesWhoGetsThemAndFlipsIt) {
        EXPECT_EQ(FindText(kEditorClicksText), nullptr);
        ASSERT_NO_FATAL_FAILURE(ClickText(kAppClicksText));
        EXPECT_EQ(Toolbar().GetInputMode(), ViewportInputMode::Edit);
        EXPECT_EQ(FindText(kAppClicksText), nullptr);

        ASSERT_NO_FATAL_FAILURE(ClickText(kEditorClicksText));
        EXPECT_EQ(Toolbar().GetInputMode(), ViewportInputMode::Play);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewportInputMode), 2u);
    }

    TEST_F(ViewportToolbarAssetTest, TheClicksButtonIsNotShownWhileTheScenesAreEdited) {
        CoreManager::GetPlaySession().BeginEditing();
        Settle();

        EXPECT_EQ(FindText(kAppClicksText), nullptr);
        EXPECT_EQ(FindText(kEditorClicksText), nullptr);
        ASSERT_NO_FATAL_FAILURE(Click("toolRotate"));
        EXPECT_EQ(Toolbar().GetGizmoSettings().tool, Gizmo::Tool::Rotate) << "the tools are the editor's while every click is";

        CoreManager::GetPlaySession().Reset();
    }

    TEST_F(ViewportToolbarAssetTest, ResetShowsOnlyWhileTheCameraMovedAndCarriesTheZoom) {
        EXPECT_EQ(Find("cameraReset"), nullptr);

        Toolbar().PublishCamera(150.0f, true);
        Settle();
        ASSERT_NO_FATAL_FAILURE(ClickText("150%"));
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewportCameraReset), 1u);
    }

    TEST_F(ViewportToolbarAssetTest, TheToolsAreOffForTheAppsClicksAndSetTheToolAndTheSpaceForTheEditors) {
        ASSERT_NO_FATAL_FAILURE(Click("toolRotate"));
        EXPECT_EQ(Toolbar().GetGizmoSettings().tool, Gizmo::Tool::Translate);
        EXPECT_EQ(_commands.Count(EditorCommandIds::kViewportToolRotate), 0u);
        ASSERT_NO_FATAL_FAILURE(Click("snap"));
        EXPECT_EQ(FindText("##snapAngle"), nullptr) << "the Snap dropdown does not open while the app gets the clicks";

        ASSERT_NO_FATAL_FAILURE(ClickText(kAppClicksText));
        ASSERT_NO_FATAL_FAILURE(Click("toolRotate"));
        EXPECT_EQ(Toolbar().GetGizmoSettings().tool, Gizmo::Tool::Rotate);
        ASSERT_NO_FATAL_FAILURE(Click("toolCollider"));
        EXPECT_EQ(Toolbar().GetGizmoSettings().tool, Gizmo::Tool::Collider);
        ASSERT_NO_FATAL_FAILURE(ClickText(kWorldText));
        EXPECT_EQ(Toolbar().GetGizmoSettings().space, Gizmo::Space::Local);
        EXPECT_EQ(FindText(kWorldText), nullptr) << "the Local button replaces World";
    }

    TEST_F(ViewportToolbarAssetTest, AtAPhonesWidthEveryControlIsInTheRowOrInTheMenuAndWorksThere) {
        ApplyImGuiTheme(ImGui::GetStyle(), 1.0f, ImGuiSizeProfile::Touch);
        _hostWidth = kPhoneWidth;
        Toolbar().PublishCamera(150.0f, true);
        Settle();
        const ImGuiItemRecord* more = Find("more");
        ASSERT_NE(more, nullptr);
        EXPECT_LE(more->CenterX(), kPhoneWidth);
        constexpr const char* kTexts[] = {"##toolMove", "##toolRotate", "##toolScale", "##toolCollider", "World", "Clicks: App", "##snap", "##overlays", "150%"};
        Vector<const char*> moved;
        for (const char* text : kTexts) {
            if (FindText(text) == nullptr) {
                moved.push_back(text);
            }
        }
        ASSERT_FALSE(moved.empty()) << "the row holds all of it, so nothing is tested";

        ASSERT_NO_FATAL_FAILURE(OpenMenu());
        for (const char* text : moved) {
            EXPECT_NE(FindText(text), nullptr) << text;
        }
    }

    TEST_F(ViewportToolbarAssetTest, ANarrowBarMovesItsTailIntoTheMenuAndItWorksThere) {
        _hostWidth = kNarrowWidth;
        Settle();
        ASSERT_EQ(Find("overlays"), nullptr);

        ASSERT_NO_FATAL_FAILURE(OpenMenu());
        ASSERT_NO_FATAL_FAILURE(Click("overlays"));
        ASSERT_NO_FATAL_FAILURE(Click("viewBounds"));
        EXPECT_TRUE(Toolbar().GetPreview().overlays.viewBounds);
    }

    TEST_F(ViewportToolbarAssetTest, ASnapStepIsDisabledWhileItsSwitchIsOffAndADragStopsAtItsMaximum) {
        ASSERT_NO_FATAL_FAILURE(ClickText(kAppClicksText));
        ASSERT_NO_FATAL_FAILURE(Click("snap"));
        const ImGuiItemRecord* step = FindInDropdown("snapAngleRow", "angleStep");
        ASSERT_NE(step, nullptr);
        ASSERT_NO_FATAL_FAILURE(DragRight(*step, kLongDrag));
        EXPECT_EQ(Toolbar().GetGizmoSettings().snap.angleStep, Gizmo::kDefaultAngleStep) << "the step of a switch that is off is disabled";

        ASSERT_NO_FATAL_FAILURE(Click("snapAngle"));
        EXPECT_TRUE(Toolbar().GetGizmoSettings().snap.angle);
        step = FindInDropdown("snapAngleRow", "angleStep");
        ASSERT_NE(step, nullptr);
        ASSERT_NO_FATAL_FAILURE(DragRight(*step, kLongDrag));
        EXPECT_EQ(Toolbar().GetGizmoSettings().snap.angleStep, kMaxAngleStep);
    }

    TEST_F(ViewportToolbarAssetTest, TheSnapStepsOfTheAssetHaveTheRangeAndSpeedOfTheGizmo) {
        const IntrusivePtr<PanelAsset>& asset = _widget->GetHolder().Current();
        ASSERT_NE(asset, nullptr);
        struct Expected {
            StringView id;
            float max = 0.0f;
            float speed = 0.0f;
        };
        const Expected steps[] = {{"positionStep", kMaxPositionStep, kPositionStepSpeed}, {"angleStep", kMaxAngleStep, kAngleStepSpeed}, {"scaleStep", kMaxScaleStep, kScaleStepSpeed}};
        for (const Expected& expected : steps) {
            const PanelElement* element = FindElement(asset->elements, expected.id);
            ASSERT_NE(element, nullptr) << String(expected.id.data(), expected.id.size()).c_str();
            const PanelNumber* number = element->Cast<PanelNumber>();
            ASSERT_NE(number, nullptr);
            EXPECT_EQ(number->min, kMinSnapStep);
            EXPECT_EQ(number->max, expected.max);
            EXPECT_EQ(number->step, expected.speed);
        }
    }

    TEST_F(ViewportToolbarAssetTest, TheQualityComboIsInTheMenuAndTheBadgeOfAPreviewEndsIt) {
        RenderQuality& quality = CoreManager::GetRenderQuality();
        EXPECT_EQ(Find("qualityPreview"), nullptr);
        ASSERT_NO_FATAL_FAILURE(OpenMenu());
        ASSERT_NO_FATAL_FAILURE(Click("quality"));
        ASSERT_NO_FATAL_FAILURE(ClickText(" Low"));
        EXPECT_EQ(quality.GetPreview(), Optional<QualityLevel>(QualityLevel::Low));

        ASSERT_NE(FindText("Preview: Low"), nullptr) << "the badge";
        // The first press outside an open menu closes it and reaches nothing
        ASSERT_NO_FATAL_FAILURE(Click("qualityPreview"));
        ASSERT_NO_FATAL_FAILURE(Click("qualityPreview"));
        EXPECT_FALSE(quality.GetPreview().has_value());
        EXPECT_EQ(Find("qualityPreview"), nullptr);
    }

    TEST_F(ViewportToolbarAssetTest, ASteadyFrameWithTheOverlaysOpenAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Click("overlays"));
        ASSERT_NE(Find("viewBounds"), nullptr);
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(ViewportToolbarAssetTest, ASteadyFrameOfANarrowBarWithItsMenuOpenAllocatesNothing) {
        _hostWidth = kNarrowWidth;
        Settle();
        ASSERT_NO_FATAL_FAILURE(OpenMenu());
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
