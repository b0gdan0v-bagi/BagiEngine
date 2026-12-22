#include <BECore/Input/UIInput.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UITooltip.h>
#include <Common/FrameLoopHarness.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/UIInputEvents.h>

namespace BECore::Tests {

    namespace {

        constexpr double kLongSeconds = 10.0;
        constexpr int kMaxFrames = 1000;
        constexpr float kRunSeconds = 0.5f;  // of every blend and transition below
        constexpr int kRunFrames = static_cast<int>(kRunSeconds / FrameLoopHarness::kFrameSeconds);
        constexpr int kFrameSlack = 2;
        constexpr uint8_t kRestRed = 40;
        constexpr uint8_t kHoverRed = 80;

        // "Button" eases its hover, "Tip" has a tooltip, "Fader" fades in and out, "List" scrolls; the canvas "Dialog" fades as a whole. The centres are what a test points at
        constexpr StringView kScene = R"(
<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Hud" layer="10"><components>
    <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
      <elements>
        <element type="UIElement" name="Button" x="10" y="10" width="200" height="60" color="40,40,40,255" hoverColor="80,80,80,255" stateDuration="0.5">
          <components><component type="UIInputClicker" action="Go"/></components>
        </element>
        <element type="UIElement" name="Tip" x="300" y="10" width="100" height="40" color="50,50,50,255">
          <components><component type="UIInputClicker" action="Tip"/><component type="UITooltipComponent" text="Hint"/></components>
        </element>
        <element type="UIElement" name="Fader" x="10" y="100" width="100" height="40" color="90,90,90,255">
          <components><component type="UITransitionComponent" duration="0.5" ease="Linear"/></components>
        </element>
        <element type="UIScrollView" name="List" x="600" y="10" width="100" height="100">
          <children><element type="UIElement" x="0" y="0" width="100" height="5000" color="60,60,60,255"/></children>
        </element>
        <element type="UIListView" name="Items" x="600" y="200" width="100" height="100">
          <children><element type="UIElement" height="20" color="70,70,70,255"/></children>
        </element>
      </elements>
    </component>
  </components></node>
  <node name="Dialog" layer="20"><components>
    <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" transitionDuration="0.5" transitionEase="Linear">
      <elements>
        <element type="UIElement" name="Box" x="500" y="300" width="100" height="100" color="120,120,120,255"/>
      </elements>
    </component>
  </components></node>
</nodes></scene></scenes></SceneManager>)";

        constexpr Vec2 kButtonCentre{110.0f, 40.0f};
        constexpr Vec2 kTipCentre{350.0f, 30.0f};
        constexpr Rect kButtonRect{10.0f, 10.0f, 200.0f, 60.0f};
        constexpr Rect kFaderRect{10.0f, 100.0f, 100.0f, 40.0f};
        constexpr Rect kBoxRect{500.0f, 300.0f, 100.0f, 100.0f};

        class CountSource : public UIListSource {
        public:
            uint32_t count = 1000;
            uint32_t binds = 0;

            [[nodiscard]] uint32_t GetCount() const override {
                return count;
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(uint32_t /*index*/, UIElement& /*item*/) override {
                ++binds;
            }
        };

        /// The in-game UI asks the loop for the frames of what moves by time alone (`BECore/Time/CLAUDE.md`, "A UI that moves by time")
        class UIFrameDemandTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _renderer = New<RecordingRenderer>();
                _renderer->width = 800.0f;
                _renderer->height = 600.0f;
                CoreManager::GetRendererManager().SetRenderer(_renderer);
            }

            void TearDown() override {
                CoreManager::GetRendererManager().SetRenderer({});
                CoreManager::GetFontAtlasLibrary().Clear();
            }

            /// Gives the loop its draw and lets it come to rest on a first picture
            void Start(FrameLoopHarness& loop) {
                loop.SetDraw([this] {
                    _renderer->ClearCalls();
                    CoreManager::GetSceneManager().DrawAll();
                });
                ASSERT_TRUE(loop.Settle());
            }

            /// The pointer comes to @p at, as an event of the window that wakes the loop
            static void PointAt(Vec2 at) {
                CoreManager::GetUIInput().DispatchMouseMotion(Motion(at.x, at.y));
                WakeMainLoop();
            }

            /// Runs @p change in a frame, before its draw
            static void InAFrame(FrameLoopHarness& loop, MoveOnlyFunction<void()> change) {
                loop.RunAfterNextUpdate(std::move(change));
                CoreManager::GetFrameDemand().Request();
                ASSERT_EQ(loop.Step(), FramePlanKind::Frame);
            }

            /// Iterations until the loop sleeps; the frames that ran
            static int FramesToRest(FrameLoopHarness& loop) {
                int frames = 0;
                while (frames < kMaxFrames && loop.Step() == FramePlanKind::Frame) {
                    ++frames;
                }
                return frames;
            }

            /// The last picture's plain rect at @p area, null when it has none
            const DrawCall* DrawnAt(const Rect& area) const {
                for (const DrawCall& call : _renderer->calls) {
                    if (call.kind == DrawKind::Rect && call.rect.x == area.x && call.rect.y == area.y && call.rect.w == area.w && call.rect.h == area.h) {
                        return &call;
                    }
                }
                return nullptr;
            }

            [[nodiscard]] bool ShowsTooltip() const {
                return std::any_of(_renderer->calls.begin(), _renderer->calls.end(),
                                   [](const DrawCall& call) { return call.kind == DrawKind::Rect && ColorsEqual(call.color, UITooltip::kPlateColor); });
            }

            static IntrusivePtr<UICanvasComponent> Canvas(PoolString node) {
                for (const auto& child : CoreManager::GetSceneManager().GetActiveScene()->GetRootNode().GetChildren()) {
                    if (child->GetName() == node) {
                        return child->GetComponent<UICanvasComponent>();
                    }
                }
                return {};
            }

            IntrusivePtr<RecordingRenderer> _renderer;
        };

    }  // namespace

    TEST_F(UIFrameDemandTest, ASteadyCanvasAsksForNothing) {
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        EXPECT_NE(DrawnAt(kButtonRect), nullptr) << "the picture of the last frame stays";
    }

    TEST_F(UIFrameDemandTest, AHoverBlendRunsToItsEndWithNoFurtherInput) {
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        ASSERT_EQ(Require(DrawnAt(kButtonRect)).color.r, kRestRed);

        PointAt(kButtonCentre);

        EXPECT_GE(FramesToRest(loop), kRunFrames);
        EXPECT_EQ(Require(DrawnAt(kButtonRect)).color.r, kHoverRed);
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
    }

    TEST_F(UIFrameDemandTest, APausedGameSleepsOverABlendThatItsTimeCannotMove) {
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        CoreManager::GetPause().SetPaused(true);
        ASSERT_TRUE(loop.Settle());

        PointAt(kButtonCentre);

        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        EXPECT_EQ(Require(DrawnAt(kButtonRect)).color.r, kRestRed);

        CoreManager::GetPause().SetPaused(false);
        loop.Run(1.0);
        EXPECT_EQ(Require(DrawnAt(kButtonRect)).color.r, kHoverRed);
    }

    TEST_F(UIFrameDemandTest, AnElementThatHidesAndShowsRunsToItsEnd) {
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        const auto canvas = Canvas("Hud"_intern);
        ASSERT_TRUE(canvas);

        ASSERT_NO_FATAL_FAILURE(InAFrame(loop, [&canvas] { canvas->SetElementVisible("Fader"_intern, false); }));
        ASSERT_NE(DrawnAt(kFaderRect), nullptr) << "it leaves";

        EXPECT_GE(FramesToRest(loop), kRunFrames - kFrameSlack);
        EXPECT_EQ(DrawnAt(kFaderRect), nullptr) << "and the frame after its run laid it out of the picture";
        EXPECT_EQ(loop.Run(kLongSeconds), 0);

        ASSERT_NO_FATAL_FAILURE(InAFrame(loop, [&canvas] { canvas->SetElementVisible("Fader"_intern, true); }));
        EXPECT_GE(FramesToRest(loop), kRunFrames - kFrameSlack);
        EXPECT_EQ(Require(DrawnAt(kFaderRect)).color.a, 255);
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
    }

    TEST_F(UIFrameDemandTest, ACanvasThatHidesAndShowsRunsToItsEnd) {
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        Scene& scene = *CoreManager::GetSceneManager().GetActiveScene();

        ASSERT_NO_FATAL_FAILURE(InAFrame(loop, [&scene] { UICanvasComponent::SetVisibleByName(scene, "Dialog"_intern, false); }));
        EXPECT_GE(FramesToRest(loop), kRunFrames - kFrameSlack);
        EXPECT_EQ(DrawnAt(kBoxRect), nullptr);

        ASSERT_NO_FATAL_FAILURE(InAFrame(loop, [&scene] { UICanvasComponent::SetVisibleByName(scene, "Dialog"_intern, true); }));
        EXPECT_GE(FramesToRest(loop), kRunFrames - kFrameSlack);
        EXPECT_EQ(Require(DrawnAt(kBoxRect)).color.a, 255);
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
    }

    TEST_F(UIFrameDemandTest, ATooltipComesAfterItsDelayWithTheLoopAsleepInBetween) {
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        const double hovered = CoreManager::GetTime().GetTotalTime();

        PointAt(kTipCentre);
        int frames = 0;
        int sleeps = 0;
        for (int i = 0; i < kMaxFrames && !ShowsTooltip(); ++i) {
            if (loop.Step() == FramePlanKind::Frame) {
                ++frames;
            } else {
                ++sleeps;
            }
        }

        ASSERT_TRUE(ShowsTooltip());
        EXPECT_GE(sleeps, 1);
        EXPECT_LE(frames, 2 * (FrameDemand::kSettleFrames + 2)) << "the delay was slept through";
        EXPECT_NEAR(CoreManager::GetTime().GetTotalTime() - hovered, UITooltip::kHoverDelay, kFrameSlack * 2 * FrameLoopHarness::kFrameSeconds);
        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        EXPECT_TRUE(ShowsTooltip());
    }

    TEST_F(UIFrameDemandTest, AScrollViewAsksForFramesOnlyWhileItMoves) {
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        const auto canvas = Canvas("Hud"_intern);
        ASSERT_TRUE(canvas);
        UIScrollView& list = Require(canvas->GetRoot().FindByName("List"_intern)->AsScrollView());

        ASSERT_NO_FATAL_FAILURE(InAFrame(loop, [] { CoreManager::GetUIInput().DispatchMouseButtonDown(Button(650.0f, 90.0f, true)); }));
        for (const float y : {60.0f, 30.0f, 0.0f}) {
            ASSERT_NO_FATAL_FAILURE(InAFrame(loop, [y] { CoreManager::GetUIInput().DispatchMouseMotion(Motion(650.0f, y, SDL_BUTTON_LMASK)); }));
        }
        const float released = list.GetOffset();
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(650.0f, 0.0f, false));
        WakeMainLoop();

        EXPECT_GT(FramesToRest(loop), kRunFrames) << "the fling runs with no further event";
        EXPECT_GT(list.GetOffset(), released);
        EXPECT_FALSE(list.GetMotion().IsMoving());
        EXPECT_EQ(list.GetThumbOpacity(), 1.0f) << "the bar lingers, and the loop sleeps meanwhile";
        constexpr int kFadeFrames = static_cast<int>(UIScrollView::kThumbFadeSeconds / FrameLoopHarness::kFrameSeconds);
        constexpr int kLingerFrames = static_cast<int>(UIScrollView::kThumbLingerSeconds / FrameLoopHarness::kFrameSeconds);
        const int faded = loop.Run(kLongSeconds);
        EXPECT_GE(faded, kFadeFrames) << "a frame for each step of the fade";
        EXPECT_LT(faded, kFadeFrames + kLingerFrames / 4) << "and none for the time it lingers";
        EXPECT_EQ(list.GetThumbOpacity(), 0.0f);
        EXPECT_EQ(loop.Run(kLongSeconds), 0);

        // A scroll from code wakes the loop by itself
        list.ScrollTo(0.0f, true);
        EXPECT_GT(FramesToRest(loop), kFrameSlack);
        EXPECT_EQ(list.GetOffset(), 0.0f);
        (void)loop.Run(kLongSeconds);
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
    }

    TEST_F(UIFrameDemandTest, AViewHiddenDuringAGlideLetsTheLoopSleep) {
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        const auto canvas = Canvas("Hud"_intern);
        ASSERT_TRUE(canvas);
        UIScrollView& list = Require(canvas->GetRoot().FindByName("List"_intern)->AsScrollView());

        ASSERT_NO_FATAL_FAILURE(InAFrame(loop, [] { CoreManager::GetUIInput().DispatchMouseWheel(WheelTurn(650.0f, 60.0f, 0.0f, -1.0f)); }));
        ASSERT_TRUE(list.GetMotion().IsMoving());
        ASSERT_NO_FATAL_FAILURE(InAFrame(loop, [canvas] { canvas->SetElementVisible("List"_intern, false); }));
        (void)loop.Run(kLongSeconds);

        EXPECT_EQ(loop.Run(kLongSeconds), 0);
        EXPECT_FALSE(list.GetMotion().IsMoving());
        EXPECT_EQ(list.GetOffset(), UIScrollModel::kWheelStep) << "it is where the wheel sent it";
    }

    TEST_F(UIFrameDemandTest, AnAnimatedScrollOfADisabledViewReachesItsTarget) {
        constexpr float kTarget = 300.0f;
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        const auto canvas = Canvas("Hud"_intern);
        ASSERT_TRUE(canvas);
        UIScrollView& list = Require(canvas->GetRoot().FindByName("List"_intern)->AsScrollView());

        list.groupDisabled = true;
        list.ScrollTo(kTarget, true);
        (void)loop.Run(kLongSeconds);

        EXPECT_EQ(list.GetOffset(), kTarget);
        EXPECT_EQ(loop.Run(kLongSeconds), 0);
    }

    TEST_F(UIFrameDemandTest, AListAtRestAsksForNothingAndANewSourceIsShownByItself) {
        FrameLoopHarness loop(kScene);
        ASSERT_NO_FATAL_FAILURE(Start(loop));
        const auto canvas = Canvas("Hud"_intern);
        ASSERT_TRUE(canvas);
        auto& list = Require(canvas->GetRoot().FindByName("Items"_intern)->AsListView());
        ASSERT_EQ(loop.Run(kLongSeconds), 0);

        auto source = New<CountSource>();
        list.SetSource(source);
        EXPECT_GT(FramesToRest(loop), 0);
        EXPECT_GT(source->binds, 0u);
        EXPECT_EQ(loop.Run(kLongSeconds), 0);

        // A count that moved with no word about it is seen by the next frame there is, and that is the last
        source->count = 2;
        ASSERT_NO_FATAL_FAILURE(InAFrame(loop, [] {}));
        EXPECT_EQ(list.GetShownChildren().size(), 2u);
        EXPECT_LE(FramesToRest(loop), kFrameSlack);
    }

    TEST_F(UIFrameDemandTest, TheTrackerNamesTheMomentItChangesByItself) {
        const auto element = New<UIElement>();
        UITooltip::Tracker tracker;
        EXPECT_FALSE(tracker.GetNextChangeTime().has_value());

        tracker.Update(element.Get(), false, false, 1.0);
        EXPECT_EQ(tracker.GetNextChangeTime(), Optional<double>(1.0 + UITooltip::kHoverDelay)) << "a resting mouse";
        tracker.Update(element.Get(), false, false, 2.0);
        EXPECT_FALSE(tracker.GetNextChangeTime().has_value()) << "shown until the pointer does something";
        tracker.Update(element.Get(), false, true, 3.0);
        EXPECT_FALSE(tracker.GetNextChangeTime().has_value()) << "a press hid it";

        tracker.Update(element.Get(), true, true, 4.0);
        EXPECT_EQ(tracker.GetNextChangeTime(), Optional<double>(4.0 + UITooltip::kLongPress)) << "a held finger";
        tracker.Update(element.Get(), true, true, 5.0);
        EXPECT_FALSE(tracker.GetNextChangeTime().has_value()) << "shown while it is held";
        tracker.Update(element.Get(), true, false, 6.0);
        EXPECT_EQ(tracker.GetNextChangeTime(), Optional<double>(6.0 + UITooltip::kTouchLinger)) << "lifted";
        tracker.Update(element.Get(), true, false, 6.0 + UITooltip::kTouchLinger);
        EXPECT_FALSE(tracker.GetNextChangeTime().has_value());
    }

}  // namespace BECore::Tests
