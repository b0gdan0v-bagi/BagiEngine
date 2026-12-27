#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Fuzz/FuzzFontSeeds.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using Fuzz::FontSeed;
        using Fuzz::FuzzBytes;
        using Fuzz::MakeFontSeed;
        using Fuzz::PutFontU16;

        constexpr float kSize = 32.0f;
        // Of the seed's character map: the subtable, and in it the first of the range offsets of its four segments
        constexpr size_t kSubtable = 12;
        constexpr size_t kRangeOffsets = kSubtable + 16 + 6 * 4;

        /// Why the file is refused, empty when it is accepted
        String Refusal(FuzzBytes bytes) {
            const auto checked = CheckFontData(Span<uint8_t>(bytes.data(), bytes.size()));
            return checked ? String() : String(checked.error());
        }

        void ExpectRefused(const FuzzBytes& bytes, StringView reason) {
            const String refusal = Refusal(bytes);
            EXPECT_NE(refusal.find(reason.data(), 0, reason.size()), String::npos) << "the answer was '" << refusal.c_str() << "', not '" << String(reason).c_str() << "'";
            const auto font = Font::CreateFromMemory("seed"_intern, bytes);
            EXPECT_EQ(font->GetState(), ResourceState::Failed);
        }

        FuzzBytes Triangle() {
            return Fuzz::MakeSimpleGlyph({{{0, 0}, {300, 700}, {600, 0}}});
        }

    }  // namespace

    class FontCheckTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(FontCheckTest, ASmallFontLoadsAndDrawsItsSimpleAndCompositeGlyphs) {
        const auto font = Font::CreateFromMemory("seed"_intern, MakeFontSeed().Build());

        ASSERT_EQ(font->GetState(), ResourceState::Loaded);
        EXPECT_EQ(font->FindGlyph(U'A'), 1u);
        EXPECT_EQ(font->FindGlyph(U'B'), 3u);
        EXPECT_GT(font->GetAdvance(1, kSize), 0.0f);
        const GlyphBitmap simple = font->RasterizeGlyph(1, kSize);
        const GlyphBitmap composite = font->RasterizeGlyph(3, kSize);
        ASSERT_FALSE(simple.coverage.empty());
        ASSERT_FALSE(composite.coverage.empty());
        EXPECT_GT(*std::max_element(composite.coverage.begin(), composite.coverage.end()), 200);
    }

    TEST_F(FontCheckTest, TheFirstFontOfACollectionLoads) {
        const auto font = Font::CreateFromMemory("seed"_intern, MakeFontSeed().BuildCollection());

        ASSERT_EQ(font->GetState(), ResourceState::Loaded);
        EXPECT_EQ(font->FindGlyph(U'A'), 1u);
    }

    TEST_F(FontCheckTest, EveryFontOfTheEngineIsAccepted) {
        const FileSystem& files = CoreManager::GetFileSystem();
        const StringView extensions[] = {".ttf", ".otf"};
        const auto fonts = files.EnumerateFiles("assets"_intern, Span<const StringView>(extensions));

        ASSERT_FALSE(fonts.empty());
        for (const PoolString& path : fonts) {
            const auto bytes = ReadFileBytes(files.ResolvePath(path.ToStringView()));
            ASSERT_TRUE(bytes) << path.CStr();
            EXPECT_EQ(Refusal(*bytes), String()) << path.CStr();
        }
    }

    TEST_F(FontCheckTest, ACutFileIsRefused) {
        const FuzzBytes font = MakeFontSeed().Build();

        ExpectRefused(FuzzBytes(font.begin(), font.begin() + 1), "too short");
        ExpectRefused(FuzzBytes(font.begin(), font.begin() + 12), "table directory");
    }

    TEST_F(FontCheckTest, ATablePastTheEndOfTheFileIsRefused) {
        FuzzBytes font = MakeFontSeed().Build();
        // The length of the first record of the directory, which is that of 'cmap'
        Fuzz::PutFontU32(font, 12 + 12, 0x10000);

        ExpectRefused(font, "'cmap'");
    }

    TEST_F(FontCheckTest, MetricsShorterThanTheGlyphsAreRefused) {
        FontSeed seed = MakeFontSeed();
        seed.hmtx.resize(seed.hmtx.size() - 4);

        ExpectRefused(seed.Build(), "'hmtx'");
    }

    TEST_F(FontCheckTest, NoUnitsPerEmAreRefused) {
        FontSeed seed = MakeFontSeed();
        PutFontU16(seed.head, 18, 0);

        ExpectRefused(seed.Build(), "units per em");
    }

    TEST_F(FontCheckTest, ARangeOffsetPastTheCharacterMapIsRefused) {
        FontSeed seed = MakeFontSeed();
        PutFontU16(seed.cmap, kRangeOffsets, 0x4000);

        ExpectRefused(seed.Build(), "points outside");
    }

    TEST_F(FontCheckTest, WrongSearchFieldsOfTheCharacterMapAreRewritten) {
        FontSeed seed = MakeFontSeed();
        PutFontU16(seed.cmap, kSubtable + 8, 0xFFFE);
        PutFontU16(seed.cmap, kSubtable + 10, 0xFFFF);
        PutFontU16(seed.cmap, kSubtable + 12, 0xFFFE);

        const auto font = Font::CreateFromMemory("seed"_intern, seed.Build());

        ASSERT_EQ(font->GetState(), ResourceState::Loaded);
        EXPECT_EQ(font->FindGlyph(U' '), 2u);
        EXPECT_EQ(font->FindGlyph(U'A'), 1u);
        EXPECT_EQ(font->FindGlyph(U'B'), 3u);
    }

    TEST_F(FontCheckTest, ACodeMappedToAGlyphTheFontDoesNotHaveIsNotdef) {
        FontSeed seed = MakeFontSeed();
        seed.cmap = Fuzz::MakeSegmentCharacterMap({{'A', 'A', 1}, {'Z', 'Z', 2000}});

        const auto font = Font::CreateFromMemory("seed"_intern, seed.Build());

        ASSERT_EQ(font->GetState(), ResourceState::Loaded);
        EXPECT_EQ(font->FindGlyph(U'Z'), 0u);
        EXPECT_EQ(font->GetAdvance(2000, kSize), font->GetAdvance(0, kSize));
        EXPECT_EQ(font->RasterizeGlyph(2000, kSize).coverage.size(), font->RasterizeGlyph(0, kSize).coverage.size());
    }

    TEST_F(FontCheckTest, ACodePointPastUnicodeHasNoGlyph) {
        const auto font = Font::CreateFromMemory("seed"_intern, MakeFontSeed().Build());

        ASSERT_EQ(font->GetState(), ResourceState::Loaded);
        EXPECT_EQ(font->FindGlyph(static_cast<char32_t>(0xFFFFFF00u)), 0u);
    }

    TEST_F(FontCheckTest, AGlyphHeaderThatNamesAHugeBoxDrawsNothing) {
        FontSeed seed = MakeFontSeed();
        PutFontU16(seed.head, 18, 16);
        Vector<uint8_t> glyph = Triangle();
        PutFontU16(glyph, 6, 0x7FFF);
        seed.SetGlyphs({glyph});

        const auto font = Font::CreateFromMemory("seed"_intern, seed.Build());

        ASSERT_EQ(font->GetState(), ResourceState::Loaded);
        EXPECT_TRUE(font->GetGlyphBox(0, kSize).Empty());
    }

}  // namespace BECore::Tests
