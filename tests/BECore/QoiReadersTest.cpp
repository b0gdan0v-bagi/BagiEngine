#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <basisu/encoder/basisu_enc.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    // SDL_image and the basisu encoder each bring a copy of QOI; a program that links both has to keep both readers working
    TEST(QoiReaders, SdlImageAndBasisuReadTheSamePixelsInOneProgram) {
        // A header of 2x1 RGBA, one literal pixel chunk (0xff) each, the end marker
        const Array<uint8_t, 32> file = {'q', 'o', 'i', 'f', 0, 0, 0, 2, 0, 0, 0, 1, 4, 0, 0xff, 10, 20, 30, 255, 0xff, 200, 100, 50, 128, 0, 0, 0, 0, 0, 0, 0, 1};
        const Array<uint8_t, 8> pixels = {10, 20, 30, 255, 200, 100, 50, 128};

        const TestTempFolder folder("QoiReaders");
        const Path path(folder.PathOf("picture.qoi"));
        WriteFile(path, StringView(reinterpret_cast<const char*>(file.data()), file.size()));

        const auto read = ReadImageFile(path);
        ASSERT_TRUE(read.has_value()) << read.error().c_str();
        EXPECT_EQ(read->width, 2u);
        EXPECT_EQ(read->height, 1u);
        EXPECT_EQ(read->pixels, Vector<uint8_t>(pixels.begin(), pixels.end()));

        basisu::image image;
        ASSERT_TRUE(basisu::load_qoi(file.data(), file.size(), image));
        ASSERT_EQ(image.get_width(), 2u);
        ASSERT_EQ(image.get_height(), 1u);
        const auto* decoded = reinterpret_cast<const uint8_t*>(image.get_ptr());
        EXPECT_EQ(Vector<uint8_t>(decoded, decoded + pixels.size()), read->pixels);
    }

}  // namespace BECore::Tests
