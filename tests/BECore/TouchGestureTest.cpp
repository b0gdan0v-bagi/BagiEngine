#include <Common/Printers.h>
#include <Widgets/TouchGesture.h>
#include <cmath>

namespace BECore::Tests {

    namespace {

        constexpr float kFrame = 1.0f / 60.0f;
        constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        constexpr float kOriginX = 100.0f;
        constexpr float kOriginY = 200.0f;
        /// Enough frames of kFrame to pass the long press time with a margin
        constexpr int kHoldFrames = 40;

        TouchSample Touch(float x, float y, float seconds = kFrame) {
            return {.down = true, .touch = true, .x = x, .y = y, .seconds = seconds};
        }

        TouchSample Release() {
            return {.down = false, .touch = true, .x = kOriginX, .y = kOriginY, .seconds = kFrame};
        }

    }  // namespace

    TEST(TouchGestureTest, ATapInsideTheLimitsScrollsAndFiresNothing) {
        TouchGesture gesture;
        EXPECT_EQ(gesture.Update(Touch(kOriginX, kOriginY)).phase, TouchPhase::Pending);
        const TouchStep held = gesture.Update(Touch(kOriginX + 3.0f, kOriginY - 2.0f, 0.1f));
        EXPECT_EQ(held.phase, TouchPhase::Pending);
        EXPECT_FALSE(held.scrollStarted);
        EXPECT_FALSE(held.longPressFired);
        EXPECT_EQ(gesture.Update(Release()).phase, TouchPhase::Idle);
    }

    TEST(TouchGestureTest, ADragStartsAtTheThresholdAndNotJustUnderIt) {
        TouchGesture under;
        under.Update(Touch(kOriginX, kOriginY));
        const TouchStep justUnder = under.Update(Touch(kOriginX + kTouchDragThresholdUnits - 0.01f, kOriginY));
        EXPECT_EQ(justUnder.phase, TouchPhase::Pending);
        EXPECT_FALSE(justUnder.scrollStarted);

        TouchGesture exact;
        exact.Update(Touch(kOriginX, kOriginY));
        const TouchStep atThreshold = exact.Update(Touch(kOriginX, kOriginY + kTouchDragThresholdUnits));
        EXPECT_EQ(atThreshold.phase, TouchPhase::Scrolling);
        EXPECT_TRUE(atThreshold.scrollStarted);
    }

    TEST(TouchGestureTest, TheThresholdIsADistanceAndNotPerAxis) {
        TouchGesture gesture;
        gesture.Update(Touch(kOriginX, kOriginY));
        // Each axis is under the threshold, the distance is over it
        const float each = kTouchDragThresholdUnits * 0.8f;
        const TouchStep diagonal = gesture.Update(Touch(kOriginX + each, kOriginY + each));
        EXPECT_TRUE(diagonal.scrollStarted);
    }

    TEST(TouchGestureTest, TheFirstStepCarriesTheWholeTravelAndTheLaterOnesTheChange) {
        TouchGesture gesture;
        gesture.Update(Touch(kOriginX, kOriginY));
        const TouchStep first = gesture.Update(Touch(kOriginX + 4.0f, kOriginY + 14.0f));
        ASSERT_TRUE(first.scrollStarted);
        EXPECT_FLOAT_EQ(first.dx, 4.0f);
        EXPECT_FLOAT_EQ(first.dy, 14.0f);

        const TouchStep second = gesture.Update(Touch(kOriginX + 5.0f, kOriginY + 20.0f));
        EXPECT_EQ(second.phase, TouchPhase::Scrolling);
        EXPECT_FALSE(second.scrollStarted);
        EXPECT_FLOAT_EQ(second.dx, 1.0f);
        EXPECT_FLOAT_EQ(second.dy, 6.0f);

        const TouchStep still = gesture.Update(Touch(kOriginX + 5.0f, kOriginY + 20.0f));
        EXPECT_FLOAT_EQ(still.dx, 0.0f);
        EXPECT_FLOAT_EQ(still.dy, 0.0f);

        // Back past the origin: the scroll keeps following the finger
        const TouchStep back = gesture.Update(Touch(kOriginX, kOriginY));
        EXPECT_EQ(back.phase, TouchPhase::Scrolling);
        EXPECT_FLOAT_EQ(back.dy, -20.0f);
    }

    TEST(TouchGestureTest, AHoldFiresTheLongPressOnceAndALaterMoveNeverScrolls) {
        TouchGesture gesture;
        gesture.Update(Touch(kOriginX, kOriginY));
        int fired = 0;
        for (int i = 0; i < kHoldFrames; ++i) {
            const TouchStep step = gesture.Update(Touch(kOriginX, kOriginY));
            fired += step.longPressFired ? 1 : 0;
        }
        EXPECT_EQ(fired, 1);
        EXPECT_EQ(gesture.GetPhase(), TouchPhase::LongPressed);

        const TouchStep moved = gesture.Update(Touch(kOriginX + 50.0f, kOriginY + 50.0f));
        EXPECT_EQ(moved.phase, TouchPhase::LongPressed);
        EXPECT_FALSE(moved.scrollStarted);
        EXPECT_FALSE(moved.longPressFired);
        EXPECT_FLOAT_EQ(moved.dx, 0.0f);
    }

    TEST(TouchGestureTest, ALongPressNeedsTheWholeTimeOnTheFramesThatCameBefore) {
        TouchGesture gesture;
        gesture.Update(Touch(kOriginX, kOriginY));
        EXPECT_FALSE(gesture.Update(Touch(kOriginX, kOriginY, kTouchLongPressSeconds - 0.05f)).longPressFired);
        EXPECT_TRUE(gesture.Update(Touch(kOriginX, kOriginY, 0.05f)).longPressFired);
    }

    TEST(TouchGestureTest, AFrameThatReachesBothLimitsIsAScrollWhenTheFingerCrossedTheDistance) {
        TouchGesture scrolled;
        scrolled.Update(Touch(kOriginX, kOriginY));
        const TouchStep both = scrolled.Update(Touch(kOriginX + 30.0f, kOriginY, kTouchLongPressSeconds * 2.0f));
        EXPECT_EQ(both.phase, TouchPhase::Scrolling);
        EXPECT_TRUE(both.scrollStarted);
        EXPECT_FALSE(both.longPressFired);

        TouchGesture held;
        held.Update(Touch(kOriginX, kOriginY));
        const TouchStep longFrame = held.Update(Touch(kOriginX + 1.0f, kOriginY, kTouchLongPressSeconds * 2.0f));
        EXPECT_TRUE(longFrame.longPressFired);
        EXPECT_FALSE(longFrame.scrollStarted);
    }

    TEST(TouchGestureTest, AMouseSampleStaysIdleAndEndsAPress) {
        TouchGesture gesture;
        TouchSample mouse = Touch(kOriginX, kOriginY);
        mouse.touch = false;
        EXPECT_EQ(gesture.Update(mouse).phase, TouchPhase::Idle);
        mouse.x += 50.0f;
        const TouchStep dragged = gesture.Update(mouse);
        EXPECT_EQ(dragged.phase, TouchPhase::Idle);
        EXPECT_FALSE(dragged.scrollStarted);

        gesture.Update(Touch(kOriginX, kOriginY));
        EXPECT_EQ(gesture.Update(mouse).phase, TouchPhase::Idle);
        EXPECT_EQ(gesture.GetPhase(), TouchPhase::Idle);
    }

    TEST(TouchGestureTest, ASampleWithNoUsableNumberChangesNothing) {
        TouchGesture gesture;
        gesture.Update(Touch(kOriginX, kOriginY));
        for (const TouchSample& bad : {Touch(kNaN, kOriginY), Touch(kOriginX, kInfinity), Touch(kOriginX + 50.0f, kOriginY, kNaN), Touch(kOriginX + 50.0f, kOriginY, -kFrame)}) {
            const TouchStep step = gesture.Update(bad);
            EXPECT_EQ(step.phase, TouchPhase::Pending);
            EXPECT_FALSE(step.scrollStarted);
            EXPECT_FALSE(step.longPressFired);
        }
        // The press is still the one that began at the origin, with no time added by the bad frames
        const TouchStep next = gesture.Update(Touch(kOriginX + 12.0f, kOriginY));
        EXPECT_TRUE(next.scrollStarted);
        EXPECT_FLOAT_EQ(next.dx, 12.0f);

        TouchGesture fresh;
        const TouchStep ignored = fresh.Update(Touch(kNaN, kNaN));
        EXPECT_EQ(ignored.phase, TouchPhase::Idle);
        EXPECT_EQ(fresh.GetPhase(), TouchPhase::Idle);
    }

    TEST(TouchGestureTest, AResetInTheMiddleOfAPressStartsOverOnTheNextSample) {
        TouchGesture gesture;
        gesture.Update(Touch(kOriginX, kOriginY));
        gesture.Update(Touch(kOriginX + 30.0f, kOriginY));
        ASSERT_EQ(gesture.GetPhase(), TouchPhase::Scrolling);
        gesture.Reset();
        EXPECT_EQ(gesture.GetPhase(), TouchPhase::Idle);
        // The finger is still down: it is a new press, from where it is now
        EXPECT_EQ(gesture.Update(Touch(kOriginX + 31.0f, kOriginY)).phase, TouchPhase::Pending);
        EXPECT_FALSE(gesture.Update(Touch(kOriginX + 33.0f, kOriginY)).scrollStarted);
    }

    TEST(TouchGestureTest, TwoGesturesInARowDoNotShareTheirState) {
        TouchGesture gesture;
        gesture.Update(Touch(kOriginX, kOriginY));
        for (int i = 0; i < kHoldFrames; ++i) {
            gesture.Update(Touch(kOriginX, kOriginY));
        }
        ASSERT_EQ(gesture.GetPhase(), TouchPhase::LongPressed);
        gesture.Update(Release());

        EXPECT_EQ(gesture.Update(Touch(kOriginX, kOriginY)).phase, TouchPhase::Pending);
        const TouchStep dragged = gesture.Update(Touch(kOriginX, kOriginY + 25.0f));
        EXPECT_TRUE(dragged.scrollStarted);
        EXPECT_FALSE(dragged.longPressFired);
        gesture.Update(Release());

        gesture.Update(Touch(kOriginX, kOriginY));
        EXPECT_EQ(gesture.Update(Touch(kOriginX, kOriginY + 1.0f)).phase, TouchPhase::Pending);
    }

}  // namespace BECore::Tests
