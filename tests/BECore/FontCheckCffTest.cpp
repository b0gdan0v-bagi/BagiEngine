#include <BECore/Text/Font.h>
#include <BECore/Text/FontCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Fuzz/FuzzFontSeeds.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using Fuzz::AppendCharstringNumber;
        using Fuzz::CffSeed;
        using Fuzz::FontSeed;
        using Fuzz::FuzzBytes;
        using Fuzz::MakeCffGlyphs;
        using Fuzz::MakeCharstring;
        using Fuzz::MakeFontSeed;

        constexpr float kSize = 32.0f;
        constexpr uint8_t kEndChar = 14;
        constexpr uint8_t kCallSubr = 10;
        constexpr int16_t kFirstSubr = -107;

        FontSeed WithGlyphs(const CffSeed& glyphs) {
            FontSeed seed = MakeFontSeed();
            seed.SetCffGlyphs(glyphs);
            return seed;
        }

        void ExpectDraws(const FuzzBytes& bytes) {
            const auto font = Font::CreateFromMemory("seed"_intern, bytes);
            ASSERT_EQ(font->GetState(), ResourceState::Loaded);
            for (const char32_t letter : {U'A', U'B'}) {
                const GlyphBitmap glyph = font->RasterizeGlyph(font->FindGlyph(letter), kSize);
                ASSERT_FALSE(glyph.coverage.empty());
                EXPECT_GT(*std::max_element(glyph.coverage.begin(), glyph.coverage.end()), 200);
            }
        }

        void ExpectRefused(FuzzBytes bytes, StringView reason) {
            const auto checked = CheckFontData(Span<uint8_t>(bytes.data(), bytes.size()));
            ASSERT_FALSE(checked) << String(reason).c_str();
            const String refusal(checked.error());
            EXPECT_NE(refusal.find(reason.data(), 0, reason.size()), String::npos) << "the answer was '" << refusal.c_str() << "', not '" << String(reason).c_str() << "'";
        }

    }  // namespace

    class FontCheckCffTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(FontCheckCffTest, ASmallFontLoadsAndDrawsThroughItsSubroutines) {
        ExpectDraws(WithGlyphs(MakeCffGlyphs()).Build());
    }

    TEST_F(FontCheckCffTest, ACidFontDrawsWithTheSubroutinesOfItsFontDictionary) {
        CffSeed glyphs = MakeCffGlyphs();
        glyphs.glyphDicts = {0, 0, 0, 0};

        ExpectDraws(WithGlyphs(glyphs).Build());
    }

    TEST_F(FontCheckCffTest, AnIndexPastTheTableIsRefused) {
        FontSeed seed = WithGlyphs(MakeCffGlyphs());
        // The local subroutines end the table
        seed.cff.resize(seed.cff.size() - 1);

        ExpectRefused(seed.Build(), "local subroutines");
    }

    // Nine subroutines that each call the next one eight times are 8^9 runs of the last
    TEST_F(FontCheckCffTest, SubroutinesThatMultiplyPastTheBudgetAreRefused) {
        constexpr int16_t kLevels = 9;
        constexpr uint8_t kReturn = 11;
        CffSeed glyphs = MakeCffGlyphs();
        glyphs.localSubrs.clear();
        for (int16_t level = 1; level <= kLevels; ++level) {
            FuzzBytes calls;
            for (int i = 0; i < 8; ++i) {
                AppendCharstringNumber(calls, static_cast<int16_t>(kFirstSubr + level));
                calls.push_back(kCallSubr);
            }
            calls.push_back(kReturn);
            glyphs.localSubrs.push_back(calls);
        }
        glyphs.localSubrs.push_back({kReturn});

        ExpectRefused(WithGlyphs(glyphs).Build(), "too long");
    }

    // The parser gives up at its limit of nested calls, so the glyph is empty and the font usable
    TEST_F(FontCheckCffTest, ASubroutineThatCallsItselfLeavesItsGlyphEmpty) {
        CffSeed glyphs = MakeCffGlyphs();
        glyphs.localSubrs = {MakeCharstring({kFirstSubr}, kCallSubr)};

        const auto font = Font::CreateFromMemory("seed"_intern, WithGlyphs(glyphs).Build());

        ASSERT_EQ(font->GetState(), ResourceState::Loaded);
        EXPECT_TRUE(font->GetGlyphBox(1, kSize).Empty());
    }

    TEST_F(FontCheckCffTest, AFontDictionaryThatIsNotThereIsRefused) {
        CffSeed glyphs = MakeCffGlyphs();
        glyphs.glyphDicts = {0, 7, 0, 0};

        ExpectRefused(WithGlyphs(glyphs).Build(), "font dictionary it does not have");
    }

    TEST_F(FontCheckCffTest, APointPastTheRangeOfTheCoordinatesIsRefused) {
        CffSeed glyphs = MakeCffGlyphs();
        constexpr uint8_t kMoveTo = 21;
        FuzzBytes code = MakeCharstring({30000, 0}, kMoveTo);
        const FuzzBytes again = MakeCharstring({30000, 0}, kMoveTo);
        code.insert(code.end(), again.begin(), again.end());
        code.push_back(kEndChar);
        glyphs.charstrings[0] = code;

        ExpectRefused(WithGlyphs(glyphs).Build(), "coordinates");
    }

}  // namespace BECore::Tests
