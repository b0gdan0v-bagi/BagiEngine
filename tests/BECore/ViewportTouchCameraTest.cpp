#include <Widgets/Viewport/ViewportCamera.h>
#include <Widgets/Viewport/ViewportTouchCamera.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kFrame = 1.0f / 60.0f;
        constexpr float kTolerance = 1e-3f;
        constexpr Vec2 kStart{300.0f, 200.0f};
        constexpr int kHoldFrames = 40;

        void ExpectVec(Vec2 expected, Vec2 actual) {
            EXPECT_NEAR(expected.x, actual.x, kTolerance);
            EXPECT_NEAR(expected.y, actual.y, kTolerance);
        }

        class ViewportTouchCameraTest : public ::testing::Test {
        protected:
            ViewportTouchResult Press(Vec2 at, bool onImage = true) {
                input = {};
                input.enabled = true;
                input.pressOnImage = onImage;
                return Down(at);
            }

            /// One frame with the first finger down at @p at and the others as `fingerCount`, `first` and `second` say
            ViewportTouchResult Down(Vec2 at) {
                input.finger = {.down = true, .touch = true, .x = at.x, .y = at.y, .seconds = kFrame};
                input.first = at;
                input.fingerCount = std::max<size_t>(input.fingerCount, 1);
                return camera.Step(input);
            }

            ViewportTouchResult Release() {
                input.finger.down = false;
                input.fingerCount = 0;
                return camera.Step(input);
            }

            /// The second finger is down at @p at; the first stays where the last Down put it
            void SecondFingerAt(Vec2 at) {
                input.fingerCount = 2;
                input.second = at;
            }

            ViewportTouchInput input;
            ViewportTouchCamera camera;
        };

    }  // namespace

    TEST_F(ViewportTouchCameraTest, ATapGivesTheTapAtTheReleaseAndNothingBefore) {
        const ViewportTouchResult press = Press(kStart);
        const ViewportTouchResult held = Down({kStart.x + 2.0f, kStart.y});

        EXPECT_FALSE(press.tap);
        EXPECT_FALSE(held.tap);
        EXPECT_FALSE(held.panning);
        ExpectVec({0.0f, 0.0f}, held.pan);

        const ViewportTouchResult release = Release();
        EXPECT_TRUE(release.tap);
        EXPECT_FALSE(release.taken);
    }

    TEST_F(ViewportTouchCameraTest, ADragPansByTheWholeDisplacementThenByTheDeltasAndTheReleaseIsNoTap) {
        Press(kStart);

        const ViewportTouchResult first = Down({kStart.x + kTouchDragThresholdUnits + 5.0f, kStart.y + 3.0f});
        EXPECT_TRUE(first.panning);
        ExpectVec({kTouchDragThresholdUnits + 5.0f, 3.0f}, first.pan);

        const ViewportTouchResult next = Down({kStart.x + kTouchDragThresholdUnits + 9.0f, kStart.y + 1.0f});
        ExpectVec({4.0f, -2.0f}, next.pan);
        EXPECT_TRUE(next.taken);

        const ViewportTouchResult release = Release();
        EXPECT_FALSE(release.tap);
        EXPECT_FALSE(release.panning);
    }

    TEST_F(ViewportTouchCameraTest, ALongPressIsNoPanAndNoTap) {
        Press(kStart);
        ViewportTouchResult held;
        for (int i = 0; i < kHoldFrames; ++i) {
            held = Down(kStart);
        }

        EXPECT_FALSE(held.panning);
        EXPECT_TRUE(held.taken);
        EXPECT_FALSE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, ASecondFingerStartsAPinchThatZoomsByTheRatioOfTheDistances) {
        Press(kStart);
        SecondFingerAt({kStart.x + 100.0f, kStart.y});
        const ViewportTouchResult begin = Down(kStart);
        EXPECT_TRUE(begin.panning);
        EXPECT_NEAR(1.0f, begin.zoomFactor, kTolerance);

        SecondFingerAt({kStart.x + 150.0f, kStart.y});
        const ViewportTouchResult apart = Down(kStart);
        EXPECT_NEAR(1.5f, apart.zoomFactor, kTolerance);
        ExpectVec({kStart.x + 75.0f, kStart.y}, apart.zoomAt);

        SecondFingerAt({kStart.x + 75.0f, kStart.y});
        const ViewportTouchResult together = Down(kStart);
        EXPECT_NEAR(0.5f, together.zoomFactor, kTolerance);

        const ViewportTouchResult same = Down(kStart);
        EXPECT_NEAR(1.0f, same.zoomFactor, kTolerance);
    }

    TEST_F(ViewportTouchCameraTest, ThePinchPansWithTheMidpoint) {
        Press(kStart);
        SecondFingerAt({kStart.x + 100.0f, kStart.y});
        Down(kStart);

        const ViewportTouchResult moved = Down({kStart.x + 10.0f, kStart.y + 20.0f});
        SecondFingerAt({kStart.x + 110.0f, kStart.y + 20.0f});
        const ViewportTouchResult both = Down({kStart.x + 10.0f, kStart.y + 20.0f});

        // The first finger moved alone: the midpoint went half of it
        ExpectVec({5.0f, 10.0f}, moved.pan);
        ExpectVec({5.0f, 10.0f}, both.pan);
    }

    TEST_F(ViewportTouchCameraTest, ThePinchSpendsThePressNoTapAndTheFingerThatStaysPansNothing) {
        Press(kStart);
        SecondFingerAt({kStart.x + 100.0f, kStart.y});
        Down(kStart);

        input.fingerCount = 1;
        const ViewportTouchResult alone = Down({kStart.x + 80.0f, kStart.y + 40.0f});
        EXPECT_FALSE(alone.pan.x != 0.0f || alone.pan.y != 0.0f);
        EXPECT_NEAR(1.0f, alone.zoomFactor, kTolerance);
        EXPECT_TRUE(alone.panning);
        EXPECT_TRUE(alone.taken);

        EXPECT_FALSE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, ASecondFingerDuringADragTurnsItIntoAPinch) {
        Press(kStart);
        Down({kStart.x + 30.0f, kStart.y});
        SecondFingerAt({kStart.x + 130.0f, kStart.y});
        Down({kStart.x + 30.0f, kStart.y});

        input.second = {kStart.x + 230.0f, kStart.y};
        const ViewportTouchResult pinch = Down({kStart.x + 30.0f, kStart.y});

        EXPECT_NEAR(2.0f, pinch.zoomFactor, kTolerance);
        ExpectVec({50.0f, 0.0f}, pinch.pan);
    }

    TEST_F(ViewportTouchCameraTest, AFingerPutDownCloserThanTheMinimumGivesNoZoom) {
        Press(kStart);
        SecondFingerAt({kStart.x + kPinchMinDistanceUnits * 0.5f, kStart.y});
        Down(kStart);

        SecondFingerAt({kStart.x + kPinchMinDistanceUnits * 0.25f, kStart.y});
        const ViewportTouchResult close = Down(kStart);

        EXPECT_NEAR(1.0f, close.zoomFactor, kTolerance);
    }

    TEST_F(ViewportTouchCameraTest, ASecondFingerDuringALongPressDoesNothing) {
        Press(kStart);
        for (int i = 0; i < kHoldFrames; ++i) {
            Down(kStart);
        }
        SecondFingerAt({kStart.x + 100.0f, kStart.y});
        const ViewportTouchResult second = Down(kStart);
        SecondFingerAt({kStart.x + 200.0f, kStart.y});
        const ViewportTouchResult wider = Down(kStart);

        EXPECT_FALSE(second.panning);
        EXPECT_NEAR(1.0f, wider.zoomFactor, kTolerance);
        EXPECT_FALSE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, AFingerThatDoesNotPanMovesNothingAndASecondOnePinches) {
        Press(kStart);
        input.oneFingerPans = false;
        const ViewportTouchResult drag = Down({kStart.x + 60.0f, kStart.y});
        EXPECT_FALSE(drag.panning);
        ExpectVec({0.0f, 0.0f}, drag.pan);

        SecondFingerAt({kStart.x + 160.0f, kStart.y});
        EXPECT_TRUE(Down({kStart.x + 60.0f, kStart.y}).panning);
        SecondFingerAt({kStart.x + 260.0f, kStart.y});
        EXPECT_NEAR(2.0f, Down({kStart.x + 60.0f, kStart.y}).zoomFactor, kTolerance);
    }

    TEST_F(ViewportTouchCameraTest, ASecondFingerPinchesEvenALongPressOfAFingerThatDoesNotPan) {
        Press(kStart);
        input.oneFingerPans = false;
        for (int i = 0; i < kHoldFrames; ++i) {
            Down(kStart);
        }
        SecondFingerAt({kStart.x + 100.0f, kStart.y});
        EXPECT_TRUE(Down(kStart).panning);
        SecondFingerAt({kStart.x + 200.0f, kStart.y});

        EXPECT_NEAR(2.0f, Down(kStart).zoomFactor, kTolerance);
    }

    TEST_F(ViewportTouchCameraTest, ABusyDragTakesThePress) {
        Press(kStart);
        input.busy = true;
        const ViewportTouchResult busy = Down({kStart.x + 40.0f, kStart.y});

        EXPECT_TRUE(busy.taken);
        EXPECT_FALSE(busy.panning);
        ExpectVec({0.0f, 0.0f}, busy.pan);

        input.busy = false;
        const ViewportTouchResult after = Down({kStart.x + 60.0f, kStart.y});
        EXPECT_FALSE(after.panning);
        SecondFingerAt({kStart.x + 160.0f, kStart.y});
        EXPECT_FALSE(Down({kStart.x + 60.0f, kStart.y}).panning);
        EXPECT_FALSE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, ABusyPressThatStaysStillIsNoTap) {
        Press(kStart);
        input.busy = true;
        Down(kStart);
        input.busy = false;

        EXPECT_FALSE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, APressThatIsBusyOnlyOnTheReleaseFrameIsNoTap) {
        Press(kStart);
        input.busy = true;

        EXPECT_FALSE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, APressOffTheImageIsIgnoredUntilTheFingerIsUp) {
        EXPECT_FALSE(Press(kStart, false).panning);
        input.pressOnImage = true;
        const ViewportTouchResult drag = Down({kStart.x + 50.0f, kStart.y});
        EXPECT_FALSE(drag.panning);
        ExpectVec({0.0f, 0.0f}, drag.pan);
        EXPECT_FALSE(Release().tap);

        Press(kStart);
        EXPECT_TRUE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, APressWhileNotEnabledIsIgnoredEvenWhenEnabledLater) {
        Press(kStart);
        Release();
        input.enabled = false;
        Down(kStart);
        input.enabled = true;
        const ViewportTouchResult drag = Down({kStart.x + 50.0f, kStart.y});

        EXPECT_FALSE(drag.panning);
        EXPECT_FALSE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, DisablingMidGestureDropsItWithNoTap) {
        Press(kStart);
        input.enabled = false;
        Down(kStart);
        input.enabled = true;

        EXPECT_FALSE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, AMouseSampleIsIgnoredAndEndsAGesture) {
        Press(kStart);
        input.finger.touch = false;
        const ViewportTouchResult mouse = camera.Step(input);
        EXPECT_FALSE(mouse.tap);
        EXPECT_FALSE(camera.IsActive());

        input.finger = {.down = false, .touch = false, .x = 0.0f, .y = 0.0f, .seconds = kFrame};
        EXPECT_FALSE(camera.Step(input).tap);
    }

    TEST_F(ViewportTouchCameraTest, ResetDropsThePressWithNoTap) {
        Press(kStart);
        camera.Reset();

        EXPECT_FALSE(camera.IsActive());
        EXPECT_FALSE(Release().tap);
    }

    TEST_F(ViewportTouchCameraTest, NonFiniteInputChangesNothing) {
        Press(kStart);
        Down({kStart.x + 30.0f, kStart.y});

        const ViewportTouchResult nan = Down({std::nanf(""), kStart.y});
        EXPECT_FALSE(nan.pan.x != 0.0f || nan.pan.y != 0.0f);
        EXPECT_TRUE(nan.panning);

        input.fingerCount = 2;
        input.second = {INFINITY, 0.0f};
        const ViewportTouchResult inf = Down({kStart.x + 30.0f, kStart.y});
        EXPECT_NEAR(1.0f, inf.zoomFactor, kTolerance);

        input.fingerCount = 1;
        const ViewportTouchResult next = Down({kStart.x + 34.0f, kStart.y});
        ExpectVec({4.0f, 0.0f}, next.pan);
    }

    TEST_F(ViewportTouchCameraTest, TheZoomOfAPinchKeepsThePointUnderTheMidpointStill) {
        const Rect panel{100.0f, 50.0f, 400.0f, 300.0f};
        constexpr float kBase = 0.5f;
        ViewportCamera viewport;

        Press({200.0f, 150.0f});
        SecondFingerAt({300.0f, 250.0f});
        Down({200.0f, 150.0f});
        SecondFingerAt({400.0f, 350.0f});
        const ViewportTouchResult pinch = Down({200.0f, 150.0f});

        const Vec2 before = viewport.ToTarget(pinch.zoomAt, panel, kBase);
        viewport.ZoomAt(pinch.zoomFactor, pinch.zoomAt, panel, kBase);
        const Vec2 after = viewport.ToTarget(pinch.zoomAt, panel, kBase);

        EXPECT_GT(viewport.zoom, 1.0f);
        ExpectVec(before, after);
    }

}  // namespace BECore::Tests
