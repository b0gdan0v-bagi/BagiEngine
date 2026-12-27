#include <BECore/Math/Rect.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // From (10, 20) to (40, 60)
        constexpr Rect kRect{10.0f, 20.0f, 30.0f, 40.0f};

    }  // namespace

    static_assert(Rect(0.0f, 0.0f, 2.0f, 2.0f).Intersection(Rect(1.0f, 1.0f, 2.0f, 2.0f)) == Rect(1.0f, 1.0f, 1.0f, 1.0f));

    TEST(RectTest, ContainsTakesTheLeftAndTopEdgesOnly) {
        EXPECT_TRUE(kRect.Contains({10.0f, 20.0f}));
        EXPECT_TRUE(kRect.Contains({39.5f, 59.5f}));
        EXPECT_FALSE(kRect.Contains({40.0f, 30.0f}));
        EXPECT_FALSE(kRect.Contains({20.0f, 60.0f}));
        EXPECT_FALSE(kRect.Contains({9.5f, 30.0f}));
        EXPECT_FALSE(kRect.Contains({20.0f, 19.5f}));
    }

    TEST(RectTest, ContainsClosedTakesAllFourEdges) {
        EXPECT_TRUE(kRect.ContainsClosed({10.0f, 20.0f}));
        EXPECT_TRUE(kRect.ContainsClosed({40.0f, 60.0f}));
        EXPECT_FALSE(kRect.ContainsClosed({40.5f, 30.0f}));
        EXPECT_FALSE(kRect.ContainsClosed({20.0f, 60.5f}));
    }

    TEST(RectTest, ReachGrowsEverySide) {
        constexpr float kReach = 2.0f;
        EXPECT_TRUE(kRect.Contains({8.0f, 18.0f}, kReach));
        EXPECT_FALSE(kRect.Contains({42.0f, 30.0f}, kReach));
        EXPECT_FALSE(kRect.Contains({20.0f, 62.0f}, kReach));
        EXPECT_TRUE(kRect.ContainsClosed({42.0f, 62.0f}, kReach));
        EXPECT_FALSE(kRect.ContainsClosed({42.5f, 30.0f}, kReach));
        EXPECT_FALSE(kRect.ContainsClosed({20.0f, 17.5f}, kReach));
    }

    TEST(RectTest, CornersGoClockwiseOnScreenFromTheTopLeft) {
        const auto corners = kRect.Corners();
        EXPECT_EQ(corners[0], Vec2(10.0f, 20.0f));
        EXPECT_EQ(corners[1], Vec2(40.0f, 20.0f));
        EXPECT_EQ(corners[2], Vec2(40.0f, 60.0f));
        EXPECT_EQ(corners[3], Vec2(10.0f, 60.0f));
    }

    TEST(RectTest, TheIntersectionOfRectsThatDoNotMeetIsEmptyAndNeverNegative) {
        const Rect apart = kRect.Intersection({100.0f, 200.0f, 5.0f, 5.0f});
        EXPECT_EQ(apart, Rect(100.0f, 200.0f, 0.0f, 0.0f));
        EXPECT_TRUE(apart.IsEmpty());

        const Rect touching = kRect.Intersection({40.0f, 30.0f, 10.0f, 10.0f});
        EXPECT_EQ(touching, Rect(40.0f, 30.0f, 0.0f, 10.0f));
        EXPECT_TRUE(touching.IsEmpty());
    }

}  // namespace BECore::Tests
