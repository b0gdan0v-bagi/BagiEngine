// Where the pieces of a typeset formula go (Values/Notation/NotationLayout), over a text measure of its own

#include <BECore/Values/Notation/NotationLayout.h>
#include <BECore/Values/Notation/NotationSymbol.h>
#include <BECore/Values/Programs/ExprParser.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ScratchScopeFixture.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using NotationLayoutTest = ScratchScopeFixture;

    namespace {

        constexpr float kSize = 20.0f;
        /// Room for the rounding of sums of floats
        constexpr float kSlack = 0.01f;

        /// Each character half its size wide, whatever its bytes
        NotationTextSize Measure(StringView text, float size) {
            float characters = 0.0f;
            for (const char c : text) {
                characters += (static_cast<uint8_t>(c) & 0xC0) == 0x80 ? 0.0f : 1.0f;
            }
            return {characters * size * 0.5f, size * 0.75f, size * 0.25f};
        }

        NotationLayout Layout(StringView formula) {
            const ExprAst ast = Require(ParseExpression(formula));
            const Optional<NotationNode> tree = BuildNotation(ast, [](StringView name) { return NameSymbol(name); });
            return LayoutNotation(Require(tree), kSize, &Measure);
        }

        struct Box {
            float left = 0.0f;
            float right = 0.0f;
            float top = 0.0f;
            float bottom = 0.0f;
        };

        Box BoxOf(const NotationText& text) {
            const NotationTextSize size = Measure(text.text, text.size);
            return {text.position.x, text.position.x + size.width, text.position.y - size.ascent, text.position.y + size.descent};
        }

        Box BoxOf(const NotationStroke& stroke) {
            Box box{1e9f, -1e9f, 1e9f, -1e9f};
            for (const Vec2& point : stroke.points) {
                box = {std::min(box.left, point.x), std::max(box.right, point.x), std::min(box.top, point.y), std::max(box.bottom, point.y)};
            }
            return box;
        }

        const NotationText& TextOf(const NotationLayout& layout, StringView text) {
            const NotationText* found = nullptr;
            for (const NotationText& piece : layout.texts) {
                if (piece.text == text) {
                    found = &piece;
                }
            }
            return Require(found);
        }

        constexpr StringView kScrew = "force * d / 2 * tan(atan(lead / (pi * d)) + atan(mu / cos(halfAngle)))";

    }  // namespace

    TEST_F(NotationLayoutTest, AFractionCentresItsPartsUnderABarAsWideAsTheWider) {
        const NotationLayout layout = Layout("abcdefgh / x");
        ASSERT_EQ(layout.strokes.size(), 1u);
        const Box bar = BoxOf(layout.strokes[0]);
        const Box above = BoxOf(TextOf(layout, "abcdefgh"));
        const Box below = BoxOf(TextOf(layout, "x"));
        EXPECT_LE(bar.left, above.left);
        EXPECT_GE(bar.right, above.right);
        EXPECT_NEAR(above.left + above.right, bar.left + bar.right, kSlack);
        EXPECT_NEAR(below.left + below.right, bar.left + bar.right, kSlack);
        EXPECT_LT(above.bottom, bar.top);
        EXPECT_GT(below.top, bar.bottom);
    }

    TEST_F(NotationLayoutTest, AnExponentIsRaisedAndASubscriptLowered) {
        const NotationLayout layout = Layout("pow(x_max, 2)");
        EXPECT_LT(TextOf(layout, "2").position.y, 0.0f);
        EXPECT_GT(TextOf(layout, "max").position.y, 0.0f);
        EXPECT_LT(TextOf(layout, "2").size, kSize);
        EXPECT_LT(TextOf(layout, "max").size, kSize);
        // One over the other, not one after the other
        EXPECT_EQ(TextOf(layout, "2").position.x, TextOf(layout, "max").position.x);
    }

    TEST_F(NotationLayoutTest, NestedExponentsStopShrinking) {
        const NotationLayout layout = Layout("pow(a, pow(b, pow(c, pow(d, pow(e, pow(f, g))))))");
        const float smallest = TextOf(layout, "g").size;
        EXPECT_GT(smallest, kSize * 0.5f);
        EXPECT_EQ(smallest, TextOf(layout, "e").size);
    }

    TEST_F(NotationLayoutTest, BracketsAreAsTallAsWhatTheyHold) {
        const NotationLayout layout = Layout("(x / y + z) * w");
        const Box held = {0.0f, 0.0f, BoxOf(TextOf(layout, "x")).top, BoxOf(TextOf(layout, "y")).bottom};
        size_t brackets = 0;
        for (const NotationStroke& stroke : layout.strokes) {
            // The fraction bar is the other stroke
            if (stroke.points.size() == 2) {
                continue;
            }
            ++brackets;
            EXPECT_LE(BoxOf(stroke).top, held.top);
            EXPECT_GE(BoxOf(stroke).bottom, held.bottom);
        }
        EXPECT_EQ(brackets, 2u);
    }

    TEST_F(NotationLayoutTest, ARootCoversItsRadicand) {
        const NotationLayout layout = Layout("sqrt(x / y)");
        const NotationStroke* root = nullptr;
        for (const NotationStroke& stroke : layout.strokes) {
            if (stroke.points.size() > 2) {
                root = &stroke;
            }
        }
        const Box sign = BoxOf(Require(root));
        EXPECT_LT(sign.top, BoxOf(TextOf(layout, "x")).top);
        EXPECT_GE(sign.bottom, BoxOf(TextOf(layout, "y")).bottom);
        EXPECT_GE(sign.right, BoxOf(TextOf(layout, "x")).right);
    }

    TEST_F(NotationLayoutTest, NothingIsDrawnOutsideItsBoxAndNoTextCoversAnother) {
        const StringView formulas[] = {
            kScrew,
            "pow(a / b, c / d) + sqrt(pow(x_max, 2) + y_1) - exp(-a / b)",
            "abs(floor(a / b) - ceil(sqrt(c))) <= log10(d) && !(e > f) || clamp(a, -2, pow(b, c)) != 1.5e-06",
        };
        for (const StringView formula : formulas) {
            SCOPED_TRACE(String{formula}.c_str());
            const NotationLayout layout = Layout(formula);
            ASSERT_FALSE(layout.texts.empty());
            Vector<Box> boxes;
            for (const NotationText& text : layout.texts) {
                boxes.push_back(BoxOf(text));
            }
            for (size_t i = 0; i < boxes.size(); ++i) {
                for (size_t j = i + 1; j < boxes.size(); ++j) {
                    const bool apart =
                        boxes[i].right <= boxes[j].left + kSlack || boxes[j].right <= boxes[i].left + kSlack || boxes[i].bottom <= boxes[j].top + kSlack || boxes[j].bottom <= boxes[i].top + kSlack;
                    EXPECT_TRUE(apart) << layout.texts[i].text.c_str() << " covers " << layout.texts[j].text.c_str();
                }
            }
            for (const NotationStroke& stroke : layout.strokes) {
                boxes.push_back(BoxOf(stroke));
            }
            for (const Box& box : boxes) {
                EXPECT_GE(box.left, -kSlack);
                EXPECT_LE(box.right, layout.width + kSlack);
                EXPECT_GE(box.top, -layout.ascent - kSlack);
                EXPECT_LE(box.bottom, layout.descent + kSlack);
            }
        }
    }

}  // namespace BECore::Tests
