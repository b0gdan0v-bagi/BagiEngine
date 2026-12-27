#include <Widgets/Viewport/ViewportSheet.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        PixelBuffer Solid(uint32_t width, uint32_t height, uint8_t value) {
            PixelBuffer image{width, height, {}};
            image.rgba.resize(static_cast<size_t>(width) * height * 4, value);
            return image;
        }

    }  // namespace

    TEST(ViewportSheetTest, PicturesStandLeftToRightThenTopToBottomFourARow) {
        Vector<PixelBuffer> pictures;
        for (uint8_t value = 1; value <= 5; ++value) {
            pictures.push_back(Solid(2, 2, value));
        }
        pictures[1] = Solid(1, 1, 2);  // smaller than its cell

        const PixelBuffer sheet = MakeSheet({pictures.data(), pictures.size()});

        ASSERT_EQ(sheet.width, 8u);
        ASSERT_EQ(sheet.height, 4u);
        const auto at = [&sheet](uint32_t x, uint32_t y) { return sheet.rgba[(y * sheet.width + x) * 4]; };
        EXPECT_EQ(at(0, 0), 1);
        EXPECT_EQ(at(2, 0), 2);
        EXPECT_EQ(at(3, 1), 0) << "what no picture covers";
        EXPECT_EQ(at(6, 1), 4);
        EXPECT_EQ(at(1, 3), 5);
        EXPECT_EQ(at(2, 2), 0);
    }

}  // namespace BECore::Tests
