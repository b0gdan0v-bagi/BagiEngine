#include <BECore/Renderer/Render3D/LutTexture.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        struct StripCase {
            uint32_t width;
            uint32_t height;
            bool strip;
        };

        constexpr uint8_t kPixelValue = 99;
        constexpr uint32_t kSixteen = 16;

        class LutTextureTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            /// The decoder of the renderer answers an image of @p width x @p height whatever the file holds, and refuses a side above the limit it is given as a decoder does
            void DecodeAs(uint32_t width, uint32_t height) {
                _renderer.SetImageDecoder([width, height](Span<const uint8_t>, uint32_t maxSide) -> std::expected<PixelBuffer, String> {
                    if (width > maxSide || height > maxSide) {
                        return std::unexpected(String("a side is past the limit"));
                    }
                    return PixelBuffer{width, height, Vector<uint8_t>(size_t{width} * height * 4, kPixelValue)};
                });
            }

            std::expected<IntrusivePtr<ITexture>, String> Load(const char* name = "strip.png") {
                _folder.Write("strip.png", "bytes the decoder of the test does not read");
                return LoadLutTexture(_renderer, PoolString::Intern(_folder.PathOf(name)));
            }

            RecordingRenderer _renderer;
            TestTempFolder _folder{"LutTexture"};
            ScopedContentMount _content{_folder.Root()};
        };

    }  // namespace

    TEST(LutTextureShapeTest, AStripIsNSlicesOfNByNSideBySideWithNFromTwoToSixtyFour) {
        const StripCase cases[] = {{256, 16, true}, {16, 16, false},  {4, 2, true},     {4096, 64, true}, {8192, 128, false}, {0, 0, false},    {1, 1, false},
                                   {9, 3, true},    {255, 16, false}, {256, 15, false}, {257, 16, false}, {0, 16, false},     {4096, 65, false}};
        for (const StripCase& test : cases) {
            EXPECT_EQ(IsLutStrip(test.width, test.height), test.strip) << test.width << " x " << test.height;
        }
    }

    TEST_F(LutTextureTest, AStripLoadsAsADataTextureOfItsSize) {
        DecodeAs(kSixteen * kSixteen, kSixteen);

        const auto texture = Load();

        ASSERT_TRUE(texture.has_value()) << texture.error().c_str();
        EXPECT_EQ((*texture)->GetWidth(), static_cast<float>(kSixteen * kSixteen));
        EXPECT_EQ((*texture)->GetHeight(), static_cast<float>(kSixteen));
        const RecordedTexture& recorded = static_cast<const RecordedTexture&>(**texture);
        EXPECT_EQ(recorded.GetContent(), TexelContent::Data);
        EXPECT_EQ(recorded.GetPixels().front(), kPixelValue);
    }

    TEST_F(LutTextureTest, TheWidestStripPassesTheLimitTheDecoderIsGiven) {
        DecodeAs(kMaxLutSize * kMaxLutSize, kMaxLutSize);

        EXPECT_TRUE(Load().has_value());
    }

    TEST_F(LutTextureTest, APictureThatIsNoStripIsAnErrorThatNamesThePathAndTheSize) {
        DecodeAs(kSixteen, kSixteen);

        const auto texture = Load();

        ASSERT_FALSE(texture.has_value());
        EXPECT_NE(texture.error().find("strip.png"), String::npos);
        EXPECT_NE(texture.error().find("16 x 16"), String::npos);
    }

    TEST_F(LutTextureTest, AMissingFileIsAnErrorThatNamesThePath) {
        DecodeAs(kSixteen * kSixteen, kSixteen);

        const auto texture = LoadLutTexture(_renderer, PoolString::Intern(_folder.PathOf("missing.png")));

        ASSERT_FALSE(texture.has_value());
        EXPECT_NE(texture.error().find("missing.png"), String::npos);
    }

    TEST_F(LutTextureTest, ADecoderThatRefusesTheFileIsAnErrorThatSaysItIsNoImage) {
        _renderer.SetImageDecoder([](Span<const uint8_t>, uint32_t) -> std::expected<PixelBuffer, String> { return std::unexpected(String("bad header")); });

        const auto texture = Load();

        ASSERT_FALSE(texture.has_value());
        EXPECT_NE(texture.error().find("not an image"), String::npos);
        EXPECT_NE(texture.error().find("bad header"), String::npos);
    }

    TEST_F(LutTextureTest, ARendererWithoutADecoderIsTheSameError) {
        const auto texture = Load();

        ASSERT_FALSE(texture.has_value());
        EXPECT_NE(texture.error().find("not an image"), String::npos);
    }

}  // namespace BECore::Tests
