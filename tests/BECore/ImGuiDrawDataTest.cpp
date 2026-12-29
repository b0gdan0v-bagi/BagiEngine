#include <CoreSDL/ImGuiDrawData.h>
#include <gtest/gtest.h>

// What the engine's ImGui renderers cut out of their target for a command's clip rect

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kTargetWidth = 16;
        constexpr uint32_t kTargetHeight = 8;

        Optional<GpuPixelRect> Scissor(const ImVec4& clip, float framebufferScale = 1.0f, const ImVec2& displayPos = ImVec2(0.0f, 0.0f)) {
            ImDrawData drawData;
            drawData.DisplayPos = displayPos;
            drawData.FramebufferScale = ImVec2(framebufferScale, framebufferScale);
            ImDrawCmd command;
            command.ClipRect = clip;
            return ImGuiScissor(drawData, command, kTargetWidth, kTargetHeight);
        }

        void ExpectRect(const Optional<GpuPixelRect>& rect, const GpuPixelRect& expected) {
            ASSERT_TRUE(rect);
            EXPECT_EQ(rect->x, expected.x);
            EXPECT_EQ(rect->y, expected.y);
            EXPECT_EQ(rect->width, expected.width);
            EXPECT_EQ(rect->height, expected.height);
        }

    }  // namespace

    TEST(ImGuiDrawDataTest, AClipBetweenPixelsCoversEveryPixelItTouches) {
        ExpectRect(Scissor({1.5f, 1.5f, 4.5f, 4.5f}), {1, 1, 4, 4});
        // The same pixels, from a display that does not start at the origin and has a fractional scale
        ExpectRect(Scissor({11.0f, 21.0f, 13.0f, 23.0f}, 1.5f, ImVec2(10.0f, 20.0f)), {1, 1, 4, 4});
    }

    TEST(ImGuiDrawDataTest, AClipIsCutToTheTarget) {
        ExpectRect(Scissor({-4.0f, -4.0f, 2.0f, 3.0f}), {0, 0, 2, 3});
        ExpectRect(Scissor({12.0f, 6.0f, 40.0f, 40.0f}), {12, 6, 4, 2});
    }

    TEST(ImGuiDrawDataTest, AClipThatHoldsNoPixelOfTheTargetDrawsNothing) {
        EXPECT_FALSE(Scissor({20.0f, 1.0f, 30.0f, 4.0f}));
        EXPECT_FALSE(Scissor({1.0f, -8.0f, 4.0f, -1.0f}));
        EXPECT_FALSE(Scissor({2.5f, 1.0f, 2.5f, 4.0f}));
        // Inverted within one pixel
        EXPECT_FALSE(Scissor({5.2f, 1.0f, 5.1f, 4.0f}));
    }

}  // namespace BECore::Tests
