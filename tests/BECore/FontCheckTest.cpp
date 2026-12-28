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
        using Fuzz::MakeClassPositioningTable;
        using Fuzz::MakeCompositeGlyph;
        using Fuzz::MakeFontSeed;
        using Fuzz::MakeKernTable;
        using Fuzz::MakeNameTable;
        using Fuzz::MakePairPositioningTable;
        using Fuzz::MakeSimpleGlyph;
        using Fuzz::PutFontU16;
        using Fuzz::PutFontU32;

        constexpr float kSize = 32.0f;
        // The units per em of the seed: at this size a kerning value reads as the font has it
        constexpr float kUnitSize = 1000.0f;
        // Of the seed's kerning tables: the values of the pair 'A', 'B' (the glyphs 1 and 3)
        constexpr int16_t kKern = -100;
        constexpr int16_t kPositioning = -70;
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

        /// A glyph of @p points that all lie at the origin, two bytes for each 256 of them
        FuzzBytes ManyPointGlyph(uint32_t points) {
            constexpr uint32_t kFlagRun = 256;
            constexpr uint8_t kRepeatedPoint = 0x01 | 0x08 | 0x10 | 0x20;  // on the curve, repeated, where the one before it is
            FuzzBytes glyph(14, uint8_t{0});                               // the header, one contour end and no instructions
            PutFontU16(glyph, 0, 1);
            PutFontU16(glyph, 10, static_cast<uint16_t>(points - 1));
            for (uint32_t left = points; left > 0;) {
                const uint32_t run = std::min(left, kFlagRun);
                glyph.push_back(kRepeatedPoint);
                glyph.push_back(static_cast<uint8_t>(run - 1));
                left -= run;
            }
            return glyph;
        }

        /// The seed with a `kern` table, a `GPOS` table and a family name
        FontSeed MakeKernedSeed() {
            FontSeed seed = MakeFontSeed();
            seed.kern = MakeKernTable(1, 3, kKern);
            seed.gpos = MakePairPositioningTable(1, 3, kPositioning);
            seed.name = MakeNameTable("Seed");
            return seed;
        }

        IntrusivePtr<Font> Load(const FontSeed& seed) {
            auto font = Font::CreateFromMemory("seed"_intern, seed.Build());
            EXPECT_EQ(font->GetState(), ResourceState::Loaded);
            return font;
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
        Vector<uint8_t> glyph = MakeSimpleGlyph({{{0, 0}, {8, 16}, {16, 0}}});
        PutFontU16(glyph, 6, 0x7FFF);
        seed.SetGlyphs({glyph});

        const auto font = Font::CreateFromMemory("seed"_intern, seed.Build());

        ASSERT_EQ(font->GetState(), ResourceState::Loaded);
        EXPECT_TRUE(font->GetGlyphBox(0, kSize).Empty());
    }

    // The header of a glyph names its box, and the parser cuts every curve into pieces by where the points really are
    TEST_F(FontCheckTest, AGlyphLargerThanAGlyphCanBeIsRefused) {
        constexpr int16_t kMaxSize = static_cast<int16_t>(kMaxGlyphEms * 1000);  // the seed has 1000 units per em
        constexpr int16_t kHalf = kMaxSize / 2;
        const auto spanning = [](int16_t left, int16_t right) { return MakeSimpleGlyph({{{left, 0}, {right, 700, false}, {0, 0}}}); };

        EXPECT_EQ(Refusal(WithGlyphs({spanning(-kHalf, kHalf)})), String());
        ExpectRefused(WithGlyphs({spanning(-kHalf, kHalf + 1)}), "larger than a glyph can be");
        // Where a part is moved to does not count
        EXPECT_EQ(Refusal(WithGlyphs({Triangle(), MakeCompositeGlyph({{0, kMaxSize, 0}})})), String());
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

        // A part that draws nothing is still a step of the parser
        Vector<FuzzBytes> empty{FuzzBytes()};
        for (uint16_t level = 0; level < 7; ++level) {
            empty.push_back(MakeCompositeGlyph(Vector<FontSeedComponent>(8, FontSeedComponent{level, 0, 0})));
        }
        ExpectRefused(WithGlyphs(empty), "too large");
    }

    // A small file, whose one glyph would take seconds and hundreds of MB to draw
    TEST_F(FontCheckTest, AGlyphOfTooManyPointsIsRefused) {
        const Vector<FontSeedComponent> eight(8, FontSeedComponent{0, 0, 0});

        EXPECT_EQ(Refusal(WithGlyphs({ManyPointGlyph(8000), MakeCompositeGlyph({{0, 0, 0}, {0, 0, 0}})})), String());
        ExpectRefused(WithGlyphs({ManyPointGlyph(65535)}), "too many points");
        ExpectRefused(WithGlyphs({ManyPointGlyph(20000), MakeCompositeGlyph(eight)}), "too many points");
        ExpectRefused(WithGlyphs({ManyPointGlyph(4000), MakeCompositeGlyph(eight)}), "too large");
    }

    TEST_F(FontCheckTest, GlyphsOfTooManyPointsTogetherAreRefused) {
        // Each glyph is within its own limit; the offsets are long, since short ones end at 128 KB of outlines
        constexpr uint32_t kGlyphs = 2200;
        const FuzzBytes glyph = ManyPointGlyph(16000);
        FontSeed seed = MakeFontSeed();
        seed.SetGlyphs(Vector<FuzzBytes>(kGlyphs));
        PutFontU16(seed.head, 50, 1);
        seed.loca.assign(size_t{4} * (kGlyphs + 1), uint8_t{0});
        for (uint32_t i = 0; i < kGlyphs; ++i) {
            seed.glyf.insert(seed.glyf.end(), glyph.begin(), glyph.end());
            PutFontU32(seed.loca, size_t{4} * (i + 1), static_cast<uint32_t>(seed.glyf.size()));
        }

        const String refusal = Refusal(seed.Build());

        EXPECT_NE(refusal.find("together"), String::npos) << refusal.c_str();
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

    TEST_F(FontCheckTest, ASoundFontKernsByItsPositioningTableAndNamesItself) {
        FontSeed seed = MakeKernedSeed();

        EXPECT_EQ(Load(seed)->GetKerning(1, 3, kUnitSize), kPositioning);
        EXPECT_EQ(Load(seed)->GetFamilyName(), "Seed");
        seed.gpos = MakeClassPositioningTable(1, 3, kPositioning);
        EXPECT_EQ(Load(seed)->GetKerning(1, 3, kUnitSize), kPositioning);
        seed.gpos.clear();
        EXPECT_EQ(Load(seed)->GetKerning(1, 3, kUnitSize), kKern);
    }

    TEST_F(FontCheckTest, APositioningTableThatPointsPastItselfIsOffAndTheKernTableKerns) {
        constexpr size_t kLookupOffset = 12;
        constexpr size_t kPairSetOffset = 32;
        constexpr size_t kClassCount = 34;
        FontSeed seed = MakeKernedSeed();
        const auto expectKernTable = [&seed] {
            const auto font = Load(seed);
            EXPECT_EQ(font->GetKerning(1, 3, kUnitSize), kKern);
            EXPECT_FALSE(font->RasterizeGlyph(1, kSize).coverage.empty());
        };

        PutFontU16(seed.gpos, kLookupOffset, 0x7FFF);
        expectKernTable();
        seed.gpos = MakePairPositioningTable(1, 3, kPositioning);
        PutFontU16(seed.gpos, kPairSetOffset, 0x7FFF);
        expectKernTable();
        seed.gpos = MakeClassPositioningTable(1, 3, kPositioning);
        PutFontU16(seed.gpos, kClassCount, 0x7FFF);
        expectKernTable();
    }

    // Thousands of lookups that are all walked for every pair of glyphs
    TEST_F(FontCheckTest, APositioningTableTooLongToWalkIsOff) {
        constexpr uint16_t kLookups = 5000;
        FontSeed seed = MakeKernedSeed();
        seed.gpos.resize(12 + size_t{2} * kLookups + 6, uint8_t{0});
        PutFontU16(seed.gpos, 10, kLookups);
        for (size_t i = 0; i < kLookups; ++i) {
            PutFontU16(seed.gpos, 12 + 2 * i, static_cast<uint16_t>(2 + 2 * kLookups));
        }

        EXPECT_EQ(Load(seed)->GetKerning(1, 3, kUnitSize), kKern);
    }

    TEST_F(FontCheckTest, AKernTableWithMorePairsThanItHoldsDoesNotKern) {
        FontSeed seed = MakeKernedSeed();
        seed.gpos.clear();
        PutFontU16(seed.kern, 10, 0x7FFF);

        EXPECT_EQ(Load(seed)->GetKerning(1, 3, kUnitSize), 0.0f);
    }

    TEST_F(FontCheckTest, ANameTableWithAStringPastItselfNamesNothing) {
        FontSeed seed = MakeKernedSeed();
        PutFontU16(seed.name, 6 + 8, 0x7FFF);

        const auto font = Load(seed);

        EXPECT_EQ(font->GetFamilyName(), "");
        EXPECT_EQ(font->GetKerning(1, 3, kUnitSize), kPositioning);
    }

    TEST_F(FontCheckTest, AnOptionalTableOutsideTheFileIsOffAndNoRefusal) {
        FuzzBytes font = MakeKernedSeed().Build();
        // The length of the first record of the directory, which is that of 'GPOS'
        Fuzz::PutFontU32(font, 12 + 12, 0x10000);

        const auto loaded = Font::CreateFromMemory("seed"_intern, font);

        ASSERT_EQ(loaded->GetState(), ResourceState::Loaded);
        EXPECT_EQ(loaded->GetKerning(1, 3, kUnitSize), kKern);
    }

    TEST_F(FontCheckTest, TheShippedFontsKernByTheirTables) {
        struct Case {
            const char* path;
            float pair;  // of 'A' and 'V'
        };
        // Inter keeps its kerning in extension lookups, which the parser does not read
        for (const auto& [path, pair] : {Case{"assets/fonts/PT_Sans-Web-Regular.ttf", -45.0f}, Case{"assets/fonts/PT_Sans-Web-Bold.ttf", -68.0f}, Case{"assets/fonts/Inter-Regular.ttf", 0.0f}}) {
            auto bytes = ReadFileBytes(CoreManager::GetFileSystem().ResolvePath(path));
            ASSERT_TRUE(bytes) << path;
            const auto tables = CheckFontData(Span<uint8_t>(bytes->data(), bytes->size()));
            ASSERT_TRUE(tables) << path;
            EXPECT_TRUE(tables->gpos) << path;
            EXPECT_TRUE(tables->name) << path;
            const auto font = Font::CreateFromMemory("shipped"_intern, *bytes);
            EXPECT_EQ(font->GetKerning(font->FindGlyph(U'A'), font->FindGlyph(U'V'), kUnitSize), pair) << path;
        }
    }

}  // namespace BECore::Tests
