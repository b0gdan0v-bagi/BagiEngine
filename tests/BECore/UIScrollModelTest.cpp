#include <BECore/UI/UIScrollModel.h>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr float kMax = 1000.0f;
        constexpr float kView = 300.0f;
        constexpr float kFrame = 1.0f / 60.0f;
        constexpr int kStepLimit = 2000;  // far past the end of every motion
        /// What the end of a motion may differ by between frame rates: where a fling is called at rest depends on the step that sees it slow enough
        constexpr float kRateTolerance = 2.0f;
        constexpr Array<float, 4> kPoints = {0.0f, 250.0f, 500.0f, 750.0f};

        UIScrollModel MakeModel(float offset = 0.0f) {
            UIScrollModel model;
            model.SetExtents(kMax, kView);
            model.Jump(offset);
            return model;
        }

        /// A finger that moves the offset at @p speed for @p frames frames of @p frame seconds and stays on
        void Swipe(UIScrollModel& model, float speed, int frames = 12, float frame = kFrame) {
            model.BeginDrag();
            for (int i = 0; i < frames; ++i) {
                model.Drag(speed * frame);
                model.Advance(frame);
            }
        }

        /// Advances until the model rests; the lowest and the highest offset seen on the way
        Pair<float, float> RunToRest(UIScrollModel& model, float frame = kFrame) {
            float low = model.GetOffset();
            float high = low;
            for (int i = 0; i < kStepLimit && model.Advance(frame); ++i) {
                low = std::min(low, model.GetOffset());
                high = std::max(high, model.GetOffset());
            }
            EXPECT_FALSE(model.IsMoving());
            return {std::min(low, model.GetOffset()), std::max(high, model.GetOffset())};
        }

        Span<const float> Points() {
            return {kPoints.data(), kPoints.size()};
        }

    }  // namespace

    TEST(UIScrollModelTest, ADragFollowsInsideTheRange) {
        UIScrollModel model = MakeModel();
        model.Drag(100.0f);
        EXPECT_EQ(model.GetOffset(), 0.0f) << "no drag was begun";

        model.BeginDrag();
        model.Drag(100.0f);
        model.Drag(-30.0f);

        EXPECT_FLOAT_EQ(model.GetOffset(), 70.0f);
        EXPECT_TRUE(model.IsDragging());
        EXPECT_FALSE(model.IsMoving());
    }

    TEST(UIScrollModelTest, ADragPastAnEndFollowsLessAndLess) {
        UIScrollModel model = MakeModel(kMax);
        model.BeginDrag();

        model.Drag(100.0f);
        const float first = model.GetOffset() - kMax;
        model.Drag(100.0f);
        const float second = model.GetOffset() - kMax - first;
        model.Drag(1.0e6f);

        EXPECT_GT(first, 0.0f);
        EXPECT_LT(first, 100.0f);
        EXPECT_GT(second, 0.0f);
        EXPECT_LT(second, first);
        EXPECT_LT(model.GetOffset(), kMax + kView);
        model.Drag(-1.0e6f - 200.0f);
        EXPECT_NEAR(model.GetOffset(), kMax, 0.1f) << "the way back is the way out";
    }

    TEST(UIScrollModelTest, AFingerHeldStillReleasesWithNoFling) {
        UIScrollModel model = MakeModel(100.0f);
        Swipe(model, 900.0f);
        for (int i = 0; i < 12; ++i) {
            model.Advance(kFrame);
        }
        const float held = model.GetOffset();

        model.EndDrag({});

        EXPECT_FALSE(model.IsMoving());
        EXPECT_FLOAT_EQ(model.GetOffset(), held);
    }

    TEST(UIScrollModelTest, AFlingGoesOnAndSlowsDown) {
        UIScrollModel model = MakeModel(100.0f);
        Swipe(model, 900.0f);
        const float released = model.GetOffset();
        model.EndDrag({});
        ASSERT_TRUE(model.IsCoasting());
        EXPECT_NEAR(model.GetVelocity(), 900.0f, 1.0f);

        model.Advance(kFrame);
        const float firstStep = model.GetOffset() - released;
        const float before = model.GetOffset();
        model.Advance(kFrame);

        EXPECT_GT(firstStep, 0.0f);
        EXPECT_LT(model.GetOffset() - before, firstStep);
        RunToRest(model);
        EXPECT_NEAR(model.GetOffset(), released + 900.0f / UIScrollModel::kFlingDecay, UIScrollModel::kStopVelocity / UIScrollModel::kFlingDecay + 1.0f);
    }

    TEST(UIScrollModelTest, AReleasePastAnEndSpringsBackToIt) {
        for (const float speed : {0.0f, 2000.0f, -300.0f}) {
            UIScrollModel model = MakeModel(kMax);
            model.BeginDrag();
            model.Drag(200.0f);
            // The last part of the drag moves out or back at `speed`
            for (int i = 0; i < 6; ++i) {
                model.Drag(speed * kFrame);
                model.Advance(kFrame);
            }
            model.EndDrag(Points());
            const float released = model.GetOffset();
            ASSERT_GT(released, kMax);

            const auto [low, high] = RunToRest(model);

            EXPECT_EQ(model.GetOffset(), kMax) << speed;
            EXPECT_GE(low, kMax) << "the spring does not carry it into the content, speed " << speed;
        }
    }

    TEST(UIScrollModelTest, AFlingBouncesAtAnEnd) {
        UIScrollModel model = MakeModel(100.0f);
        Swipe(model, -3000.0f, 2);
        model.EndDrag({});

        const auto [low, high] = RunToRest(model);

        EXPECT_LT(low, -20.0f);
        EXPECT_EQ(model.GetOffset(), 0.0f);
    }

    TEST(UIScrollModelTest, AnOffsetLeftOutsideTheRangeAtRestIsCutByTheNextAdvance) {
        UIScrollModel model = MakeModel(800.0f);
        model.SetExtents(200.0f, kView);
        EXPECT_FLOAT_EQ(model.GetOffset(), 800.0f) << "the range alone moves nothing";

        EXPECT_FALSE(model.Advance(0.0f));

        EXPECT_FLOAT_EQ(model.GetOffset(), 200.0f);
    }

    TEST(UIScrollModelTest, TheWheelGlidesToATargetThatFurtherNotchesMoveOn) {
        UIScrollModel model = MakeModel();
        model.Wheel(1.0f, {});
        EXPECT_EQ(model.GetOffset(), 0.0f) << "it does not jump";
        EXPECT_FALSE(model.IsCoasting());
        model.Advance(kFrame);
        EXPECT_GT(model.GetOffset(), 0.0f);
        EXPECT_LT(model.GetOffset(), UIScrollModel::kWheelStep);

        model.Wheel(1.0f, {});
        RunToRest(model);
        EXPECT_FLOAT_EQ(model.GetOffset(), 2.0f * UIScrollModel::kWheelStep);

        model.Wheel(-100.0f, {});
        RunToRest(model);
        EXPECT_EQ(model.GetOffset(), 0.0f);
    }

    TEST(UIScrollModelTest, CanWheelSaysWhetherThereIsFurtherToGo) {
        UIScrollModel model = MakeModel();
        EXPECT_TRUE(model.CanWheel(1.0f));
        EXPECT_FALSE(model.CanWheel(-1.0f));
        model.Wheel(100.0f, {});
        EXPECT_FALSE(model.CanWheel(1.0f)) << "the target of the glide counts, not where it is now";
        EXPECT_TRUE(model.CanWheel(-1.0f));

        model.SetExtents(0.0f, kView);
        model.Jump(0.0f);
        EXPECT_FALSE(model.CanWheel(1.0f));
        EXPECT_FALSE(model.CanWheel(-1.0f));
    }

    TEST(UIScrollModelTest, AnimateToGlidesAndStopHaltsWhereItIs) {
        UIScrollModel model = MakeModel();
        model.AnimateTo(5000.0f);
        model.Advance(kFrame);
        const float onTheWay = model.GetOffset();
        ASSERT_TRUE(model.IsMoving());

        model.Stop();
        EXPECT_FALSE(model.Advance(kFrame));
        EXPECT_FLOAT_EQ(model.GetOffset(), onTheWay);

        model.AnimateTo(5000.0f);
        RunToRest(model);
        EXPECT_EQ(model.GetOffset(), kMax);
    }

    TEST(UIScrollModelTest, AReleaseGoesToThePointNearestToWhereTheFlingWouldEnd) {
        struct Case {
            float from;
            float speed;
            float rest;
        };
        for (const Case& test : {Case{100.0f, 0.0f, 0.0f}, Case{200.0f, 0.0f, 250.0f}, Case{100.0f, 900.0f, 500.0f}, Case{600.0f, -900.0f, 500.0f - 250.0f}, Case{900.0f, 0.0f, kMax}}) {
            UIScrollModel model = MakeModel(test.from);
            if (test.speed != 0.0f) {
                Swipe(model, test.speed, 6);
            } else {
                model.BeginDrag();
            }
            model.EndDrag(Points());

            RunToRest(model);

            EXPECT_EQ(model.GetOffset(), test.rest) << test.from << " at " << test.speed;
        }
    }

    TEST(UIScrollModelTest, AWheelNotchStepsOnePoint) {
        UIScrollModel model = MakeModel();
        model.Wheel(1.0f, Points());
        model.Wheel(1.0f, Points());
        RunToRest(model);
        EXPECT_EQ(model.GetOffset(), 500.0f);

        // Parts of a notch add up to one, and a turn back starts anew
        for (int i = 0; i < 9; ++i) {
            model.Wheel(-0.1f, Points());
        }
        EXPECT_FALSE(model.IsMoving());
        model.Wheel(-0.1f, Points());
        RunToRest(model);
        EXPECT_EQ(model.GetOffset(), 250.0f);

        model.Wheel(1.0e9f, Points());
        RunToRest(model);
        EXPECT_EQ(model.GetOffset(), kMax) << "the end is a point";
    }

    TEST(UIScrollModelTest, AMotionEndsWhereItEndsWhateverTheFrameRate) {
        const auto endOf = [](float frame) {
            Vector<float> ends;
            const int swipeFrames = static_cast<int>(std::lround(0.2f / frame));

            UIScrollModel fling = MakeModel(100.0f);
            Swipe(fling, 900.0f, swipeFrames, frame);
            fling.EndDrag({});
            RunToRest(fling, frame);
            ends.push_back(fling.GetOffset());

            UIScrollModel bounce = MakeModel(600.0f);
            Swipe(bounce, 3000.0f, static_cast<int>(std::lround(0.1f / frame)), frame);
            bounce.EndDrag({});
            const auto [low, high] = RunToRest(bounce, frame);
            ends.push_back(bounce.GetOffset());

            UIScrollModel peak = MakeModel(600.0f);
            Swipe(peak, 3000.0f, static_cast<int>(std::lround(0.1f / frame)), frame);
            peak.EndDrag({});
            // The same moment of the bounce, whatever the number of steps to it
            for (int i = 0; i < static_cast<int>(std::lround(0.2f / frame)); ++i) {
                peak.Advance(frame);
            }
            ends.push_back(peak.GetOffset());

            UIScrollModel wheel = MakeModel();
            wheel.Wheel(3.0f, {});
            for (int i = 0; i < static_cast<int>(std::lround(0.1f / frame)); ++i) {
                wheel.Advance(frame);
            }
            ends.push_back(wheel.GetOffset());
            return ends;
        };
        const Vector<float> slow = endOf(1.0f / 30.0f);
        const Vector<float> fast = endOf(1.0f / 120.0f);

        ASSERT_EQ(slow.size(), fast.size());
        for (size_t i = 0; i < slow.size(); ++i) {
            EXPECT_NEAR(slow[i], fast[i], kRateTolerance) << i;
        }
    }

    TEST(UIScrollModelTest, HostileNumbersStayFinite) {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float infinity = std::numeric_limits<float>::infinity();
        const float huge = std::numeric_limits<float>::max();

        const auto isFinite = [](const UIScrollModel& model) { return std::isfinite(model.GetOffset()) && std::isfinite(model.GetVelocity()) && std::isfinite(model.GetMaxOffset()); };
        for (const float value : {nan, infinity, -infinity, huge, -huge, 0.0f}) {
            UIScrollModel model;
            model.SetExtents(value, value);
            model.Jump(value);
            model.AnimateTo(value);
            model.Advance(value);
            model.BeginDrag();
            model.Drag(value);
            model.Advance(value);
            model.Drag(value);
            model.Advance(1.0e-6f);
            model.EndDrag({&value, 1});
            model.Advance(value);
            model.Wheel(value, {});
            model.Wheel(value, {&value, 1});
            model.Advance(huge);
            EXPECT_TRUE(isFinite(model)) << value;
        }

        UIScrollModel model = MakeModel(100.0f);
        Swipe(model, 3000.0f);
        model.EndDrag({});
        model.Advance(huge);
        EXPECT_TRUE(isFinite(model));
        EXPECT_GE(model.GetOffset(), 0.0f);
        EXPECT_LE(model.GetOffset(), kMax);
    }

}  // namespace BECore::Tests
