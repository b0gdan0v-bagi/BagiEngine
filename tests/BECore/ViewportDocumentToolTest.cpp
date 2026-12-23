// The Viewport while an app document with a tool is open (ViewportWidgetHarness.h).

#include <BECore/Edit/PlayEvents.h>
#include <BECore/TestAppDocument.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/ViewportWidgetHarness.h>
#include <Common/Printers.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <chrono>

namespace BECore::Tests {

    namespace {

        using Phase = AppDocumentPointerPhase;
        using Phases = Vector<AppDocumentPointerPhase>;

        /// The frames after which a demand that nobody repeats is spent
        constexpr int kDemandFrames = FrameDemand::kSettleFrames + 2;

        class Editor : public SubscriptionHolder {
        public:
            Editor() {
                Subscribe<ViewportEditClickEvent, &Editor::OnClick>(this);
                Subscribe<NodeTransformEditEvent, &Editor::OnTransform>(this);
                Subscribe<EditorCommandEvent, &Editor::OnCommand>(this);
            }

            int clicks = 0;
            int transforms = 0;
            Vector<PoolString> commands;

        private:
            void OnClick(const ViewportEditClickEvent&) {
                ++clicks;
            }
            void OnTransform(const NodeTransformEditEvent&) {
                ++transforms;
            }
            void OnCommand(const EditorCommandEvent& event) {
                commands.push_back(event.commandId);
            }
        };

        class ViewportDocumentToolTest : public ViewportWidgetHarness {
        protected:
            void SetUp() override {
                ViewportWidgetHarness::SetUp();
                IntrusivePtr<TestAppDocument> document = New<TestAppDocument>("number"_intern);
                _document = document.Get();
                _document->hasTool = true;
                _document->files[String("first")] = 1;
                ASSERT_TRUE(AppDocuments::GetInstance().Add(std::move(document)));
            }

            void TearDown() override {
                ViewportWidgetHarness::TearDown();
                AppDocuments::DestroyInstance();
            }

            void Open() {
                ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(*_document, "first"));
                Frames(2);
            }

            /// Where the pointer of the screen lies in the target
            [[nodiscard]] Vec2 InTarget(ImVec2 at) const {
                return {at.x - _imageMin.x, at.y - _imageMin.y};
            }

            /// One wheel turn with the pointer at @p at
            void Wheel(ImVec2 at, Vec2 notches) {
                MouseMoveTo(at);
                ImGui::GetIO().AddMouseWheelEvent(notches.x, notches.y);
                Drain();
                Frames(2);
            }

            RecordingDocumentTool& Tool() {
                return _document->tool;
            }

            /// What the tool was told of presses, the hovering left out
            Phases Presses() {
                Phases presses;
                for (const Phase phase : Tool().Phases()) {
                    if (phase != Phase::Hover && phase != Phase::Leave) {
                        presses.push_back(phase);
                    }
                }
                return presses;
            }

            TestAppDocument* _document = nullptr;
            Editor _editor;
        };

    }  // namespace

    TEST_F(ViewportDocumentToolTest, AMouseDragIsTheToolsInTargetPixelsAndNeitherAClickNorAGizmoDrag) {
        SelectBox();
        Open();
        // The middle of the selected node, where its move handle would be
        const ImVec2 from{_imageMin.x + 400.0f, _imageMin.y + 400.0f};
        const ImVec2 to{from.x + 60.0f, from.y + 20.0f};

        MouseDrag(from, to);

        ASSERT_EQ(Presses(), (Phases{Phase::Press, Phase::Drag, Phase::Release}));
        for (const AppDocumentPointerEvent& event : Tool().events) {
            if (event.phase == Phase::Press) {
                EXPECT_EQ(event.target, InTarget(from));
            } else if (event.phase == Phase::Release) {
                EXPECT_EQ(event.target, InTarget(to));
            }
        }
        EXPECT_EQ(_editor.clicks, 0);
        EXPECT_EQ(_editor.transforms, 0);
    }

    TEST_F(ViewportDocumentToolTest, TheToolDrawsOverTheSceneInTheViewportsPass) {
        Open();
        _renderer->ClearCalls();
        _renderer->callsInPass = 0;

        Frame();

        const auto marked = std::find_if(_renderer->calls.begin(), _renderer->calls.end(), [](const DrawCall& call) { return call.color.r == RecordingDocumentTool::kMarkRed; });
        ASSERT_NE(marked, _renderer->calls.end());
        const size_t at = static_cast<size_t>(marked - _renderer->calls.begin());
        EXPECT_GT(at, 0u) << "after what the scene drew";
        EXPECT_LT(at, _renderer->callsInPass) << "before the target is let go";
    }

    TEST_F(ViewportDocumentToolTest, InThePlayModeTheToolGetsNothingAndDrawsNothing) {
        CoreManager::GetPlaySession().Reset();
        _toolbar.mode = ViewportInputMode::Play;
        Open();

        MouseDrag(_imageCenter, {_imageCenter.x + 40.0f, _imageCenter.y});

        EXPECT_TRUE(Tool().events.empty());
        EXPECT_EQ(Tool().draws, 0);
    }

    TEST_F(ViewportDocumentToolTest, ClosingTheDocumentCancelsTheDrag) {
        Open();
        MouseMoveTo(_imageCenter);
        MouseButton(true);

        ASSERT_TRUE(AppDocuments::GetInstance().RequestClose());
        Frame();

        EXPECT_EQ(Presses(), (Phases{Phase::Press, Phase::Cancel}));
    }

    TEST_F(ViewportDocumentToolTest, ARestoreOfTheScenesCancelsTheDragAndThePressIsNotTakenUpAgain) {
        Open();
        MouseMoveTo(_imageCenter);
        MouseButton(true);

        ScenesWillRestoreEvent::Emit();
        Frames(2);
        MouseButton(false);

        EXPECT_EQ(Presses(), (Phases{Phase::Press, Phase::Cancel}));
    }

    TEST_F(ViewportDocumentToolTest, TheBadgesButtonAsksToCloseAndItsPressIsNotTheTools) {
        Open();
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImGuiWindow* const window = ImGui::FindWindowByName(kViewport);
        const float buttonHeight = ImGui::GetCurrentContext()->FontSizeBase + style.FramePadding.y * 2.0f;
        const ImVec2 button{_imageMin.x + style.WindowPadding.x + style.FramePadding.x, window->ContentRegionRect.Max.y - style.WindowPadding.y - buttonHeight * 0.5f};

        MouseDrag(button, button);

        ASSERT_EQ(_editor.commands.size(), 1u);
        EXPECT_EQ(_editor.commands.front(), EditorCommandIds::kDocumentClose);
        EXPECT_TRUE(Presses().empty());
        EXPECT_EQ(_editor.clicks, 0);
    }

    TEST_F(ViewportDocumentToolTest, AFingerPaintsAndASecondOneTakesTheStrokeBackAndPinches) {
        Open();
        FingerDown(_imageCenter);
        Frames(2);
        ASSERT_EQ(Presses(), (Phases{Phase::Press}));
        const float before = _toolbar.percent;

        const ImVec2 secondStart{_imageCenter.x + 100.0f, _imageCenter.y};
        Emit(FingerEvent(SDL_EVENT_FINGER_DOWN, kSecond, secondStart));
        Frames(2);
        for (int i = 1; i <= 10; ++i) {
            Emit(FingerEvent(SDL_EVENT_FINGER_MOTION, kSecond, {secondStart.x + 10.0f * static_cast<float>(i), secondStart.y}));
            Frame();
        }
        Emit(FingerEvent(SDL_EVENT_FINGER_UP, kSecond, secondStart));
        FingerUp();

        EXPECT_EQ(Presses(), (Phases{Phase::Press, Phase::Cancel}));
        EXPECT_GT(_toolbar.percent, before + kPercentTolerance);
    }

    TEST_F(ViewportDocumentToolTest, TheViewportsFocusAndTheToolsPressMakeTheDocumentTheUndoTarget) {
        Open();
        EditorUndoRegistry& undo = EditorUndoRegistry::GetInstance();

        undo.FocusScene();
        MouseDrag(_imageCenter, _imageCenter);
        EXPECT_TRUE(undo.IsTarget(*_document)) << "a press";

        ImGui::SetWindowFocus(nullptr);
        Frame();
        undo.FocusScene();
        ImGui::SetWindowFocus(kViewport);
        Frames(2);
        EXPECT_TRUE(undo.IsTarget(*_document)) << "the focus arriving";
    }

    TEST_F(ViewportDocumentToolTest, AWheelTurnTheToolTakesDoesNotZoomTheCamera) {
        Open();
        Tool().takesWheel = true;
        const float before = _toolbar.percent;
        const ImVec2 at{_imageMin.x + 450.0f, _imageMin.y + 330.0f};

        Wheel(at, {0.5f, 1.0f});

        ASSERT_EQ(Tool().wheels.size(), 1u);
        EXPECT_EQ(Tool().wheels.front().target, InTarget(at));
        EXPECT_EQ(Tool().wheels.front().notches, (Vec2{0.5f, 1.0f}));
        EXPECT_EQ(_toolbar.percent, before);
    }

    TEST_F(ViewportDocumentToolTest, AWheelTurnTheToolLeavesZoomsTheCamera) {
        Open();
        const float before = _toolbar.percent;

        Wheel(_imageCenter, {0.0f, 1.0f});

        EXPECT_EQ(Tool().wheels.size(), 1u);
        EXPECT_GT(_toolbar.percent, before + kPercentTolerance);
    }

    TEST_F(ViewportDocumentToolTest, AWheelTurnOutsideTheImageIsNotTheTools) {
        Open();
        Tool().takesWheel = true;

        // The window's title bar, above the image
        Wheel({_imageCenter.x, _imageMin.y * 0.5f}, {0.0f, 1.0f});

        EXPECT_TRUE(Tool().wheels.empty());
    }

    TEST_F(ViewportDocumentToolTest, InThePlayModeTheWheelIsNotOfferedToTheTool) {
        CoreManager::GetPlaySession().Reset();
        _toolbar.mode = ViewportInputMode::Play;
        Open();
        Tool().takesWheel = true;

        Wheel(_imageCenter, {0.0f, 1.0f});

        EXPECT_TRUE(Tool().wheels.empty());
    }

    TEST_F(ViewportDocumentToolTest, ADocumentWithoutAToolLeavesTheViewportToTheScene) {
        _document->hasTool = false;
        Open();

        MouseDrag(_imageCenter, _imageCenter);

        EXPECT_EQ(_editor.clicks, 1);
        EXPECT_TRUE(Tool().events.empty());
    }

    TEST_F(ViewportDocumentToolTest, AToolThatNeedsFramesKeepsASleepingEditorGoing) {
        Open();
        FrameDemand& demand = CoreManager::GetFrameDemand();
        demand.Reset();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        const FrameDemand::Clock::time_point now = FrameDemand::Clock::now();
        const auto planAfterFrames = [&] {
            for (int i = 0; i < kDemandFrames; ++i) {
                demand.BeginFrame(now);
                Frame();
                demand.EndFrame();
            }
            return demand.Plan(now, {}).kind;
        };

        const FramePlanKind quiet = planAfterFrames();
        Tool().needsFrames = true;
        const FramePlanKind asked = planAfterFrames();
        demand.Reset();

        EXPECT_EQ(quiet, FramePlanKind::Sleep);
        EXPECT_EQ(asked, FramePlanKind::Frame);
    }

}  // namespace BECore::Tests
