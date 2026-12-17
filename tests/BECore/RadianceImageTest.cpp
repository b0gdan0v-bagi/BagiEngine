#include <BECore/Renderer/Environment/RadianceImage.h>
#include <Common/Printers.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kMaxSide = 4096;

        void AppendText(Vector<uint8_t>& out, StringView text) {
            out.insert(out.end(), text.begin(), text.end());
        }

        Vector<uint8_t> Header(uint32_t width, uint32_t height, StringView format = "FORMAT=32-bit_rle_rgbe") {
            Vector<uint8_t> out;
            AppendText(out, "#?RADIANCE\n");
            AppendText(out, "# a comment\n");
            AppendText(out, format);
            AppendText(out, "\n\n");
            AppendText(out, Format("-Y {} +X {}\n", height, width));
            return out;
        }

        /// The RGBE bytes of a pixel row index: distinct per x and y so a shuffled row shows
        Array<uint8_t, 4> Pixel(uint32_t x, uint32_t y) {
            return {static_cast<uint8_t>(10 + x), static_cast<uint8_t>(20 + y), static_cast<uint8_t>(30 + x + y), static_cast<uint8_t>(128 + (x % 3))};
        }

        /// A flat (uncompressed) image of width x height
        Vector<uint8_t> FlatImage(uint32_t width, uint32_t height) {
            Vector<uint8_t> file = Header(width, height);
            for (uint32_t y = 0; y < height; ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    const auto pixel = Pixel(x, y);
                    file.insert(file.end(), pixel.begin(), pixel.end());
                }
            }
            return file;
        }

        /// The same image in run-length rows: the first channel in literals, the second in one run per two pixels where they agree, the rest in
        /// literals; the codes are long enough to cross the 127 limit of a literal
        Vector<uint8_t> RunLengthImage(uint32_t width, uint32_t height) {
            Vector<uint8_t> file = Header(width, height);
            for (uint32_t y = 0; y < height; ++y) {
                file.push_back(2);
                file.push_back(2);
                file.push_back(static_cast<uint8_t>(width >> 8));
                file.push_back(static_cast<uint8_t>(width & 0xFF));
                for (size_t channel = 0; channel < 4; ++channel) {
                    uint32_t x = 0;
                    while (x < width) {
                        // A run where the next pixels agree in this channel, else a literal of up to 100
                        uint32_t same = 1;
                        while (x + same < width && same < 127 && Pixel(x + same, y)[channel] == Pixel(x, y)[channel]) {
                            ++same;
                        }
                        if (same >= 2) {
                            file.push_back(static_cast<uint8_t>(128 + same));
                            file.push_back(Pixel(x, y)[channel]);
                            x += same;
                        } else {
                            uint32_t literal = 0;
                            while (x + literal < width && literal < 100 && (x + literal + 1 >= width || Pixel(x + literal + 1, y)[channel] != Pixel(x + literal, y)[channel])) {
                                ++literal;
                            }
                            file.push_back(static_cast<uint8_t>(literal));
                            for (uint32_t i = 0; i < literal; ++i) {
                                file.push_back(Pixel(x + i, y)[channel]);
                            }
                            x += literal;
                        }
                    }
                }
            }
            return file;
        }

        Span<const uint8_t> View(const Vector<uint8_t>& bytes) {
            return {bytes.data(), bytes.size()};
        }

        void ExpectRefused(const Vector<uint8_t>& file, uint32_t maxSide = kMaxSide) {
            const auto read = ReadRadianceImage(View(file), maxSide);
            EXPECT_FALSE(read.has_value());
        }

    }  // namespace

    TEST(RadianceImageTest, AFlatImageAndARunLengthOneGiveTheSameTexels) {
        // 300 wide: a run-length row, with runs and literals that cross the 127 limit
        const auto flat = ReadRadianceImage(View(FlatImage(300, 3)), kMaxSide);
        const auto runLength = ReadRadianceImage(View(RunLengthImage(300, 3)), kMaxSide);
        ASSERT_TRUE(flat.has_value()) << flat.error().c_str();
        ASSERT_TRUE(runLength.has_value()) << runLength.error().c_str();
        EXPECT_EQ(flat->width, 300u);
        EXPECT_EQ(flat->height, 3u);
        ASSERT_EQ(flat->texels.size(), runLength->texels.size());
        for (size_t i = 0; i < flat->texels.size(); ++i) {
            ASSERT_EQ(flat->texels[i], runLength->texels[i]) << i;
        }
    }

    TEST(RadianceImageTest, ANarrowImageIsReadFlat) {
        // A width below 8 has no run-length rows, whatever the first pixel's bytes are
        Vector<uint8_t> file = Header(2, 1);
        for (const uint8_t byte : {2, 2, 0, 2, 128, 128, 128, 129}) {
            file.push_back(byte);
        }
        const auto read = ReadRadianceImage(View(file), kMaxSide);
        ASSERT_TRUE(read.has_value()) << read.error().c_str();
        EXPECT_EQ(read->texels.size(), 2u);
    }

    TEST(RadianceImageTest, TheExponentScalesTheMantissaAndZeroIsBlack) {
        Vector<uint8_t> file = Header(3, 1);
        // 128 + 8 is the exponent of a scale of 1 per mantissa unit; one more doubles it
        for (const uint8_t byte : {1, 2, 3, 136, 1, 2, 3, 137, 200, 100, 50, 0}) {
            file.push_back(byte);
        }
        const auto read = ReadRadianceImage(View(file), kMaxSide);
        ASSERT_TRUE(read.has_value()) << read.error().c_str();
        EXPECT_EQ(read->texels[0], Vec3(1.0f, 2.0f, 3.0f));
        EXPECT_EQ(read->texels[1], Vec3(2.0f, 4.0f, 6.0f));
        EXPECT_EQ(read->texels[2], Vec3(0.0f, 0.0f, 0.0f)) << "exponent 0 is black whatever the mantissa";
    }

    TEST(RadianceImageTest, TheRgbeSignatureIsRead) {
        Vector<uint8_t> file;
        AppendText(file, "#?RGBE\n\n-Y 1 +X 1\n");
        for (const uint8_t byte : {8, 8, 8, 136}) {
            file.push_back(byte);
        }
        const auto read = ReadRadianceImage(View(file), kMaxSide);
        ASSERT_TRUE(read.has_value()) << read.error().c_str();
        EXPECT_EQ(read->texels[0], Vec3(8.0f, 8.0f, 8.0f));
    }

    TEST(RadianceImageTest, AMalformedHeaderOrResolutionLineIsRefused) {
        ExpectRefused({});
        Vector<uint8_t> noSignature;
        AppendText(noSignature, "P6\n\n-Y 1 +X 1\n");
        ExpectRefused(noSignature);

        ExpectRefused([] {
            Vector<uint8_t> file = Header(1, 1, "FORMAT=32-bit_rle_xyze");
            file.insert(file.end(), 4, 0);
            return file;
        }());

        // The header never ends
        Vector<uint8_t> endless;
        AppendText(endless, "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n");
        ExpectRefused(endless);

        for (const StringView resolution : {"+Y 4 +X 4\n", "-Y 4 -X 4\n", "-Y 4 +X\n", "-Y four +X 4\n", "-Y 4 +X 4 extra\n", "-Y 0 +X 4\n", "-Y 4 +X 0\n", "\n", "-Y 4 +X 99999999999\n"}) {
            Vector<uint8_t> file;
            AppendText(file, "#?RADIANCE\n\n");
            AppendText(file, resolution);
            file.insert(file.end(), 64, 128);
            ExpectRefused(file);
        }
    }

    TEST(RadianceImageTest, ARunPastTheRowIsRefused) {
        Vector<uint8_t> file = Header(16, 1);
        for (const uint8_t byte : {2, 2, 0, 16}) {
            file.push_back(byte);
        }
        // The first channel: a run of 20 in a row of 16
        file.push_back(128 + 20);
        file.push_back(5);
        for (int i = 0; i < 64; ++i) {
            file.push_back(0);
        }
        ExpectRefused(file);
    }

    TEST(RadianceImageTest, AnEmptyRunIsRefused) {
        Vector<uint8_t> file = Header(16, 1);
        for (const uint8_t byte : {2, 2, 0, 16, 0, 5}) {
            file.push_back(byte);
        }
        for (int i = 0; i < 64; ++i) {
            file.push_back(0);
        }
        ExpectRefused(file);
    }

    TEST(RadianceImageTest, ARowWithAnotherWidthThanTheImageIsRefused) {
        Vector<uint8_t> file = RunLengthImage(16, 1);
        // The row header sits right after the resolution line: patch its width byte
        const size_t headerBytes = Header(16, 1).size();
        file[headerBytes + 3] = 15;
        ExpectRefused(file);
    }

    TEST(RadianceImageTest, EveryTruncationIsRefused) {
        for (const Vector<uint8_t>& whole : {FlatImage(12, 2), RunLengthImage(12, 2)}) {
            for (size_t length = 0; length < whole.size(); ++length) {
                EXPECT_FALSE(ReadRadianceImage({whole.data(), length}, kMaxSide).has_value()) << "length " << length;
            }
        }
    }

    TEST(RadianceImageTest, ADeclaredSizeTheFileCannotHoldIsRefusedBeforeItIsAllocated) {
        // A header that asks for the whole 4096 x 4096 with a few bytes of data
        Vector<uint8_t> file = Header(4096, 4096);
        file.insert(file.end(), 100, 0);
        const auto read = ReadRadianceImage(View(file), kMaxSide);
        ASSERT_FALSE(read.has_value());
        EXPECT_NE(read.error().find("too short"), String::npos) << read.error().c_str();

        // A side above the caller's limit is refused though the data is there
        Vector<uint8_t> wide = FlatImage(64, 1);
        EXPECT_FALSE(ReadRadianceImage(View(wide), 32).has_value());
        EXPECT_TRUE(ReadRadianceImage(View(wide), 64).has_value());
    }

}  // namespace BECore::Tests
