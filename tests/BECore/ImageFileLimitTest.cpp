#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint16_t kHugeSide = 65500;
        constexpr uint32_t kBmpCoreHeaderBytes = 12;
        constexpr uint32_t kBmpInfoHeaderBytes = 40;

        void Append(Vector<uint8_t>& bytes, uint32_t value, size_t count) {
            for (size_t i = 0; i < count; ++i) {
                bytes.push_back(static_cast<uint8_t>(value >> (8 * i)));
            }
        }

        /// The headers of a 24-bit BMP and @p pixels; a negative @p height is top-down
        Vector<uint8_t> MakeBmp(uint32_t headerBytes, int32_t width, int32_t height, const Vector<uint8_t>& pixels = {}) {
            const size_t sideBytes = headerBytes == kBmpCoreHeaderBytes ? 2 : 4;
            const uint32_t dataAt = 14 + headerBytes;
            Vector<uint8_t> bytes{'B', 'M'};
            Append(bytes, dataAt + static_cast<uint32_t>(pixels.size()), 4);
            Append(bytes, 0, 4);
            Append(bytes, dataAt, 4);
            Append(bytes, headerBytes, 4);
            Append(bytes, static_cast<uint32_t>(width), sideBytes);
            Append(bytes, static_cast<uint32_t>(height), sideBytes);
            Append(bytes, 1, 2);
            Append(bytes, 24, 2);
            bytes.resize(dataAt, 0);
            bytes.insert(bytes.end(), pixels.begin(), pixels.end());
            return bytes;
        }

        std::expected<RgbaImage, String> ReadAs(const Vector<uint8_t>& bytes, const char* extension) {
            const TestTempFolder folder("ImageFileLimit");
            const Path file = folder.Root() / Path(Format("picture{}", extension).c_str());
            WriteFile(file, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
            return ReadImageFile(file);
        }

        Vector<uint8_t> EncodeGreyJpeg(int width, int height) {
            const TestTempFolder folder("ImageFileLimitJpeg");
            const Path file = folder.Root() / Path("source.jpg");
            SDL_Surface* surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
            const bool saved = surface != nullptr && SDL_FillSurfaceRect(surface, nullptr, SDL_MapSurfaceRGB(surface, 128, 128, 128)) && IMG_SaveJPG(surface, file.CStr(), 90);
            SDL_DestroySurface(surface);
            return saved ? ReadFileBytes(file) : Vector<uint8_t>{};
        }

        void ExpectRefusedBySides(const std::expected<RgbaImage, String>& image) {
            ASSERT_FALSE(image.has_value());
            EXPECT_TRUE(StringView(image.error()).starts_with("the 65500x65500 image is over")) << image.error().c_str();
        }

    }  // namespace

    TEST(ImageFile, ABmpWhoseHeaderNamesHugeSidesIsRefusedByThem) {
        ExpectRefusedBySides(ReadAs(MakeBmp(kBmpInfoHeaderBytes, kHugeSide, kHugeSide), ".bmp"));
        ExpectRefusedBySides(ReadAs(MakeBmp(kBmpInfoHeaderBytes, kHugeSide, -kHugeSide), ".bmp"));
        ExpectRefusedBySides(ReadAs(MakeBmp(kBmpCoreHeaderBytes, kHugeSide, kHugeSide), ".bmp"));
    }

    TEST(ImageFile, ABmpWithAHeaderThatNamesNoUsableSidesIsRefused) {
        EXPECT_FALSE(ReadAs(MakeBmp(kBmpInfoHeaderBytes, 1, std::numeric_limits<int32_t>::min()), ".bmp").has_value());
        EXPECT_FALSE(ReadAs(MakeBmp(16, 1, 1), ".bmp").has_value());
        const Vector<uint8_t> whole = MakeBmp(kBmpInfoHeaderBytes, 1, 1);
        for (const size_t length : {2, 14, 17, 25}) {
            EXPECT_FALSE(ReadAs(Vector<uint8_t>(whole.begin(), whole.begin() + length), ".bmp").has_value()) << length;
        }
    }

    TEST(ImageFile, AJpegFileWhoseHeaderNamesHugeSidesIsRefusedByThem) {
        Vector<uint8_t> jpeg = EncodeGreyJpeg(8, 8);
        ASSERT_FALSE(jpeg.empty()) << SDL_GetError();
        // The height and the width of the baseline frame header, big-endian
        size_t frame = 0;
        while (frame + 1 < jpeg.size() && !(jpeg[frame] == 0xFF && jpeg[frame + 1] == 0xC0)) {
            ++frame;
        }
        ASSERT_LT(frame + 8, jpeg.size());
        for (const size_t at : {frame + 5, frame + 7}) {
            jpeg[at] = kHugeSide >> 8;
            jpeg[at + 1] = kHugeSide & 0xFF;
        }

        ExpectRefusedBySides(ReadAs(jpeg, ".jpg"));
    }

    TEST(ImageFile, ContentThatIsNeitherPngJpegNorBmpIsRefusedWhateverItsName) {
        // A whole GIF of one pixel
        const Vector<uint8_t> gif{'G', 'I', 'F', '8', '9', 'a', 1, 0, 1, 0, 0x80, 0, 0, 0, 0, 0, 255, 255, 255, ',', 0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 'D', 1, 0, ';'};

        const auto image = ReadAs(gif, ".png");

        ASSERT_FALSE(image.has_value());
        EXPECT_TRUE(StringView(image.error()).ends_with("neither PNG, JPEG nor BMP")) << image.error().c_str();
    }

    TEST(ImageFile, ABottomUpAndATopDownBmpAreReadWithTheirRowsInPlace) {
        // Two rows of one pixel, blue then red in the file, each row padded to 4 bytes
        const Vector<uint8_t> rows{255, 0, 0, 0, 0, 0, 255, 0};
        const Vector<uint8_t> blueOnTop{0, 0, 255, 255, 255, 0, 0, 255};
        const Vector<uint8_t> redOnTop{255, 0, 0, 255, 0, 0, 255, 255};

        const auto bottomUp = ReadAs(MakeBmp(kBmpInfoHeaderBytes, 1, 2, rows), ".bmp");
        ASSERT_TRUE(bottomUp.has_value()) << bottomUp.error().c_str();
        EXPECT_TRUE(bottomUp->pixels == redOnTop);

        const auto topDown = ReadAs(MakeBmp(kBmpInfoHeaderBytes, 1, -2, rows), ".bmp");
        ASSERT_TRUE(topDown.has_value()) << topDown.error().c_str();
        EXPECT_TRUE(topDown->pixels == blueOnTop);
    }

    TEST(ImageFile, AJpegFileIsRead) {
        const Vector<uint8_t> jpeg = EncodeGreyJpeg(24, 8);
        ASSERT_FALSE(jpeg.empty()) << SDL_GetError();

        const auto image = ReadAs(jpeg, ".jpg");

        ASSERT_TRUE(image.has_value()) << image.error().c_str();
        EXPECT_EQ(image->width, 24u);
        EXPECT_EQ(image->height, 8u);
    }

}  // namespace BECore::Tests
