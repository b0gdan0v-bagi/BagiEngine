#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontChain.h>
#include <BECore/Text/TextLayout.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Threading/Thread.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TextTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kSize = 20.0f;

        char32_t LastCodePoint(const TextLayoutResult& result) {
            return result.glyphs.empty() ? 0 : result.glyphs.back().codePoint;
        }

        /// The code points of one line, in order
        Vector<char32_t> LineText(const TextLayoutResult& result, size_t line) {
            Vector<char32_t> text;
            const TextLine& textLine = result.lines[line];
            for (uint32_t i = 0; i < textLine.glyphCount; ++i) {
                text.push_back(result.glyphs[textLine.firstGlyph + i].codePoint);
            }
            return text;
        }

        Vector<char32_t> Codes(const char32_t* text) {
            Vector<char32_t> codes;
            for (; *text != 0; ++text) {
                codes.push_back(*text);
            }
            return codes;
        }

        void ExpectSameLayout(const TextLayoutResult& actual, const TextLayoutResult& expected) {
            ASSERT_EQ(actual.glyphs.size(), expected.glyphs.size());
            ASSERT_EQ(actual.lines.size(), expected.lines.size());
            for (size_t i = 0; i < expected.glyphs.size(); ++i) {
                EXPECT_EQ(actual.glyphs[i].codePoint, expected.glyphs[i].codePoint);
                EXPECT_EQ(actual.glyphs[i].glyph, expected.glyphs[i].glyph);
                EXPECT_EQ(actual.glyphs[i].font, expected.glyphs[i].font);
                EXPECT_FLOAT_EQ(actual.glyphs[i].x, expected.glyphs[i].x);
                EXPECT_FLOAT_EQ(actual.glyphs[i].y, expected.glyphs[i].y);
            }
            for (size_t i = 0; i < expected.lines.size(); ++i) {
                EXPECT_EQ(actual.lines[i].firstGlyph, expected.lines[i].firstGlyph);
                EXPECT_EQ(actual.lines[i].glyphCount, expected.lines[i].glyphCount);
                EXPECT_FLOAT_EQ(actual.lines[i].x, expected.lines[i].x);
                EXPECT_FLOAT_EQ(actual.lines[i].width, expected.lines[i].width);
                EXPECT_FLOAT_EQ(actual.lines[i].baseline, expected.lines[i].baseline);
            }
            EXPECT_FLOAT_EQ(actual.width, expected.width);
            EXPECT_FLOAT_EQ(actual.height, expected.height);
            EXPECT_FLOAT_EQ(actual.fontSize, expected.fontSize);
            EXPECT_FLOAT_EQ(actual.lineHeight, expected.lineHeight);
            EXPECT_EQ(actual.truncated, expected.truncated);
            EXPECT_EQ(actual.overflowed, expected.overflowed);
            EXPECT_EQ(actual.fontMask, expected.fontMask);
        }

    }  // namespace

    class TextLayoutTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            font = LoadTestFont();
            ASSERT_TRUE(font);
            ASSERT_EQ(font->GetState(), ResourceState::Loaded);
            options.fontSize = kSize;
        }

        TextLayoutResult Layout(StringView text) const {
            return TextLayout::Layout(*font, text, options);
        }

        /// The width of the text on one line without any limit
        float WidthOf(StringView text) const {
            TextLayoutOptions unlimited;
            unlimited.fontSize = options.fontSize;
            return TextLayout::Layout(*font, text, unlimited).width;
        }

        IntrusivePtr<Font> font;
        TextLayoutOptions options;
    };

    TEST_F(TextLayoutTest, AnEmptyTextHasNoLines) {
        const TextLayoutResult result = Layout("");

        EXPECT_TRUE(result.lines.empty());
        EXPECT_TRUE(result.glyphs.empty());
        EXPECT_FLOAT_EQ(result.width, 0.0f);
        EXPECT_FLOAT_EQ(result.height, 0.0f);
    }

    TEST_F(TextLayoutTest, OneLineIsAsWideAsItsAdvances) {
        const TextLayoutResult result = Layout("Hello");

        ASSERT_EQ(result.lines.size(), 1u);
        ASSERT_EQ(result.glyphs.size(), 5u);
        float expected = 0.0f;
        for (const char32_t codePoint : Codes(U"Hello")) {
            expected += font->GetAdvance(font->FindGlyph(codePoint), kSize);
        }
        EXPECT_NEAR(result.width, expected, 0.01f);
        EXPECT_FLOAT_EQ(result.glyphs[0].x, 0.0f);
        for (size_t i = 1; i < result.glyphs.size(); ++i) {
            EXPECT_GT(result.glyphs[i].x, result.glyphs[i - 1].x);
        }
    }

    TEST_F(TextLayoutTest, TheFirstBaselineIsTheAscentAndTheBoxStartsAtTheTop) {
        const TextLayoutResult result = Layout("Hello");
        const FontVerticalMetrics metrics = font->GetVerticalMetrics(kSize);

        EXPECT_NEAR(result.glyphs[0].y, metrics.ascent, 0.01f);
        EXPECT_NEAR(result.height, metrics.LineHeight(), 0.01f);
        EXPECT_FLOAT_EQ(result.fontSize, kSize);
    }

    TEST_F(TextLayoutTest, ANewlineStartsALine) {
        const TextLayoutResult result = Layout("ab\ncd");

        ASSERT_EQ(result.lines.size(), 2u);
        EXPECT_EQ(LineText(result, 0), Codes(U"ab"));
        EXPECT_EQ(LineText(result, 1), Codes(U"cd"));
        EXPECT_NEAR(At(result.lines, 1).baseline - At(result.lines, 0).baseline, result.lineHeight, 0.01f);
        EXPECT_NEAR(result.height, result.lineHeight * 2.0f, 0.01f);
    }

    TEST_F(TextLayoutTest, ACarriageReturnIsIgnored) {
        const TextLayoutResult unix = Layout("ab\ncd");
        const TextLayoutResult windows = Layout("ab\r\ncd");

        EXPECT_EQ(windows.lines.size(), unix.lines.size());
        EXPECT_EQ(windows.glyphs.size(), unix.glyphs.size());
    }

    TEST_F(TextLayoutTest, ATrailingNewlineLeavesAnEmptyLastLine) {
        const TextLayoutResult result = Layout("ab\n");

        ASSERT_EQ(result.lines.size(), 2u);
        EXPECT_EQ(At(result.lines, 1).glyphCount, 0u);
    }

    TEST_F(TextLayoutTest, BlankLinesInTheMiddleAreKept) {
        const TextLayoutResult result = Layout("a\n\nb");

        ASSERT_EQ(result.lines.size(), 3u);
        EXPECT_EQ(At(result.lines, 1).glyphCount, 0u);
    }

    TEST_F(TextLayoutTest, ATabIsFourSpaces) {
        const float tab = WidthOf("a\tb");
        const float spaces = WidthOf("a    b");

        EXPECT_NEAR(tab, spaces, 0.01f);
    }

    TEST_F(TextLayoutTest, WrapBreaksAtASpaceAndDropsIt) {
        options.maxWidth = WidthOf("aaaa bbbb") * 0.8f;  // "aaaa bbbb" does not fit, "aaaa" does

        const TextLayoutResult result = Layout("aaaa bbbb cccc");

        ASSERT_GE(result.lines.size(), 2u);
        EXPECT_EQ(LineText(result, 0), Codes(U"aaaa"));
        EXPECT_EQ(result.glyphs[At(result.lines, 1).firstGlyph].codePoint, U'b');
        EXPECT_FLOAT_EQ(result.glyphs[At(result.lines, 1).firstGlyph].x, 0.0f);  // no space hangs at the start of the line
        for (const TextLine& line : result.lines) {
            EXPECT_LE(line.width, options.maxWidth + 0.01f);
        }
        EXPECT_FALSE(result.overflowed);
    }

    TEST_F(TextLayoutTest, SeveralSpacesAtABreakAreAllDropped) {
        options.maxWidth = WidthOf("aaaa") * 1.2f;

        const TextLayoutResult result = Layout("aaaa     bbbb");

        ASSERT_EQ(result.lines.size(), 2u);
        EXPECT_EQ(LineText(result, 0), Codes(U"aaaa"));
        EXPECT_EQ(LineText(result, 1), Codes(U"bbbb"));
    }

    TEST_F(TextLayoutTest, AWordWiderThanTheBoxBreaksBetweenCharacters) {
        options.maxWidth = WidthOf("WWW");

        const TextLayoutResult result = Layout("WWWWWWWW");

        ASSERT_GE(result.lines.size(), 3u);
        for (const TextLine& line : result.lines) {
            EXPECT_LE(line.width, options.maxWidth + 0.01f);
            EXPECT_GT(line.glyphCount, 0u);
        }
        EXPECT_EQ(result.glyphs.size(), 8u);
    }

    TEST_F(TextLayoutTest, ABoxNarrowerThanOneGlyphStillMakesProgress) {
        options.maxWidth = 1.0f;

        const TextLayoutResult result = Layout("abc");

        EXPECT_EQ(result.lines.size(), 3u);
        EXPECT_EQ(result.glyphs.size(), 3u);
        EXPECT_TRUE(result.overflowed);
    }

    TEST_F(TextLayoutTest, WithoutWrapALongLineStaysOneLineAndOverflows) {
        options.maxWidth = WidthOf("aaaa");
        options.wrap = false;

        const TextLayoutResult result = Layout("aaaa bbbb cccc");

        ASSERT_EQ(result.lines.size(), 1u);
        EXPECT_GT(result.width, options.maxWidth);
        EXPECT_TRUE(result.overflowed);
        EXPECT_FALSE(result.truncated);
    }

    TEST_F(TextLayoutTest, WithoutAMaxWidthNothingWraps) {
        const TextLayoutResult result = Layout("aaaa bbbb cccc dddd eeee");

        EXPECT_EQ(result.lines.size(), 1u);
        EXPECT_FALSE(result.overflowed);
    }

    TEST_F(TextLayoutTest, AlignmentIsInsideTheBox) {
        options.maxWidth = 200.0f;
        options.align = TextAlign::Left;
        const TextLayoutResult left = Layout("Hi");
        options.align = TextAlign::Center;
        const TextLayoutResult center = Layout("Hi");
        options.align = TextAlign::Right;
        const TextLayoutResult right = Layout("Hi");

        const float width = left.width;
        EXPECT_FLOAT_EQ(At(left.lines, 0).x, 0.0f);
        EXPECT_NEAR(At(center.lines, 0).x, (200.0f - width) * 0.5f, 0.01f);
        EXPECT_NEAR(At(right.lines, 0).x, 200.0f - width, 0.01f);
        EXPECT_NEAR(right.glyphs[0].x, 200.0f - width, 0.01f);
    }

    TEST_F(TextLayoutTest, WithoutABoxAlignmentIsInsideTheWidestLine) {
        options.align = TextAlign::Right;

        const TextLayoutResult result = Layout("a\nabcdef");

        EXPECT_NEAR(At(result.lines, 1).x, 0.0f, 0.01f);
        EXPECT_NEAR(At(result.lines, 0).x, result.width - At(result.lines, 0).width, 0.01f);
    }

    TEST_F(TextLayoutTest, EachLineIsAlignedOnItsOwn) {
        options.maxWidth = 300.0f;
        options.align = TextAlign::Center;

        const TextLayoutResult result = Layout("a\nabcdef");

        EXPECT_GT(At(result.lines, 0).x, At(result.lines, 1).x);
        EXPECT_NEAR(At(result.lines, 0).x + At(result.lines, 0).width * 0.5f, 150.0f, 0.01f);
        EXPECT_NEAR(At(result.lines, 1).x + At(result.lines, 1).width * 0.5f, 150.0f, 0.01f);
    }

    TEST_F(TextLayoutTest, LineSpacingScalesTheLineHeight) {
        const TextLayoutResult normal = Layout("a\nb");
        options.lineSpacing = 1.5f;
        const TextLayoutResult loose = Layout("a\nb");

        EXPECT_NEAR(loose.lineHeight, normal.lineHeight * 1.5f, 0.01f);
        EXPECT_NEAR(loose.height, normal.height * 1.5f, 0.01f);
    }

    TEST_F(TextLayoutTest, CyrillicIsLaidOutWithItsOwnGlyphs) {
        const TextLayoutResult result = Layout("Привет, мир! Ёж");

        ASSERT_EQ(result.lines.size(), 1u);
        for (const PositionedGlyph& glyph : result.glyphs) {
            EXPECT_EQ(glyph.glyph, font->FindGlyph(glyph.codePoint));
            EXPECT_NE(glyph.glyph, 0u);
        }
    }

    TEST_F(TextLayoutTest, ACodePointTheFontLacksUsesTheFallbackGlyph) {
        const TextLayoutResult result = Layout("a\xE4\xB8\xAD"
                                               "b");  // a, U+4E2D, b

        ASSERT_EQ(result.glyphs.size(), 3u);
        EXPECT_EQ(result.glyphs[1].codePoint, 0x4E2Du);
        EXPECT_EQ(result.glyphs[1].glyph, font->ResolveGlyph(0x4E2D));
        EXPECT_NE(result.glyphs[1].glyph, 0u);
    }

    TEST_F(TextLayoutTest, DamagedUtf8DoesNotStopTheLayout) {
        const TextLayoutResult result = Layout(StringView("a\xD0z", 3));

        EXPECT_EQ(result.glyphs.size(), 3u);
    }

    TEST_F(TextLayoutTest, ClipKeepsAllTheTextAndSaysItOverflows) {
        options.maxWidth = WidthOf("aaaa");
        options.wrap = false;
        options.overflow = TextOverflow::Clip;

        const TextLayoutResult result = Layout("aaaa bbbb");

        EXPECT_EQ(result.glyphs.size(), 9u);
        EXPECT_TRUE(result.overflowed);
        EXPECT_FALSE(result.truncated);
    }

    TEST_F(TextLayoutTest, EllipsisCutsALineThatIsTooWide) {
        options.maxWidth = WidthOf("aaaa bb");
        options.wrap = false;
        options.overflow = TextOverflow::Ellipsis;

        const TextLayoutResult result = Layout("aaaa bbbb cccc dddd");

        ASSERT_EQ(result.lines.size(), 1u);
        EXPECT_TRUE(result.truncated);
        EXPECT_EQ(LastCodePoint(result), kEllipsis);
        EXPECT_LE(result.width, options.maxWidth + 0.01f);
        EXPECT_FALSE(result.overflowed);
    }

    TEST_F(TextLayoutTest, EllipsisLeavesATextThatFitsAlone) {
        options.maxWidth = 500.0f;
        options.overflow = TextOverflow::Ellipsis;

        const TextLayoutResult result = Layout("short");

        EXPECT_FALSE(result.truncated);
        EXPECT_EQ(result.glyphs.size(), 5u);
    }

    TEST_F(TextLayoutTest, EllipsisDoesNotLeaveASpaceBeforeIt) {
        options.maxWidth = WidthOf("aaaa b");
        options.wrap = false;
        options.overflow = TextOverflow::Ellipsis;

        const TextLayoutResult result = Layout("aaaa bbbb");

        ASSERT_GE(result.glyphs.size(), 2u);
        EXPECT_NE(result.glyphs[result.glyphs.size() - 2].codePoint, U' ');
    }

    TEST_F(TextLayoutTest, EllipsisKeepsTheLinesThatFitTheHeightAndEndsTheLastOne) {
        options.maxWidth = WidthOf("aaaa bbbb");
        options.overflow = TextOverflow::Ellipsis;
        options.maxHeight = font->GetVerticalMetrics(kSize).LineHeight() * 2.2f;  // two lines

        const TextLayoutResult result = Layout("aaaa bbbb cccc dddd eeee ffff");

        ASSERT_EQ(result.lines.size(), 2u);
        EXPECT_TRUE(result.truncated);
        EXPECT_EQ(LastCodePoint(result), kEllipsis);
        EXPECT_LE(result.height, options.maxHeight + 0.01f);
        EXPECT_LE(At(result.lines, 1).width, options.maxWidth + 0.01f);
    }

    TEST_F(TextLayoutTest, EllipsisKeepsAtLeastOneLineInAShortBox) {
        options.maxWidth = WidthOf("aaaa");
        options.overflow = TextOverflow::Ellipsis;
        options.maxHeight = 1.0f;

        const TextLayoutResult result = Layout("aaaa bbbb");

        EXPECT_EQ(result.lines.size(), 1u);
        EXPECT_TRUE(result.truncated);
    }

    TEST_F(TextLayoutTest, AutoFitShrinksUntilTheTextFits) {
        options.fontSize = 40.0f;
        options.maxWidth = WidthOf("Hello, world") * 0.5f;  // at size 40 the text is twice too wide
        options.wrap = false;
        options.overflow = TextOverflow::AutoFit;
        options.minFontSize = 6.0f;

        const TextLayoutResult result = Layout("Hello, world");

        EXPECT_LT(result.fontSize, 40.0f);
        EXPECT_GE(result.fontSize, 6.0f);
        EXPECT_LE(result.width, options.maxWidth + 0.01f);
        EXPECT_FALSE(result.truncated);
        EXPECT_FALSE(result.overflowed);
    }

    TEST_F(TextLayoutTest, AutoFitPicksTheLargestWholeSizeThatFits) {
        options.fontSize = 40.0f;
        options.wrap = false;
        options.overflow = TextOverflow::AutoFit;
        options.minFontSize = 6.0f;
        options.maxWidth = WidthOf("Hello, world") * 0.5f;

        const TextLayoutResult result = Layout("Hello, world");

        // One pixel more would not fit
        TextLayoutOptions bigger = options;
        bigger.fontSize = result.fontSize + 1.0f;
        bigger.overflow = TextOverflow::Clip;
        EXPECT_TRUE(TextLayout::Layout(*font, "Hello, world", bigger).overflowed);
        EXPECT_FLOAT_EQ(result.fontSize, std::floor(result.fontSize));
    }

    TEST_F(TextLayoutTest, AutoFitNeverShrinksBelowOnePixel) {
        options.fontSize = 40.0f;
        options.maxWidth = 0.5f;  // nothing fits, not even at 1 px
        options.wrap = false;
        options.overflow = TextOverflow::AutoFit;

        for (const float minFontSize : {0.0f, -5.0f}) {
            options.minFontSize = minFontSize;
            EXPECT_FLOAT_EQ(Layout("Hello, world").fontSize, 1.0f) << minFontSize;
        }
    }

    TEST_F(TextLayoutTest, AutoFitLeavesATextThatFitsAtItsSize) {
        options.fontSize = 24.0f;
        options.maxWidth = 800.0f;
        options.overflow = TextOverflow::AutoFit;

        const TextLayoutResult result = Layout("fits");

        EXPECT_FLOAT_EQ(result.fontSize, 24.0f);
    }

    TEST_F(TextLayoutTest, AutoFitAlsoShrinksForTheHeight) {
        options.fontSize = 40.0f;
        options.maxWidth = 120.0f;
        options.maxHeight = 60.0f;
        options.overflow = TextOverflow::AutoFit;
        options.minFontSize = 6.0f;

        const TextLayoutResult result = Layout("one two three four five six seven");

        EXPECT_LT(result.fontSize, 40.0f);
        EXPECT_LE(result.height, 60.0f + 0.01f);
        EXPECT_LE(result.width, 120.0f + 0.01f);
    }

    TEST_F(TextLayoutTest, AutoFitCutsWithAnEllipsisWhenEvenTheSmallestSizeIsTooBig) {
        options.fontSize = 40.0f;
        options.maxWidth = 30.0f;
        options.wrap = false;
        options.overflow = TextOverflow::AutoFit;
        options.minFontSize = 20.0f;

        const TextLayoutResult result = Layout("a very long caption indeed");

        EXPECT_FLOAT_EQ(result.fontSize, 20.0f);
        EXPECT_TRUE(result.truncated);
        EXPECT_EQ(LastCodePoint(result), kEllipsis);
    }

    TEST_F(TextLayoutTest, AutoFitWithoutABoxChangesNothing) {
        options.fontSize = 30.0f;
        options.overflow = TextOverflow::AutoFit;

        const TextLayoutResult result = Layout("no box");

        EXPECT_FLOAT_EQ(result.fontSize, 30.0f);
    }

    TEST_F(TextLayoutTest, AFontThatFailedToLoadLaysOutNothing) {
        auto broken = Font::CreateFromMemory("broken"_intern, Vector<uint8_t>(64, 0x41));

        const TextLayoutResult result = TextLayout::Layout(*broken, "text", options);

        EXPECT_TRUE(result.lines.empty());
        EXPECT_TRUE(result.glyphs.empty());
    }

    TEST_F(TextLayoutTest, ASizeOfZeroLaysOutNothing) {
        options.fontSize = 0.0f;

        EXPECT_TRUE(Layout("text").glyphs.empty());
    }

    TEST_F(TextLayoutTest, TheSameInputGivesTheSameLayout) {
        options.maxWidth = 150.0f;
        const TextLayoutResult first = Layout("Съешь ещё этих мягких французских булок, да выпей чаю");
        const TextLayoutResult second = Layout("Съешь ещё этих мягких французских булок, да выпей чаю");

        ASSERT_EQ(first.glyphs.size(), second.glyphs.size());
        for (size_t i = 0; i < first.glyphs.size(); ++i) {
            EXPECT_FLOAT_EQ(first.glyphs[i].x, second.glyphs[i].x);
            EXPECT_FLOAT_EQ(first.glyphs[i].y, second.glyphs[i].y);
        }
    }

    // The temporaries of a layout are on the calling thread's scratch arena: a pool thread lays out beside the main one and the two agree
    TEST_F(TextLayoutTest, ALayoutOnAnotherThreadEqualsTheOneOnThisThread) {
        if constexpr (!Thread::kAvailable) {
            GTEST_SKIP() << "a single-thread build has no second thread";
        }
        options.maxWidth = 150.0f;
        options.maxHeight = 60.0f;
        options.overflow = TextOverflow::AutoFit;
        constexpr StringView kText = "Съешь ещё этих мягких французских булок,\nда выпей чаю";
        const TextLayoutResult here = Layout(kText);

        TextLayoutResult there;
        Thread thread("Test text layout", [&] { there = Layout(kText); });
        thread.join();

        ASSERT_FALSE(here.glyphs.empty());
        EXPECT_FLOAT_EQ(there.fontSize, here.fontSize);
        ASSERT_EQ(there.glyphs.size(), here.glyphs.size());
        ASSERT_EQ(there.lines.size(), here.lines.size());
        for (size_t i = 0; i < here.glyphs.size(); ++i) {
            EXPECT_EQ(there.glyphs[i].glyph, here.glyphs[i].glyph);
            EXPECT_FLOAT_EQ(there.glyphs[i].x, here.glyphs[i].x);
            EXPECT_FLOAT_EQ(there.glyphs[i].y, here.glyphs[i].y);
        }
    }

    // A result that already holds another layout, with leftovers in every field, must come out as a fresh one
    TEST_F(TextLayoutTest, LayingOutIntoAResultEqualsTheByValueForm) {
        struct Case {
            StringView text;
            float maxWidth;
            float maxHeight;
            TextOverflow overflow;
        };
        const Case cases[] = {
            {"Hello", 0.0f, 0.0f, TextOverflow::Clip},
            {"A line that has to wrap into several short lines", 120.0f, 0.0f, TextOverflow::Clip},
            {"A line that is far too long for the box it is in", 90.0f, 0.0f, TextOverflow::Ellipsis},
            {"A text that has to shrink to fit the box it is in", 100.0f, 50.0f, TextOverflow::AutoFit},
            {"", 0.0f, 0.0f, TextOverflow::Clip},
        };
        TextLayoutResult into;
        for (const Case& c : cases) {
            options.maxWidth = c.maxWidth;
            options.maxHeight = c.maxHeight;
            options.overflow = c.overflow;
            options.wrap = c.maxWidth > 0.0f && c.overflow != TextOverflow::Ellipsis;

            TextLayout::Layout(*font, c.text, options, into);

            ExpectSameLayout(into, Layout(c.text));
        }
    }

    TEST_F(TextLayoutTest, AFontThatDidNotLoadLeavesTheResultEmpty) {
        auto broken = Font::CreateFromMemory("broken"_intern, Vector<uint8_t>(32, 0x41));
        ASSERT_TRUE(broken);
        TextLayoutResult into = Layout("Something that was laid out before");
        ASSERT_FALSE(into.glyphs.empty());

        TextLayout::Layout(*broken, "Hello", options, into);

        ExpectSameLayout(into, TextLayoutResult{});
    }

    TEST_F(TextLayoutTest, AShortTextLeavesNothingOfALongOneInTheResult) {
        TextLayoutResult into;
        TextLayout::Layout(*font, "One\nTwo\nThree\nFour", options, into);
        ASSERT_EQ(into.lines.size(), 4u);

        TextLayout::Layout(*font, "Hi", options, into);

        EXPECT_EQ(into.glyphs.size(), 2u);
        EXPECT_EQ(into.lines.size(), 1u);
    }

    TEST_F(TextLayoutTest, ARepeatedLayoutIntoAWarmedResultAllocatesNothing) {
        options.maxWidth = 160.0f;
        options.wrap = true;
        const StringView texts[] = {"Score: 1000 and a long caption line", "Score: 7 and a caption", "Score: 42", "Score: 100000 and a long caption line"};
        TextLayoutResult into;
        TextLayout::Layout(*font, texts[3], options, into);  // the longest text warms the capacity up

        ExpectNoAllocations([&] {
            for (int round = 0; round < 10; ++round) {
                for (const StringView text : texts) {
                    TextLayout::Layout(*font, text, options, into);
                }
            }
        });
    }

    // -- A chain of fonts ----------------------------------------------------------------------------------------------

    class TextLayoutChainTest : public TextLayoutTest {
    protected:
        static constexpr float kShift = 0.15f;

        void SetUp() override {
            TextLayoutTest::SetUp();
            icons = LoadTestFont(kIconFontPath);
            ASSERT_TRUE(icons);
            ASSERT_EQ(font->FindGlyph(kIconCodePoint), 0u);
            ASSERT_NE(icons->FindGlyph(kIconCodePoint), 0u);
            ASSERT_TRUE(chain.Add(*font));
            ASSERT_TRUE(chain.Add(*icons, kShift));
        }

        TextLayoutResult ChainLayout(StringView text) const {
            return TextLayout::Layout(chain, text, options);
        }

        IntrusivePtr<Font> icons;
        FontChain chain;
    };

    TEST_F(TextLayoutChainTest, AChainTakesOnlyLoadedFontsItDoesNotHaveUpToItsSize) {
        const auto broken = Font::CreateFromMemory("broken"_intern, Vector<uint8_t>(64, 0x41));
        EXPECT_FALSE(chain.Add(*broken));
        EXPECT_FALSE(chain.Add(*icons, 0.5f));
        EXPECT_EQ(chain.Size(), 2u);

        const auto third = LoadTestFont("assets/fonts/PT_Sans-Web-Bold.ttf");
        const auto fourth = LoadTestFont("assets/fonts/RussoOne-Regular.ttf");
        const auto fifth = LoadTestFont("assets/fonts/JetBrainsMono-Regular.ttf");
        ASSERT_TRUE(third && fourth && fifth);
        EXPECT_TRUE(chain.Add(*third));
        EXPECT_TRUE(chain.Add(*fourth));
        EXPECT_FALSE(chain.Add(*fifth));
        EXPECT_EQ(chain.Size(), FontChain::kMaxFonts);
    }

    TEST_F(TextLayoutChainTest, EachGlyphComesFromTheFirstFontThatHasItWithThatFontsAdvance) {
        const TextLayoutResult result = ChainLayout(String("a") + kIconText + "b");

        ASSERT_EQ(result.glyphs.size(), 3u);
        EXPECT_EQ(result.glyphs[0].font, 0);
        EXPECT_EQ(result.glyphs[1].font, 1);
        EXPECT_EQ(result.glyphs[1].glyph, icons->FindGlyph(kIconCodePoint));
        EXPECT_EQ(result.glyphs[2].font, 0);
        EXPECT_EQ(result.fontMask, 0b11);
        const float first = font->GetAdvance(font->FindGlyph(U'a'), kSize);
        EXPECT_NEAR(result.glyphs[1].x, first, 0.01f);
        EXPECT_NEAR(result.glyphs[2].x, first + icons->GetAdvance(result.glyphs[1].glyph, kSize), 0.01f);
    }

    TEST_F(TextLayoutChainTest, TheLineIsThePrimarysAndAFallbackStandsOffTheBaselineByItsShift) {
        const TextLayoutResult result = ChainLayout(String("a") + kIconText);
        const FontVerticalMetrics metrics = font->GetVerticalMetrics(kSize);

        ASSERT_EQ(result.glyphs.size(), 2u);
        EXPECT_NEAR(result.lineHeight, metrics.LineHeight(), 0.01f);
        EXPECT_NEAR(At(result.lines, 0).baseline, metrics.ascent, 0.01f);
        EXPECT_NEAR(result.glyphs[0].y, metrics.ascent, 0.01f);
        EXPECT_NEAR(result.glyphs[1].y, metrics.ascent + kShift * kSize, 0.01f);
    }

    TEST_F(TextLayoutChainTest, ACodePointNoFontHasIsThePrimarysPlaceholder) {
        const TextLayoutResult result = ChainLayout("\xE4\xB8\xAD");  // U+4E2D

        ASSERT_EQ(result.glyphs.size(), 1u);
        EXPECT_EQ(result.glyphs[0].font, 0);
        EXPECT_EQ(result.glyphs[0].glyph, font->ResolveGlyph(0x4E2D));
    }

    TEST_F(TextLayoutChainTest, SpacesAreThePrimarysAndTheEllipsisComesFromTheFontThatHasIt) {
        FontChain iconsFirst(*icons);  // no space and no U+2026 of its own
        ASSERT_TRUE(iconsFirst.Add(*font));
        options.wrap = false;
        options.overflow = TextOverflow::Ellipsis;
        options.maxWidth = 80.0f;

        const TextLayoutResult result = TextLayout::Layout(iconsFirst, "A BBBBBBBBBBBBBBBBBBBB", options);

        ASSERT_GE(result.glyphs.size(), 3u);
        EXPECT_EQ(result.glyphs[1].codePoint, U' ');
        EXPECT_EQ(result.glyphs[1].font, 0);
        EXPECT_EQ(result.glyphs.back().codePoint, kEllipsis);
        EXPECT_EQ(result.glyphs.back().font, 1);
    }

    TEST_F(TextLayoutChainTest, TheLettersAnIconFontMapsToNothingComeFromTheNextFont) {
        ASSERT_NE(icons->FindGlyph(U'a'), 0u);
        EXPECT_FALSE(FontChain(*icons).Find(U'a'));
        EXPECT_TRUE(FontChain(*icons).Find(U'x'));  // a letter the icon font does draw, as an icon
        FontChain iconsFirst(*icons);
        ASSERT_TRUE(iconsFirst.Add(*font));

        const TextLayoutResult result = TextLayout::Layout(iconsFirst, "a1", options);

        ASSERT_EQ(result.glyphs.size(), 2u);
        EXPECT_EQ(result.glyphs[0].font, 1);
        EXPECT_EQ(result.glyphs[1].font, 1);
        EXPECT_GT(result.glyphs[1].x, 0.0f);
    }

    TEST_F(TextLayoutChainTest, GlyphsOfTwoFontsAreNotKerned) {
        // A letter and an icon whose glyph index PT Sans kerns that letter with: the pair a layout that mixed the two up would kern
        char32_t letter = 0;
        char32_t icon = 0;
        for (char32_t left = U'A'; left <= U'Z' && icon == 0; ++left) {
            for (char32_t right = 0xE000; right < 0xF000; ++right) {
                const uint32_t glyph = icons->FindGlyph(right);
                if (glyph != 0 && font->FindGlyph(right) == 0 && font->GetKerning(font->FindGlyph(left), glyph, kSize) != 0.0f) {
                    letter = left;
                    icon = right;
                    break;
                }
            }
        }
        ASSERT_NE(icon, 0u);
        String text;
        Utf8::Append(text, letter);
        Utf8::Append(text, icon);

        const TextLayoutResult result = ChainLayout(text);

        ASSERT_EQ(result.glyphs.size(), 2u);
        EXPECT_NEAR(result.glyphs[1].x, font->GetAdvance(font->FindGlyph(letter), kSize), 0.001f);
    }

    TEST_F(TextLayoutChainTest, AChainOfOneFontLaysOutAsTheFontDoes) {
        options.maxWidth = 120.0f;
        options.maxHeight = 50.0f;
        options.overflow = TextOverflow::Ellipsis;
        constexpr StringView kText = "To AVoid\ta long\nparagraph \xE4\xB8\xAD that is cut";

        ExpectSameLayout(TextLayout::Layout(FontChain(*font), kText, options), Layout(kText));
    }

}  // namespace BECore::Tests
