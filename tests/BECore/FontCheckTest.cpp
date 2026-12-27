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
        using Fuzz::FontSeedComponent;
        using Fuzz::FuzzBytes;
        using Fuzz::MakeCompositeGlyph;
        using Fuzz::MakeFontSeed;
        using Fuzz::MakeSimpleGlyph;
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

        FuzzBytes WithGlyphs(const Vector<FuzzBytes>& glyphs) {
            FontSeed seed = MakeFontSeed();
            seed.SetGlyphs(glyphs);
            return seed.Build();
        }

        FuzzBytes Triangle() {
            return MakeSimpleGlyph({{{0, 0}, {300, 700}, {600, 0}}});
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

    TEST_F(FontCheckTest, ACompositeOfItselfIsRefused) {
        ExpectRefused(WithGlyphs({MakeCompositeGlyph({{0, 0, 0}})}), "contains itself");
    }

    TEST_F(FontCheckTest, TwoCompositesOfEachOtherAreRefused) {
        ExpectRefused(WithGlyphs({MakeCompositeGlyph({{1, 0, 0}}), MakeCompositeGlyph({{0, 0, 0}})}), "contains itself");
    }

    // A few hundred bytes that would expand to 8^6 triangles
    TEST_F(FontCheckTest, ACompositeThatMultipliesPastTheLimitIsRefused) {
        Vector<FuzzBytes> glyphs{Triangle()};
        for (uint16_t level = 0; level < 6; ++level) {
            glyphs.push_back(MakeCompositeGlyph(Vector<FontSeedComponent>(8, FontSeedComponent{level, 0, 0})));
        }

        ExpectRefused(WithGlyphs(glyphs), "too large");
    }

    TEST_F(FontCheckTest, ACompositeNestedTooDeeplyIsRefusedInAnyOrderOfTheGlyphs) {
        constexpr uint16_t kDepth = 40;
        Vector<FuzzBytes> bottomUp{Triangle()};
        Vector<FuzzBytes> topDown;
        for (uint16_t i = 0; i < kDepth; ++i) {
            bottomUp.push_back(MakeCompositeGlyph({{i, 0, 0}}));
            topDown.push_back(MakeCompositeGlyph({{static_cast<uint16_t>(i + 1), 0, 0}}));
        }
        topDown.push_back(Triangle());

        ExpectRefused(WithGlyphs(bottomUp), "too deeply");
        ExpectRefused(WithGlyphs(topDown), "too deeply");
    }

    TEST_F(FontCheckTest, AComponentThatIsNoGlyphOfTheFontIsRefused) {
        ExpectRefused(WithGlyphs({MakeCompositeGlyph({{7, 0, 0}})}), "does not have");
    }

    TEST_F(FontCheckTest, AFlagRepeatPastTheEndOfTheGlyphIsRefused) {
        FuzzBytes glyph = Triangle();
        // The header, one contour end and the instruction length, then two flags: the second asks for a repeat count that the glyph does not hold
        glyph.resize(10 + 2 + 2);
        glyph.push_back(0x01);
        glyph.push_back(0x01 | 0x08);

        ExpectRefused(WithGlyphs({glyph}), "flags");
    }

    TEST_F(FontCheckTest, ContourEndsThatGoBackAreRefused) {
        FuzzBytes glyph = MakeSimpleGlyph({{{0, 0}, {300, 700}, {600, 0}}, {{100, 100}, {200, 100}, {200, 200}}});
        PutFontU16(glyph, 12, 1);

        ExpectRefused(WithGlyphs({glyph}), "do not follow each other");
    }

    // Shipped system fonts end a glyph so; the parser would read past its points, so the point is put on the curve
    TEST_F(FontCheckTest, ALastContourOfOnePointOffTheCurveIsPutOnIt) {
        FuzzBytes font = WithGlyphs({MakeSimpleGlyph({{{0, 0}, {300, 700}, {600, 0}}, {{100, 100, false}}})});
        const FuzzBytes original = font;

        ASSERT_TRUE(CheckFontData(Span<uint8_t>(font.data(), font.size())));

        EXPECT_NE(font, original);
        const auto loaded = Font::CreateFromMemory("seed"_intern, original);
        ASSERT_EQ(loaded->GetState(), ResourceState::Loaded);
        EXPECT_FALSE(loaded->RasterizeGlyph(0, kSize).coverage.empty());
    }

    TEST_F(FontCheckTest, CoordinatesCutShortAreRefused) {
        FuzzBytes glyph = Triangle();
        glyph.resize(glyph.size() - 2);

        ExpectRefused(WithGlyphs({glyph}), "coordinates");
    }

    TEST_F(FontCheckTest, ALocationPastTheOutlinesIsRefused) {
        FontSeed seed = MakeFontSeed();
        PutFontU16(seed.loca, seed.loca.size() - 2, 0x7FFF);

        ExpectRefused(seed.Build(), "'loca'");
    }

}  // namespace BECore::Tests
