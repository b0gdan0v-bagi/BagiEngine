#include <Widgets/SceneEditor/FieldPresentation.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace FieldPresentation;

        FieldAttributes WithRange(double min, double max) {
            FieldAttributes attributes;
            attributes.hasRange = true;
            attributes.rangeMin = min;
            attributes.rangeMax = max;
            return attributes;
        }

        FieldAttributes WithStep(double step) {
            FieldAttributes attributes;
            attributes.step = step;
            return attributes;
        }

        constexpr int64_t kAboveDouble = (int64_t{1} << 53) + 1;
        constexpr int64_t kLowestSigned = std::numeric_limits<int64_t>::lowest();
        constexpr int64_t kHighestSigned = std::numeric_limits<int64_t>::max();
        constexpr uint64_t kHighestUnsigned = std::numeric_limits<uint64_t>::max();

    }  // namespace

    TEST(FieldPresentationTest, NoAttributesGiveADragWithTheSpeedOfTheKind) {
        const Presentation floating = Describe(FieldAttributes{}, NumberKind::Float);
        EXPECT_EQ(floating.widget, NumberWidget::Drag);
        EXPECT_DOUBLE_EQ(floating.speed, kFloatDragSpeed);
        EXPECT_DOUBLE_EQ(floating.snapStep, 0.0);
        EXPECT_FALSE(floating.disabled);
        EXPECT_TRUE(floating.tooltip.empty());

        const Presentation integer = Describe(FieldAttributes{}, NumberKind::Integer);
        EXPECT_EQ(integer.widget, NumberWidget::Drag);
        EXPECT_DOUBLE_EQ(integer.speed, kIntegerDragSpeed);
    }

    TEST(FieldPresentationTest, ARangeGivesASlider) {
        const Presentation presentation = Describe(WithRange(-1.0, 2.5), NumberKind::Float);
        EXPECT_EQ(presentation.widget, NumberWidget::Slider);
        EXPECT_DOUBLE_EQ(presentation.rangeMin, -1.0);
        EXPECT_DOUBLE_EQ(presentation.rangeMax, 2.5);
    }

    TEST(FieldPresentationTest, ARangeLeftOpenOnASideGivesADrag) {
        constexpr double kOpenBelow = std::numeric_limits<double>::lowest();
        constexpr double kOpenAbove = std::numeric_limits<double>::max();
        for (const FieldAttributes& attributes : {WithRange(kOpenBelow, 1.0), WithRange(0.0, kOpenAbove), WithRange(kOpenBelow, kOpenAbove)}) {
            EXPECT_EQ(Describe(attributes, NumberKind::Float).widget, NumberWidget::Drag) << attributes.rangeMin << " " << attributes.rangeMax;
        }
    }

    TEST(FieldPresentationTest, AStepWithoutARangeGivesADragWithThatSpeed) {
        const Presentation presentation = Describe(WithStep(0.05), NumberKind::Float);
        EXPECT_EQ(presentation.widget, NumberWidget::Drag);
        EXPECT_DOUBLE_EQ(presentation.speed, 0.05);
        EXPECT_DOUBLE_EQ(presentation.snapStep, 0.05);
    }

    TEST(FieldPresentationTest, ABadRangeOrStepCountsAsAbsent) {
        EXPECT_EQ(Describe(WithRange(1.0, 1.0), NumberKind::Float).widget, NumberWidget::Drag);
        EXPECT_EQ(Describe(WithRange(2.0, 1.0), NumberKind::Float).widget, NumberWidget::Drag);

        for (const double step : {0.0, -0.5}) {
            const Presentation presentation = Describe(WithStep(step), NumberKind::Float);
            EXPECT_DOUBLE_EQ(presentation.snapStep, 0.0);
            EXPECT_DOUBLE_EQ(presentation.speed, kFloatDragSpeed);
        }
    }

    TEST(FieldPresentationTest, ReadOnlyAndTooltipPassThrough) {
        FieldAttributes attributes;
        attributes.readOnly = true;
        attributes.tooltip = "How far";
        const Presentation presentation = Describe(attributes, NumberKind::Integer);
        EXPECT_TRUE(presentation.disabled);
        EXPECT_EQ(presentation.tooltip, "How far");
    }

    TEST(FieldPresentationTest, SnapToStepTakesTheNearestGridPointFromMin) {
        EXPECT_DOUBLE_EQ(SnapToStep(0.37, 0.0, 0.25), 0.25);
        EXPECT_DOUBLE_EQ(SnapToStep(0.38, 0.0, 0.25), 0.5);
        EXPECT_DOUBLE_EQ(SnapToStep(1.1, 0.5, 0.5), 1.0);
        EXPECT_DOUBLE_EQ(SnapToStep(-0.3, 0.0, 0.25), -0.25);
        EXPECT_DOUBLE_EQ(SnapToStep(0.3, 0.0, 0.0), 0.3);
        EXPECT_DOUBLE_EQ(SnapToStep(0.3, 0.0, -1.0), 0.3);
    }

    TEST(FieldPresentationTest, ConstrainClampsToTheRangeAndSnapsFromItsStart) {
        FieldAttributes attributes = WithRange(0.1, 1.0);
        attributes.step = 0.25;
        const Presentation presentation = Describe(attributes, NumberKind::Float);

        EXPECT_DOUBLE_EQ(Constrain(presentation, 0.5), 0.6);
        EXPECT_DOUBLE_EQ(Constrain(presentation, -4.0), 0.1);
        // The grid is 0.1, 0.35, 0.6, 0.85, 1.1: the last point is above the range, so the result stops at the end
        EXPECT_DOUBLE_EQ(Constrain(presentation, 5.0), 1.0);
        EXPECT_DOUBLE_EQ(Constrain(presentation, 0.99), 1.0);
    }

    TEST(FieldPresentationTest, ConstrainClampsWithoutAStepAndLeavesADragUnclamped) {
        const Presentation slider = Describe(WithRange(0.0, 1.0), NumberKind::Float);
        EXPECT_DOUBLE_EQ(Constrain(slider, 0.123), 0.123);
        EXPECT_DOUBLE_EQ(Constrain(slider, 1.5), 1.0);

        const Presentation drag = Describe(WithStep(0.5), NumberKind::Float);
        EXPECT_DOUBLE_EQ(Constrain(drag, -7.3), -7.5);

        const Presentation plain = Describe(FieldAttributes{}, NumberKind::Float);
        EXPECT_DOUBLE_EQ(Constrain(plain, 123.456), 123.456);
    }

    TEST(FieldPresentationTest, ConstrainRoundsAnIntegerKindInsideAFractionalRange) {
        const Presentation plain = Describe(FieldAttributes{}, NumberKind::Integer);
        EXPECT_DOUBLE_EQ(Constrain(plain, 2.6), 3.0);

        const Presentation ranged = Describe(WithRange(0.5, 2.5), NumberKind::Integer);
        EXPECT_DOUBLE_EQ(Constrain(ranged, 2.5), 2.0);
        EXPECT_DOUBLE_EQ(Constrain(ranged, 0.5), 1.0);
        EXPECT_DOUBLE_EQ(Constrain(ranged, 9.0), 2.0);
        EXPECT_DOUBLE_EQ(Constrain(ranged, -9.0), 1.0);
    }

    TEST(FieldPresentationTest, ADragCountsFromThePressByTheSpeed) {
        const Presentation presentation = Describe(FieldAttributes{}, NumberKind::Float);
        EXPECT_DOUBLE_EQ(Dragged(presentation, 2.0, 30.0), 2.0 + 30.0 * presentation.speed);
        EXPECT_DOUBLE_EQ(Dragged(presentation, 2.0, -30.0), 2.0 - 30.0 * presentation.speed);
        EXPECT_DOUBLE_EQ(Dragged(presentation, 2.0, 0.0), 2.0);
    }

    TEST(FieldPresentationTest, ADragOfARangeMovesByAShareOfItAndStopsAtItsEnds) {
        const double pixelsOfTheRange = 1.0 / kRangeDragShare;
        const Presentation narrow = Describe(WithRange(0.0, 1.0), NumberKind::Float);
        const Presentation wide = Describe(WithRange(-500.0, 500.0), NumberKind::Float);
        EXPECT_DOUBLE_EQ(Dragged(narrow, 0.0, pixelsOfTheRange * 0.5), 0.5);
        EXPECT_DOUBLE_EQ(Dragged(wide, -500.0, pixelsOfTheRange * 0.5), 0.0);
        EXPECT_DOUBLE_EQ(Dragged(wide, 0.0, pixelsOfTheRange * 2.0), 500.0);
        EXPECT_DOUBLE_EQ(Dragged(narrow, 0.5, -pixelsOfTheRange), 0.0);
    }

    TEST(FieldPresentationTest, ADragSlowerThanOneUnitAPixelMovesAnIntegerByWholeNumbers) {
        const Presentation presentation = Describe(WithRange(0.0, 10.0), NumberKind::Integer);
        const double pixelsOfAUnit = 1.0 / presentation.speed;
        EXPECT_DOUBLE_EQ(Dragged(presentation, 3.0, pixelsOfAUnit * 0.4), 3.0);
        EXPECT_DOUBLE_EQ(Dragged(presentation, 3.0, pixelsOfAUnit * 0.6), 4.0);
        EXPECT_DOUBLE_EQ(Dragged(presentation, 3.0, pixelsOfAUnit * 2.0), 5.0);
    }

    TEST(FieldPresentationTest, ADragSnapsToTheStepWithAndWithoutARange) {
        const Presentation drag = Describe(WithStep(0.5), NumberKind::Float);
        EXPECT_DOUBLE_EQ(Dragged(drag, 1.2, 3.0), 2.5);

        FieldAttributes attributes = WithRange(0.0, 100.0);
        attributes.step = 10.0;
        const Presentation slider = Describe(attributes, NumberKind::Float);
        // The step is the grid of a slider, not its speed
        EXPECT_DOUBLE_EQ(Dragged(slider, 0.0, 0.14 / kRangeDragShare), 10.0);
    }

    TEST(FieldPresentationTest, OnlyTheExactNamesAreAxes) {
        EXPECT_EQ(AxisOf("x"), Axis::X);
        EXPECT_EQ(AxisOf("y"), Axis::Y);
        EXPECT_EQ(AxisOf("z"), Axis::Z);
        for (const StringView name : {"X", "Z", "w", "xy", "posX", "x ", ""}) {
            EXPECT_EQ(AxisOf(name), Axis::None) << name.size();
        }
    }

    TEST(FieldPresentationTest, FromDoubleRoundsAnIntegerAndStaysInsideItsType) {
        EXPECT_EQ(FromDouble<int32_t>(2.5), 3);
        EXPECT_EQ(FromDouble<int32_t>(-2.4), -2);
        EXPECT_EQ(FromDouble<uint8_t>(300.0), 255);
        EXPECT_EQ(FromDouble<uint8_t>(-3.0), 0);
        EXPECT_EQ(FromDouble<int64_t>(1e30), std::numeric_limits<int64_t>::max());
        EXPECT_EQ(FromDouble<uint64_t>(1e30), std::numeric_limits<uint64_t>::max());
        EXPECT_EQ(FromDouble<int64_t>(-1e30), std::numeric_limits<int64_t>::lowest());
        EXPECT_FLOAT_EQ(FromDouble<float>(0.25), 0.25f);
    }

    TEST(FieldPresentationTest, AWideIntegerKeepsItsLowDigitsThroughAnEditAndADrag) {
        const Presentation plain = Describe({}, NumberKind::Integer);
        EXPECT_EQ(ConstrainValue(plain, kAboveDouble), kAboveDouble);
        EXPECT_EQ(ConstrainValue(plain, kHighestUnsigned - 1), kHighestUnsigned - 1);
        EXPECT_EQ(DraggedValue(plain, kAboveDouble, 3.0), kAboveDouble + 3);
        EXPECT_EQ(DraggedValue(plain, -kAboveDouble, -3.0), -kAboveDouble - 3);
        EXPECT_EQ(DraggedValue(plain, kHighestUnsigned - 10, 3.0), kHighestUnsigned - 7);

        const Presentation stepped = Describe(WithStep(10.0), NumberKind::Integer);
        EXPECT_EQ(ConstrainValue(stepped, kAboveDouble), kAboveDouble - 3);
        // The step is the speed of the drag, and the press is where it counts from
        EXPECT_EQ(DraggedValue(stepped, kAboveDouble, 2.0), kAboveDouble - 3 + 20);
    }

    TEST(FieldPresentationTest, AWideIntegerStopsAtTheLimitsOfItsType) {
        const Presentation plain = Describe({}, NumberKind::Integer);
        EXPECT_EQ(DraggedValue(plain, kHighestSigned - 1, 100.0), kHighestSigned);
        EXPECT_EQ(DraggedValue(plain, kLowestSigned + 1, -100.0), kLowestSigned);
        EXPECT_EQ(DraggedValue(plain, kHighestUnsigned - 1, 100.0), kHighestUnsigned);
        EXPECT_EQ(DraggedValue(plain, uint64_t{1}, -100.0), uint64_t{0});

        // The grid points beyond the ends are not reachable
        const Presentation stepped = Describe(WithStep(10.0), NumberKind::Integer);
        EXPECT_EQ(ConstrainValue(stepped, kHighestUnsigned), kHighestUnsigned);
        EXPECT_EQ(ConstrainValue(stepped, kLowestSigned), kLowestSigned);
    }

    TEST(FieldPresentationTest, AWideIntegerSnapsFromTheStartOfItsRangeAndStaysInside) {
        FieldAttributes attributes = WithRange(-10.0, 10.0);
        attributes.step = 3.0;
        const Presentation ranged = Describe(attributes, NumberKind::Integer);
        EXPECT_EQ(ConstrainValue(ranged, int64_t{0}), -1);
        EXPECT_EQ(ConstrainValue(ranged, int64_t{9}), 8);
        EXPECT_EQ(ConstrainValue(ranged, int64_t{100}), 10);
        EXPECT_EQ(ConstrainValue(ranged, int64_t{-100}), -10);
        EXPECT_EQ(DraggedValue(ranged, int64_t{-1}, 1000.0), 10);

        // Halves go up, below the start of the grid too
        const Presentation stepped = Describe(WithStep(4.0), NumberKind::Integer);
        EXPECT_EQ(ConstrainValue(stepped, int64_t{2}), 4);
        EXPECT_EQ(ConstrainValue(stepped, int64_t{-2}), 0);
        EXPECT_EQ(ConstrainValue(stepped, int64_t{-3}), -4);
        // A step below one leaves every whole number on the grid
        EXPECT_EQ(ConstrainValue(Describe(WithStep(0.25), NumberKind::Integer), kAboveDouble), kAboveDouble);
    }

}  // namespace BECore::Tests
