#include <BECore/TestAppDocument.h>
#include <Common/Printers.h>
#include <Widgets/Viewport/ViewportToolSession.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr Vec2 kAt{100.0f, 50.0f};
        constexpr Vec2 kTo{140.0f, 60.0f};
        constexpr size_t kLeft = 0;
        constexpr size_t kRight = 1;

        using Phase = AppDocumentPointerPhase;
        using Phases = Vector<AppDocumentPointerPhase>;

        class ViewportToolSessionTest : public ::testing::Test {
        protected:
            ViewportToolSessionTest() {
                input.targetSize = {640.0f, 480.0f};
                input.positionValid = true;
                input.hovered = true;
                input.allowPress = true;
                Move(kAt);
            }

            bool Step() {
                const bool pressed = session.Step(&tool, input);
                for (bool& clicked : input.clicked) {
                    clicked = false;
                }
                return pressed;
            }

            void Move(Vec2 to) {
                input.target = to;
                input.scene = to * 2.0f;
            }

            bool Press(size_t button = kLeft) {
                input.down[button] = true;
                input.clicked[button] = true;
                input.clicks[button] = 1;
                input.active = true;
                return Step();
            }

            void Release(size_t button = kLeft) {
                input.down[button] = false;
                input.active = false;
                Step();
            }

            /// What the tool was told since the last call
            Phases Take() {
                Phases phases = tool.Phases();
                tool.events.clear();
                return phases;
            }

            RecordingDocumentTool tool;
            ViewportToolSession session;
            ViewportToolInput input;
        };

    }  // namespace

    TEST_F(ViewportToolSessionTest, APressADragAndAReleaseComeWithThePlaceAndTheButton) {
        input.ctrl = true;
        EXPECT_TRUE(Press(kRight));
        Move(kTo);
        EXPECT_FALSE(Step());
        Release(kRight);

        ASSERT_EQ(tool.Phases(), (Phases{Phase::Press, Phase::Drag, Phase::Release}));
        const AppDocumentPointerEvent& drag = tool.events[1];
        EXPECT_EQ(drag.button, AppDocumentPointerButton::Right);
        EXPECT_EQ(drag.clicks, 1);
        EXPECT_TRUE(drag.ctrl);
        EXPECT_FALSE(drag.shift);
        EXPECT_EQ(drag.target, kTo);
        EXPECT_EQ(drag.scene, kTo * 2.0f);
        EXPECT_EQ(drag.targetSize, input.targetSize);
    }

    TEST_F(ViewportToolSessionTest, AHeldButtonThatDoesNotMoveSaysNothing) {
        Press();
        Take();
        Step();
        Step();

        EXPECT_TRUE(Take().empty());
    }

    TEST_F(ViewportToolSessionTest, APressNeedsTheImageAndAllowance) {
        input.hovered = false;
        input.down[kLeft] = true;
        input.clicked[kLeft] = true;
        EXPECT_FALSE(Step());

        input.hovered = true;
        input.allowPress = false;
        input.clicked[kLeft] = true;
        EXPECT_FALSE(Step());
        EXPECT_TRUE(Take().empty());

        // The hit area held is the image too, even while the hover is not reported
        input.hovered = false;
        input.allowPress = true;
        input.active = true;
        input.clicked[kLeft] = true;
        EXPECT_TRUE(Step());
    }

    TEST_F(ViewportToolSessionTest, TheDragGoesOnOutsideTheImageAndOneButtonHoldsIt) {
        Press(kLeft);
        Take();
        input.hovered = false;
        input.allowPress = false;
        Move(kTo);
        input.down[kRight] = true;
        input.clicked[kRight] = true;
        EXPECT_FALSE(Step());
        EXPECT_EQ(Take(), (Phases{Phase::Drag}));

        input.down[kRight] = false;
        Release(kLeft);

        EXPECT_EQ(Take(), (Phases{Phase::Release, Phase::Leave}));
    }

    TEST_F(ViewportToolSessionTest, AnInvalidPlaceKeepsTheLastOne) {
        Press();
        input.positionValid = false;
        Move({-1.0f, -1.0f});
        Step();
        Release();

        ASSERT_EQ(tool.Phases(), (Phases{Phase::Press, Phase::Release}));
        EXPECT_EQ(tool.events.back().target, kAt);
    }

    TEST_F(ViewportToolSessionTest, AMouseHoversOnAMoveAndLeavesOnce) {
        Step();
        Step();
        Move(kTo);
        Step();
        EXPECT_EQ(Take(), (Phases{Phase::Hover, Phase::Hover}));

        input.hovered = false;
        Step();
        Step();
        EXPECT_EQ(Take(), (Phases{Phase::Leave}));
    }

    TEST_F(ViewportToolSessionTest, AFingerHasNoHoverAndLeavesAfterTheRelease) {
        input.touch = true;
        input.fingerCount = 1;
        Step();
        EXPECT_TRUE(Take().empty());

        Press();
        input.fingerCount = 0;
        Release();

        EXPECT_EQ(Take(), (Phases{Phase::Press, Phase::Release, Phase::Leave}));

        // The right click a long press is turned into
        EXPECT_FALSE(Press(kRight));
        EXPECT_TRUE(Take().empty());
    }

    TEST_F(ViewportToolSessionTest, AClickAndReleaseInOneFrameIsAWholePress) {
        input.clicked[kLeft] = true;
        input.touch = true;
        EXPECT_TRUE(Step());

        EXPECT_EQ(Take(), (Phases{Phase::Press, Phase::Release, Phase::Leave}));
        EXPECT_FALSE(session.IsDragging());
    }

    TEST_F(ViewportToolSessionTest, AnotherToolOrNoneEndsTheDragWithCancel) {
        Press();
        Take();
        RecordingDocumentTool other;
        input.clicked[kLeft] = false;
        session.Step(&other, input);
        EXPECT_EQ(Take(), (Phases{Phase::Cancel, Phase::Leave}));
        EXPECT_FALSE(session.IsDragging());

        // The new one only hovers: the button of the old press is no press of it
        ASSERT_EQ(other.Phases(), (Phases{Phase::Hover}));
        session.Step(nullptr, input);
        EXPECT_EQ(other.Phases(), (Phases{Phase::Hover, Phase::Leave}));
    }

    TEST_F(ViewportToolSessionTest, CancelEndsThePressAndThePressIsNotTakenUpAgain) {
        Press();
        Take();
        session.Cancel();
        EXPECT_EQ(Take(), (Phases{Phase::Cancel, Phase::Leave}));

        Move(kTo);
        Step();
        Release();

        EXPECT_EQ(Take(), (Phases{Phase::Hover}));
    }

    TEST_F(ViewportToolSessionTest, TwoFingersCancelTheDragAndNothingPressesUntilAllAreUp) {
        input.touch = true;
        input.fingerCount = 1;
        Press();
        Take();

        input.fingerCount = 2;
        Step();
        EXPECT_EQ(Take(), (Phases{Phase::Cancel, Phase::Leave}));

        input.fingerCount = 1;
        input.clicked[kLeft] = true;
        EXPECT_FALSE(Step());
        input.fingerCount = 0;
        input.clicked[kLeft] = true;
        EXPECT_FALSE(Step()) << "the button of the first finger is still down";
        EXPECT_TRUE(Take().empty());

        input.down[kLeft] = false;
        Step();
        EXPECT_TRUE(Press());
    }

}  // namespace BECore::Tests
