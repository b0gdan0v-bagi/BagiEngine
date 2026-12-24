#include <Common/Printers.h>
#include <Widgets/TextureEditor/SpriteRectDrag.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kThreshold = 6.0f;

        /// A 100 x 80 texture drawn at half its size
        SpriteRectDrag PressedAt(Vec2 point) {
            SpriteRectDrag drag;
            drag.Press(point, Vec2(2.0f, 2.0f), Vec2(100.0f, 80.0f));
            return drag;
        }

    }  // namespace

    TEST(SpriteRectDragTest, APressAndAReleaseAtOnePointGiveNoRect) {
        SpriteRectDrag drag = PressedAt(Vec2(15, 15));
        drag.Move(Vec2(15, 15), kThreshold);

        EXPECT_FALSE(drag.Release().has_value());
        EXPECT_FALSE(drag.IsPressed());
    }

    TEST(SpriteRectDragTest, AMoveWithinTheThresholdIsNotADrag) {
        SpriteRectDrag drag = PressedAt(Vec2(15, 15));
        drag.Move(Vec2(19, 19), kThreshold);

        EXPECT_FALSE(drag.GetRect().has_value());
        EXPECT_FALSE(drag.Release().has_value());
    }

    TEST(SpriteRectDragTest, ADragGivesTheRectInTexturePixelsWhicheverWayItWent) {
        SpriteRectDrag forward = PressedAt(Vec2(5, 10));
        forward.Move(Vec2(25, 30), kThreshold);
        SpriteRectDrag backward = PressedAt(Vec2(25, 30));
        backward.Move(Vec2(5, 10), kThreshold);

        EXPECT_EQ(forward.Release(), Rect(10, 20, 40, 40));
        EXPECT_EQ(backward.Release(), Rect(10, 20, 40, 40));
    }

    TEST(SpriteRectDragTest, ADragPastTheImageEndsAtTheEdgeOfTheTexture) {
        SpriteRectDrag drag = PressedAt(Vec2(10, 10));
        drag.Move(Vec2(-30, 500), kThreshold);

        EXPECT_EQ(drag.Release(), Rect(0, 20, 20, 60));
    }

    TEST(SpriteRectDragTest, ADragThatComesBackWithinTheThresholdIsStillADrag) {
        SpriteRectDrag drag = PressedAt(Vec2(10, 10));
        drag.Move(Vec2(30, 30), kThreshold);
        drag.Move(Vec2(12, 11), kThreshold);

        EXPECT_EQ(drag.Release(), Rect(20, 20, 4, 2));
    }

    TEST(SpriteRectDragTest, APressWhoseReleaseWasNotSeenIsNotDraggedOnByALaterMove) {
        SpriteRectDrag drag = PressedAt(Vec2(10, 10));
        drag.SetButton(false, false);
        drag.Move(Vec2(30, 30), kThreshold);

        EXPECT_FALSE(drag.GetRect().has_value());
        EXPECT_FALSE(drag.Release().has_value());
    }

    TEST(SpriteRectDragTest, AHeldButtonAndTheFrameOfItsReleaseKeepTheDrag) {
        SpriteRectDrag drag = PressedAt(Vec2(10, 10));
        drag.SetButton(true, false);
        drag.Move(Vec2(30, 30), kThreshold);
        drag.SetButton(false, true);

        EXPECT_EQ(drag.Release(), Rect(20, 20, 40, 40));
    }

}  // namespace BECore::Tests
