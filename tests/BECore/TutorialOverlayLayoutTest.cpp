// Where the parts of the screen over a tutorial step go (Tutorial/TutorialOverlayLayout.h): the dimmed rects, the frame around the target,
// the plate beside it and the arrow between them, as pure geometry in output pixels.

#include <BECore/Tutorial/TutorialOverlayLayout.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kPadding = 8.0f;
        constexpr float kGap = 24.0f;
        constexpr float kArrow = 20.0f;
        constexpr float kNear = 0.01f;

        constexpr Rect kLandscape{0.0f, 0.0f, 1280.0f, 720.0f};
        constexpr Rect kPortrait{0.0f, 0.0f, 720.0f, 1280.0f};
        constexpr Vec2 kPlate{400.0f, 160.0f};

        /// A step that points at @p target on @p output, dimmed, with the whole output safe
        TutorialOverlayLayoutInput Pointing(const Rect& output, const Rect& target, const Vec2& plate = kPlate) {
            return {.output = output, .safe = output, .target = target, .targetWritten = true, .dim = true, .plateSize = plate, .framePadding = kPadding, .gap = kGap, .arrowSize = kArrow};
        }

        float RightOf(const Rect& rect) {
            return rect.x + rect.w;
        }

        float BottomOf(const Rect& rect) {
            return rect.y + rect.h;
        }

        float AreaOf(const Rect& rect) {
            return rect.w * rect.h;
        }

        bool Overlap(const Rect& a, const Rect& b) {
            return a.x < RightOf(b) - kNear && b.x < RightOf(a) - kNear && a.y < BottomOf(b) - kNear && b.y < BottomOf(a) - kNear;
        }

        void ExpectRect(const Rect& actual, const Rect& expected) {
            EXPECT_NEAR(actual.x, expected.x, kNear);
            EXPECT_NEAR(actual.y, expected.y, kNear);
            EXPECT_NEAR(actual.w, expected.w, kNear);
            EXPECT_NEAR(actual.h, expected.h, kNear);
        }

        void ExpectInside(const Rect& inner, const Rect& outer) {
            EXPECT_GE(inner.x, outer.x - kNear);
            EXPECT_GE(inner.y, outer.y - kNear);
            EXPECT_LE(RightOf(inner), RightOf(outer) + kNear);
            EXPECT_LE(BottomOf(inner), BottomOf(outer) + kNear);
        }

        /// The dimmed rects and the frame are the output, each part once
        void ExpectDimCoversTheRest(const TutorialOverlayLayout& layout, const Rect& output) {
            ASSERT_TRUE(layout.frame.has_value());
            float area = AreaOf(*layout.frame);
            for (size_t first = 0; first < layout.dim.size(); ++first) {
                SCOPED_TRACE(first);
                const Rect& dim = layout.dim[first];
                EXPECT_GT(dim.w, 0.0f);
                EXPECT_GT(dim.h, 0.0f);
                ExpectInside(dim, output);
                EXPECT_FALSE(Overlap(dim, *layout.frame));
                for (size_t second = first + 1; second < layout.dim.size(); ++second) {
                    EXPECT_FALSE(Overlap(dim, layout.dim[second])) << second;
                }
                area += AreaOf(dim);
            }
            EXPECT_NEAR(area, AreaOf(output), 1.0f);
        }

        void ExpectSameLayout(const TutorialOverlayLayout& actual, const TutorialOverlayLayout& expected) {
            ExpectRect(actual.plate, expected.plate);
            EXPECT_EQ(actual.dim.size(), expected.dim.size());
            ASSERT_EQ(actual.frame.has_value(), expected.frame.has_value());
            if (expected.frame.has_value()) {
                ExpectRect(*actual.frame, *expected.frame);
            }
            ASSERT_EQ(actual.arrow.has_value(), expected.arrow.has_value());
            if (expected.arrow.has_value()) {
                for (size_t corner = 0; corner < expected.arrow->size(); ++corner) {
                    EXPECT_NEAR((*actual.arrow)[corner].x, (*expected.arrow)[corner].x, kNear) << corner;
                    EXPECT_NEAR((*actual.arrow)[corner].y, (*expected.arrow)[corner].y, kNear) << corner;
                }
            }
        }

        /// The layout with @p keepClear is the one without it
        void ExpectNotInTheWay(TutorialOverlayLayoutInput input, const Rect& keepClear) {
            input.keepClear.reset();
            const TutorialOverlayLayout without = LayOutTutorialOverlay(input);
            input.keepClear = keepClear;
            ExpectSameLayout(LayOutTutorialOverlay(input), without);
        }

        /// The arrow's tip lies on an edge of the frame, its base is @p length from it and no corner is inside the frame or the plate
        void ExpectArrowToTheFrame(const TutorialOverlayLayout& layout, float length = kArrow) {
            ASSERT_TRUE(layout.frame.has_value());
            ASSERT_TRUE(layout.arrow.has_value());
            const Rect& frame = *layout.frame;
            const Vec2 tip = (*layout.arrow)[2];
            const Vec2 base = ((*layout.arrow)[0] + (*layout.arrow)[1]) * 0.5f;
            const bool onHorizontal = (std::abs(tip.y - frame.y) < kNear || std::abs(tip.y - BottomOf(frame)) < kNear) && tip.x >= frame.x - kNear && tip.x <= RightOf(frame) + kNear;
            const bool onVertical = (std::abs(tip.x - frame.x) < kNear || std::abs(tip.x - RightOf(frame)) < kNear) && tip.y >= frame.y - kNear && tip.y <= BottomOf(frame) + kNear;
            EXPECT_TRUE(onHorizontal || onVertical);
            EXPECT_NEAR(std::abs(base.x - tip.x) + std::abs(base.y - tip.y), length, kNear);
            for (const Vec2& corner : *layout.arrow) {
                EXPECT_FALSE(corner.x > frame.x + kNear && corner.x < RightOf(frame) - kNear && corner.y > frame.y + kNear && corner.y < BottomOf(frame) - kNear) << "a corner inside the frame";
                EXPECT_FALSE(corner.x > layout.plate.x + kNear && corner.x < RightOf(layout.plate) - kNear && corner.y > layout.plate.y + kNear && corner.y < BottomOf(layout.plate) - kNear)
                    << "a corner inside the plate";
            }
        }

    }  // namespace

    TEST(TutorialOverlayLayoutTest, ATargetInTheMiddleHasThePlateBelowAndTheArrowBetween) {
        const TutorialOverlayLayout layout = LayOutTutorialOverlay(Pointing(kLandscape, {600.0f, 300.0f, 80.0f, 40.0f}));

        ASSERT_TRUE(layout.frame.has_value());
        ExpectRect(*layout.frame, {592.0f, 292.0f, 96.0f, 56.0f});
        EXPECT_EQ(layout.dim.size(), TutorialOverlayLayout::kMaxDimRects);
        ExpectDimCoversTheRest(layout, kLandscape);
        // Centred under the frame, the gap away
        ExpectRect(layout.plate, {440.0f, 372.0f, 400.0f, 160.0f});
        ExpectArrowToTheFrame(layout);
        EXPECT_NEAR((*layout.arrow)[2].x, 640.0f, kNear);
        EXPECT_NEAR((*layout.arrow)[2].y, 348.0f, kNear);
    }

    TEST(TutorialOverlayLayoutTest, ATargetInEachCornerKeepsThePlateOnScreenAndClearOfIt) {
        for (const Rect& output : {kLandscape, kPortrait}) {
            const Array<Rect, 4> corners{Rect{0.0f, 0.0f, 60.0f, 60.0f}, Rect{output.w - 60.0f, 0.0f, 60.0f, 60.0f}, Rect{0.0f, output.h - 60.0f, 60.0f, 60.0f},
                                         Rect{output.w - 60.0f, output.h - 60.0f, 60.0f, 60.0f}};
            for (const Rect& target : corners) {
                SCOPED_TRACE(Format("output {}x{}, target at {} {}", output.w, output.h, target.x, target.y));
                const TutorialOverlayLayout layout = LayOutTutorialOverlay(Pointing(output, target));

                ASSERT_TRUE(layout.frame.has_value());
                // The padding past the output is cut off, so two of the four dimmed rects have no area
                EXPECT_EQ(layout.dim.size(), 2u);
                ExpectDimCoversTheRest(layout, output);
                ExpectInside(layout.plate, output);
                EXPECT_FALSE(Overlap(layout.plate, *layout.frame));
                EXPECT_FLOAT_EQ(layout.plate.w, kPlate.x);
                EXPECT_FLOAT_EQ(layout.plate.h, kPlate.y);
                // Below a target at the top, above one at the bottom
                EXPECT_EQ(layout.plate.y > target.y, target.y == 0.0f);
                ExpectArrowToTheFrame(layout);
            }
        }
    }

    TEST(TutorialOverlayLayoutTest, TheSidesAreTriedBelowAboveRightLeft) {
        // Too tall for a plate under or over it
        const TutorialOverlayLayout right = LayOutTutorialOverlay(Pointing(kLandscape, {100.0f, 100.0f, 80.0f, 520.0f}));
        ASSERT_TRUE(right.frame.has_value());
        EXPECT_NEAR(right.plate.x, RightOf(*right.frame) + kGap, kNear);
        EXPECT_NEAR(right.plate.y, 360.0f - kPlate.y * 0.5f, kNear);
        ExpectArrowToTheFrame(right);

        const TutorialOverlayLayout left = LayOutTutorialOverlay(Pointing(kLandscape, {1100.0f, 100.0f, 80.0f, 520.0f}));
        ASSERT_TRUE(left.frame.has_value());
        EXPECT_NEAR(RightOf(left.plate), left.frame->x - kGap, kNear);
        ExpectArrowToTheFrame(left);

        // Both above and below have room: below wins
        const TutorialOverlayLayout below = LayOutTutorialOverlay(Pointing(kPortrait, {300.0f, 600.0f, 80.0f, 40.0f}));
        EXPECT_GT(below.plate.y, 640.0f);
    }

    TEST(TutorialOverlayLayoutTest, TheSideOfTheStepIsTriedFirstAndTheOthersFollow) {
        TutorialOverlayLayoutInput input = Pointing(kPortrait, {300.0f, 600.0f, 80.0f, 40.0f});
        input.plateSide = TutorialPlateSide::Above;
        const TutorialOverlayLayout above = LayOutTutorialOverlay(input);
        ASSERT_TRUE(above.frame.has_value());
        EXPECT_NEAR(BottomOf(above.plate), above.frame->y - kGap, kNear);
        ExpectArrowToTheFrame(above);

        // No room above a target at the top
        input.target = Rect{300.0f, 20.0f, 80.0f, 40.0f};
        const TutorialOverlayLayout below = LayOutTutorialOverlay(input);
        ASSERT_TRUE(below.frame.has_value());
        EXPECT_NEAR(below.plate.y, BottomOf(*below.frame) + kGap, kNear);

        // Below and above have room too
        TutorialOverlayLayoutInput wide = Pointing(kLandscape, {900.0f, 340.0f, 80.0f, 40.0f});
        wide.plateSide = TutorialPlateSide::Left;
        const TutorialOverlayLayout left = LayOutTutorialOverlay(wide);
        ASSERT_TRUE(left.frame.has_value());
        EXPECT_NEAR(RightOf(left.plate), left.frame->x - kGap, kNear);
        ExpectArrowToTheFrame(left);
    }

    TEST(TutorialOverlayLayoutTest, WithNoSideThatFitsThePlateGoesToTheFarthestEdge) {
        // Left of the middle of a landscape output, so the right edge is the farthest
        const TutorialOverlayLayout layout = LayOutTutorialOverlay(Pointing(kLandscape, {100.0f, 100.0f, 700.0f, 520.0f}, {500.0f, 200.0f}));

        ExpectRect(layout.plate, {780.0f, 260.0f, 500.0f, 200.0f});
        EXPECT_FALSE(layout.arrow.has_value());
        ExpectDimCoversTheRest(layout, kLandscape);

        const TutorialOverlayLayout upper = LayOutTutorialOverlay(Pointing(kPortrait, {20.0f, 130.0f, 680.0f, 1000.0f}, {600.0f, 400.0f}));
        ExpectRect(upper.plate, {60.0f, 880.0f, 600.0f, 400.0f});
    }

    TEST(TutorialOverlayLayoutTest, ATargetAsBigAsTheOutputLeavesNothingToDim) {
        const TutorialOverlayLayout layout = LayOutTutorialOverlay(Pointing(kLandscape, kLandscape));

        ASSERT_TRUE(layout.frame.has_value());
        ExpectRect(*layout.frame, kLandscape);
        EXPECT_TRUE(layout.dim.empty());
        EXPECT_FALSE(layout.arrow.has_value());
        ExpectInside(layout.plate, kLandscape);
        EXPECT_FLOAT_EQ(layout.plate.w, kPlate.x);
    }

    TEST(TutorialOverlayLayoutTest, ATargetPartlyOffTheOutputCountsAsFarAsItIsOnIt) {
        const TutorialOverlayLayout layout = LayOutTutorialOverlay(Pointing(kLandscape, {-100.0f, 300.0f, 140.0f, 60.0f}));

        ASSERT_TRUE(layout.frame.has_value());
        ExpectRect(*layout.frame, {0.0f, 292.0f, 48.0f, 76.0f});
        ExpectDimCoversTheRest(layout, kLandscape);
        ExpectInside(layout.plate, kLandscape);
        ExpectArrowToTheFrame(layout);
    }

    TEST(TutorialOverlayLayoutTest, AMissingTargetOrOneOffTheOutputClearsTheScreenAndPutsThePlateAtTheBottom) {
        TutorialOverlayLayoutInput missing = Pointing(kLandscape, {});
        missing.target.reset();
        // Beside the output, though its padding would reach in, and one with no width on it
        const TutorialOverlayLayoutInput beside = Pointing(kLandscape, {-50.0f, 300.0f, 49.0f, 60.0f});
        const TutorialOverlayLayoutInput touching = Pointing(kLandscape, {1280.0f, 300.0f, 40.0f, 60.0f});
        for (const TutorialOverlayLayoutInput& input : {missing, beside, touching}) {
            const TutorialOverlayLayout layout = LayOutTutorialOverlay(input);
            EXPECT_TRUE(layout.dim.empty());
            EXPECT_FALSE(layout.frame.has_value());
            EXPECT_FALSE(layout.arrow.has_value());
            ExpectRect(layout.plate, {440.0f, 560.0f, 400.0f, 160.0f});
        }
    }

    TEST(TutorialOverlayLayoutTest, AStepWithNoTargetDimsTheWholeOutputOnlyWhenItDims) {
        TutorialOverlayLayoutInput input = Pointing(kPortrait, {});
        input.target.reset();
        input.targetWritten = false;

        const TutorialOverlayLayout dimmed = LayOutTutorialOverlay(input);
        ASSERT_EQ(dimmed.dim.size(), 1u);
        ExpectRect(dimmed.dim[0], kPortrait);
        EXPECT_FALSE(dimmed.frame.has_value());
        ExpectRect(dimmed.plate, {160.0f, 1120.0f, 400.0f, 160.0f});

        input.dim = false;
        EXPECT_TRUE(LayOutTutorialOverlay(input).dim.empty());

        // A target is framed and pointed at whether the step dims or not
        TutorialOverlayLayoutInput bright = Pointing(kPortrait, {300.0f, 600.0f, 80.0f, 40.0f});
        bright.dim = false;
        const TutorialOverlayLayout pointed = LayOutTutorialOverlay(bright);
        EXPECT_TRUE(pointed.dim.empty());
        EXPECT_TRUE(pointed.frame.has_value());
        EXPECT_TRUE(pointed.arrow.has_value());
    }

    TEST(TutorialOverlayLayoutTest, ThePlateStaysInTheSafeRect) {
        constexpr Rect kSafe{40.0f, 60.0f, 640.0f, 1140.0f};
        // The target is in the strip over the safe rect
        TutorialOverlayLayoutInput input = Pointing(kPortrait, {10.0f, 0.0f, 40.0f, 30.0f});
        input.safe = kSafe;
        const TutorialOverlayLayout top = LayOutTutorialOverlay(input);
        ExpectInside(top.plate, kSafe);
        ASSERT_TRUE(top.frame.has_value());
        ExpectDimCoversTheRest(top, kPortrait);

        input.target.reset();
        input.targetWritten = false;
        ExpectRect(LayOutTutorialOverlay(input).plate, {160.0f, 1040.0f, 400.0f, 160.0f});
    }

    TEST(TutorialOverlayLayoutTest, AnOutputSmallerThanThePlateCutsThePlateToTheSafeRect) {
        constexpr Rect kTiny{0.0f, 0.0f, 300.0f, 120.0f};
        const TutorialOverlayLayout layout = LayOutTutorialOverlay(Pointing(kTiny, {100.0f, 40.0f, 40.0f, 30.0f}));

        ExpectRect(layout.plate, kTiny);
        EXPECT_FALSE(layout.arrow.has_value());
        ExpectDimCoversTheRest(layout, kTiny);
    }

    TEST(TutorialOverlayLayoutTest, TheArrowNeedsAGapAsLongAsItself) {
        TutorialOverlayLayoutInput input = Pointing(kLandscape, {600.0f, 300.0f, 80.0f, 40.0f});
        input.gap = kArrow;
        EXPECT_TRUE(LayOutTutorialOverlay(input).arrow.has_value());

        input.gap = kArrow - 1.0f;
        EXPECT_FALSE(LayOutTutorialOverlay(input).arrow.has_value());

        input.gap = kGap;
        input.arrowSize = 0.0f;
        EXPECT_FALSE(LayOutTutorialOverlay(input).arrow.has_value());
    }

    TEST(TutorialOverlayLayoutTest, ThePlateAboveGoesPastARectToKeepClearThatHoldsTheTarget) {
        constexpr Rect kBlock{40.0f, 900.0f, 640.0f, 340.0f};
        TutorialOverlayLayoutInput input = Pointing(kPortrait, {300.0f, 1140.0f, 80.0f, 60.0f});
        input.plateSide = TutorialPlateSide::Above;
        input.keepClear = kBlock;
        const TutorialOverlayLayout layout = LayOutTutorialOverlay(input);

        ASSERT_TRUE(layout.frame.has_value());
        ExpectRect(layout.plate, {140.0f, kBlock.y - kGap - kPlate.y, kPlate.x, kPlate.y});
        EXPECT_FALSE(Overlap(layout.plate, kBlock));
        ExpectArrowToTheFrame(layout, kArrow + layout.frame->y - kBlock.y);

        input.gap = kArrow - 1.0f;
        EXPECT_FALSE(LayOutTutorialOverlay(input).arrow.has_value());
    }

    TEST(TutorialOverlayLayoutTest, ThePlateBelowGoesPastARectToKeepClearThatHoldsTheTarget) {
        constexpr Rect kBlock{40.0f, 100.0f, 640.0f, 400.0f};
        TutorialOverlayLayoutInput input = Pointing(kPortrait, {300.0f, 120.0f, 80.0f, 60.0f});
        input.keepClear = kBlock;
        const TutorialOverlayLayout layout = LayOutTutorialOverlay(input);

        ASSERT_TRUE(layout.frame.has_value());
        ExpectRect(layout.plate, {140.0f, BottomOf(kBlock) + kGap, kPlate.x, kPlate.y});
        ExpectArrowToTheFrame(layout, kArrow + BottomOf(kBlock) - BottomOf(*layout.frame));
    }

    TEST(TutorialOverlayLayoutTest, APlateBesideTheTargetGoesPastARectToKeepClearAlongX) {
        TutorialOverlayLayoutInput right = Pointing(kLandscape, {200.0f, 340.0f, 80.0f, 40.0f});
        right.plateSide = TutorialPlateSide::Right;
        right.keepClear = Rect{150.0f, 100.0f, 250.0f, 500.0f};
        const TutorialOverlayLayout onRight = LayOutTutorialOverlay(right);
        ASSERT_TRUE(onRight.frame.has_value());
        ExpectRect(onRight.plate, {RightOf(*right.keepClear) + kGap, 280.0f, kPlate.x, kPlate.y});
        ExpectArrowToTheFrame(onRight, kArrow + RightOf(*right.keepClear) - RightOf(*onRight.frame));

        TutorialOverlayLayoutInput left = Pointing(kLandscape, {1000.0f, 340.0f, 80.0f, 40.0f});
        left.plateSide = TutorialPlateSide::Left;
        left.keepClear = Rect{900.0f, 100.0f, 250.0f, 500.0f};
        const TutorialOverlayLayout onLeft = LayOutTutorialOverlay(left);
        ASSERT_TRUE(onLeft.frame.has_value());
        ExpectRect(onLeft.plate, {left.keepClear->x - kGap - kPlate.x, 280.0f, kPlate.x, kPlate.y});
        ExpectArrowToTheFrame(onLeft, kArrow + onLeft.frame->x - left.keepClear->x);
    }

    TEST(TutorialOverlayLayoutTest, ARectToKeepClearThatIsNotInTheWayChangesNothing) {
        const TutorialOverlayLayoutInput input = Pointing(kPortrait, {300.0f, 600.0f, 80.0f, 40.0f});
        // Far from the plate, though past the target on its side, and off the output
        ExpectNotInTheWay(input, {0.0f, 1100.0f, 720.0f, 180.0f});
        ExpectNotInTheWay(input, {0.0f, 0.0f, 200.0f, 100.0f});
        ExpectNotInTheWay(input, {800.0f, 0.0f, 100.0f, 100.0f});
    }

    TEST(TutorialOverlayLayoutTest, ASideWithNoRoomPastTheRectToKeepClearIsLeftForTheNext) {
        TutorialOverlayLayoutInput input = Pointing(kPortrait, {300.0f, 600.0f, 80.0f, 40.0f});
        input.plateSide = TutorialPlateSide::Above;
        input.keepClear = Rect{40.0f, 100.0f, 640.0f, 480.0f};
        const TutorialOverlayLayout layout = LayOutTutorialOverlay(input);

        ASSERT_TRUE(layout.frame.has_value());
        ExpectRect(layout.plate, {140.0f, BottomOf(*layout.frame) + kGap, kPlate.x, kPlate.y});
        ExpectArrowToTheFrame(layout);
    }

    TEST(TutorialOverlayLayoutTest, ARectToKeepClearThatNoSideIsClearOfIsNotLookedAt) {
        ExpectNotInTheWay(Pointing(kLandscape, {600.0f, 300.0f, 80.0f, 40.0f}), kLandscape);
        // The farthest edge, which covers the rect
        ExpectNotInTheWay(Pointing(kLandscape, {100.0f, 100.0f, 700.0f, 520.0f}, {500.0f, 200.0f}), {800.0f, 300.0f, 100.0f, 100.0f});
    }

    TEST(TutorialOverlayLayoutTest, WithNoTargetThePlateTakesAnEdgeThatLeavesTheRectClear) {
        TutorialOverlayLayoutInput input = Pointing(kPortrait, {});
        input.target.reset();

        input.keepClear = Rect{40.0f, 1100.0f, 640.0f, 180.0f};
        ExpectRect(LayOutTutorialOverlay(input).plate, {160.0f, 0.0f, kPlate.x, kPlate.y});

        // Under the plate at the bottom and at the top, so the right edge is the first that is clear
        input.keepClear = Rect{100.0f, 0.0f, 150.0f, 1280.0f};
        ExpectRect(LayOutTutorialOverlay(input).plate, {320.0f, 560.0f, kPlate.x, kPlate.y});

        input.targetWritten = false;
        ExpectNotInTheWay(input, {0.0f, 500.0f, 720.0f, 200.0f});
        // Every edge covers it
        ExpectNotInTheWay(input, kPortrait);
    }

    TEST(TutorialOverlayLayoutTest, ALayoutAllocatesNothing) {
        TutorialOverlayLayoutInput input = Pointing(kLandscape, {600.0f, 300.0f, 80.0f, 40.0f});
        input.keepClear = Rect{400.0f, 250.0f, 480.0f, 200.0f};
        float width = 0.0f;
        ExpectNoAllocations([&] { width = LayOutTutorialOverlay(input).plate.w; });
        EXPECT_GT(width, 0.0f);
    }

}  // namespace BECore::Tests
