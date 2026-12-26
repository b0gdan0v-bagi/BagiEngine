#include <BECore/Audio/AudioDecode.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Format/Format.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetBrowser/AssetMake.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 64;

        struct Spot {
            uint32_t x = 0;
            uint32_t y = 0;
        };

        /// What tells a shape from the others: a pixel inside it and one of the square it leaves empty
        struct ShapeCase {
            StringView kind;
            Spot inside;
            Optional<Spot> outside;
        };

        const ShapeCase kShapes[] = {
            {"circle", {32, 32}, Spot{4, 4}}, {"ring", {32, 3}, Spot{32, 32}},    {"square", {0, 0}, std::nullopt},
            {"rounded", {32, 0}, Spot{0, 0}}, {"triangle", {32, 56}, Spot{4, 8}}, {"Star", {32, 32}, Spot{32, 60}},
        };

        constexpr StringView kSounds[] = {"beep", "hit", "coin"};

    }  // namespace

    /// The make over a temporary app folder
    class AssetMakeTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _dir = TestTempDirectory("assetmake");
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "assets");
            MakeDirectory(_dir / "config");
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        std::expected<AssetImported, AssetImportError> Make(const AssetMakeRequest& request) {
            const auto save = [this]() {
                ++_saves;
                return true;
            };
            const auto evict = [](StringView) {};
            const auto reload = [](PoolString) {};
            return MakeAsset(_fileSystem, request, AssetImportServices{&_library, save, evict, reload});
        }

        static AssetMakeRequest Request(StringView kind, StringView name) {
            AssetMakeRequest request;
            request.kind = String(kind);
            request.name = String(name);
            return request;
        }

        RgbaImage Picture(StringView path) const {
            return Require(ReadImageFile(_dir / path));
        }

        static Color PixelOf(const RgbaImage& image, Spot spot) {
            const size_t at = (static_cast<size_t>(spot.y) * image.width + spot.x) * kBytesPerPixel;
            return Color{image.pixels[at], image.pixels[at + 1], image.pixels[at + 2], image.pixels[at + 3]};
        }

        Path _dir;
        FileSystem _fileSystem;
        TextureLibrary _library;
        int _saves = 0;
    };

    TEST_F(AssetMakeTest, EachShapeIsItsColorInsideAndTransparentOutside) {
        for (const ShapeCase& shape : kShapes) {
            AssetMakeRequest request = Request(shape.kind, Format("shape_{}", shape.kind));
            request.color = "#336699";
            request.size = kSide;

            const auto made = Make(request);

            ASSERT_TRUE(made.has_value()) << made.error().message.c_str();
            EXPECT_EQ(made->path, Format("assets/textures/shape_{}.png", shape.kind));
            EXPECT_EQ(made->kind, AssetKind::Texture);
            const RgbaImage image = Picture(made->path);
            ASSERT_EQ(image.width, kSide);
            ASSERT_EQ(image.height, kSide);
            const Color inside = PixelOf(image, shape.inside);
            EXPECT_TRUE(ColorsEqual(inside, Color(0x33, 0x66, 0x99, 0xff))) << shape.kind.data() << " alpha " << static_cast<int>(inside.a);
            if (shape.outside) {
                EXPECT_EQ(PixelOf(image, *shape.outside).a, 0) << shape.kind.data();
            }
        }
    }

    TEST_F(AssetMakeTest, TheSameRequestGivesTheSameBytes) {
        for (const StringView kind : {"star", "hit"}) {
            const auto first = Make(Request(kind, Format("{}_a", kind)));
            const auto second = Make(Request(kind, Format("{}_b", kind)));
            ASSERT_TRUE(first.has_value() && second.has_value());

            EXPECT_EQ(ReadFile(_dir / first->path), ReadFile(_dir / second->path)) << kind.data();
        }
    }

    TEST_F(AssetMakeTest, ASoundIsAMonoWavOfTheAskedLengthThatStartsAndEndsSilent) {
        constexpr double kSeconds = 0.25;
        for (const StringView kind : kSounds) {
            AssetMakeRequest request = Request(kind, kind);
            request.seconds = kSeconds;

            const auto made = Make(request);

            ASSERT_TRUE(made.has_value()) << made.error().message.c_str();
            EXPECT_EQ(made->path, Format("assets/sounds/{}.wav", kind));
            EXPECT_EQ(made->kind, AssetKind::Sound);
            const auto sound = DecodeWav(ReadFileBytes(_dir / made->path));
            ASSERT_TRUE(sound.has_value()) << sound.error().c_str();
            EXPECT_EQ(sound->format, (AudioFormat{kMakeSampleRate, 1}));
            ASSERT_EQ(sound->GetFrameCount(), static_cast<size_t>(std::llround(kSeconds * kMakeSampleRate)));
            const float loudest = std::abs(*eastl::max_element(sound->samples.begin(), sound->samples.end(), [](float a, float b) { return std::abs(a) < std::abs(b); }));
            EXPECT_GT(loudest, 0.2f) << kind.data();
            EXPECT_NEAR(sound->samples.front(), 0.0f, 0.01f) << kind.data();
            EXPECT_NEAR(sound->samples.back(), 0.0f, 0.01f) << kind.data();
        }
    }

    TEST_F(AssetMakeTest, ASpriteNameMakesAnEntryOfTheWholePicture) {
        AssetMakeRequest request = Request("circle", "ball");
        request.folder = "assets/made";
        request.sprite = "ball";

        const auto made = Make(request);

        ASSERT_TRUE(made.has_value()) << made.error().message.c_str();
        EXPECT_TRUE(made->savedLibrary);
        EXPECT_EQ(_saves, 1);
        const SpriteEntry* const entry = _library.GetSprite("ball"_intern);
        ASSERT_NE(entry, nullptr);
        EXPECT_EQ(entry->texturePath.ToStringView(), "assets/made/ball.png");
    }

    TEST_F(AssetMakeTest, AHeightMapIsFlatAtTheLowestSampleOfTheAskedSide) {
        AssetMakeRequest small = Request("HeightMap", "plain");
        small.size = 65;

        const auto made = Make(small);
        const auto byDefault = Make(Request("heightmap", "wide"));

        ASSERT_TRUE(made.has_value()) << made.error().message.c_str();
        ASSERT_TRUE(byDefault.has_value()) << byDefault.error().message.c_str();
        EXPECT_EQ(made->path, "assets/terrain/plain.r16");
        EXPECT_EQ(made->kind, AssetKind::HeightMap);
        EXPECT_EQ(made->width, 65);
        EXPECT_EQ(made->height, 65);
        EXPECT_EQ(ReadFileBytes(_dir / "assets/terrain/plain.r16"), Vector<uint8_t>(size_t{65} * 65 * 2, 0));
        EXPECT_EQ(byDefault->width, kDefaultMakeSamples);
        EXPECT_EQ(_saves, 0);
    }

    TEST_F(AssetMakeTest, AHeightMapTakesNoMemberOfAnotherSortAndOnlyASideOfAHeightField) {
        const auto refusal = [this](const AssetMakeRequest& request) {
            const auto made = Make(request);
            return made ? String() : made.error().message;
        };
        const auto sized = [&refusal](int64_t size) {
            AssetMakeRequest request = Request("heightmap", "a");
            request.size = size;
            return refusal(request);
        };

        for (const int64_t size : {int64_t{0}, int64_t{2}, int64_t{256}, int64_t{8193}, int64_t{-255}, (int64_t{1} << 32) + 3}) {
            EXPECT_NE(sized(size).find("2^m + 1"), String::npos) << size;
        }
        AssetMakeRequest colored = Request("heightmap", "a");
        colored.color = "#ffffff";
        AssetMakeRequest sprited = Request("heightmap", "a");
        sprited.sprite = "a";
        AssetMakeRequest pitched = Request("heightmap", "a");
        pitched.pitch = 440.0;
        AssetMakeRequest timed = Request("heightmap", "a");
        timed.seconds = 1.0;
        EXPECT_NE(refusal(colored).find("'color'"), String::npos);
        EXPECT_NE(refusal(sprited).find("'sprite'"), String::npos);
        EXPECT_NE(refusal(pitched).find("'pitch'"), String::npos);
        EXPECT_NE(refusal(timed).find("'seconds'"), String::npos);
        EXPECT_FALSE(PathExists(_dir / "assets/terrain/a.r16"));
    }

    TEST_F(AssetMakeTest, ARefusedRequestWritesNothing) {
        ASSERT_TRUE(Make(Request("circle", "taken")).has_value());
        const String before = ReadFile(_dir / "assets/textures/taken.png");

        const auto refusal = [this](const AssetMakeRequest& request) {
            const auto made = Make(request);
            return made ? Optional<AssetImportCode>() : Optional<AssetImportCode>(made.error().code);
        };

        EXPECT_EQ(refusal(Request("square", "Taken")), AssetImportCode::AssetExists);
        EXPECT_EQ(refusal(Request("hexagon", "a")), AssetImportCode::InvalidParams);
        EXPECT_EQ(refusal(Request("circle", "")), AssetImportCode::InvalidParams);
        EXPECT_EQ(refusal(Request("circle", "../a")), AssetImportCode::InvalidParams);

        AssetMakeRequest pictureWithPitch = Request("circle", "a");
        pictureWithPitch.pitch = 440.0;
        EXPECT_EQ(refusal(pictureWithPitch), AssetImportCode::InvalidParams);
        AssetMakeRequest soundWithColor = Request("beep", "a");
        soundWithColor.color = "#ffffff";
        EXPECT_EQ(refusal(soundWithColor), AssetImportCode::InvalidParams);
        AssetMakeRequest soundWithSprite = Request("beep", "a");
        soundWithSprite.sprite = "a";
        EXPECT_EQ(refusal(soundWithSprite), AssetImportCode::InvalidParams);
        AssetMakeRequest badColor = Request("circle", "a");
        badColor.color = "red";
        EXPECT_EQ(refusal(badColor), AssetImportCode::InvalidParams);
        AssetMakeRequest tooBig = Request("circle", "a");
        tooBig.size = kMaxMakeSize + 1;
        EXPECT_EQ(refusal(tooBig), AssetImportCode::InvalidParams);
        AssetMakeRequest endless = Request("beep", "a");
        endless.seconds = kMaxMakeSeconds * 2.0;
        EXPECT_EQ(refusal(endless), AssetImportCode::InvalidParams);

        EXPECT_FALSE(PathExists(_dir / "assets/textures/a.png"));
        EXPECT_FALSE(PathExists(_dir / "assets/sounds/a.wav"));
        EXPECT_EQ(ReadFile(_dir / "assets/textures/taken.png"), before);
    }

}  // namespace BECore::Tests
