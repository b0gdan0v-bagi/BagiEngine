#include <BECore/Clipboard/FakeClipboard.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Text/Font.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Text/TextFonts.h>
#include <BECore/Text/TextLayout.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UILayoutValidator.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kFieldFontSize = 20.0f;
        constexpr float kPixelTolerance = 0.01f;

        const Color kTextInk{200, 10, 10, 255};
        const Color kPlaceholderInk{20, 200, 20, 255};
        const Color kSelectionInk{30, 30, 200, 255};
        const Color kCaretInk{240, 240, 0, 255};
        const Color kFrameInk{0, 240, 240, 255};

        // Name is bound to `name`, Free keeps its own value; Narrow is a field too small for a long placeholder and Flat one lower than a line
        constexpr const char* kFieldsXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Name" x="100" y="100" width="216" height="48" fontSize="20">
            <components>
              <component type="UIInputClicker"/>
              <component type="UITextFieldComponent" bind="name" placeholder="Your {kind}" textColor="200,10,10,255" placeholderColor="20,200,20,255" selectionColor="30,30,200,255" caretColor="240,240,0,255" focusColor="0,240,240,255"/>
            </components>
          </element>
          <element type="UIElement" name="Free" x="100" y="200" width="216" height="48" fontSize="20">
            <components><component type="UITextFieldComponent" maxLength="4" filter="Digits" textColor="200,10,10,255"/></components>
          </element>
          <element type="UIElement" name="Narrow" x="100" y="300" width="60" height="48" fontSize="20">
            <components><component type="UITextFieldComponent" bind="narrow" placeholder="A placeholder that is much too wide"/></components>
          </element>
          <element type="UIElement" name="Flat" x="100" y="400" width="216" height="10" fontSize="20">
            <components><component type="UITextFieldComponent"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class UITextFieldTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetTime().Reset();
            CoreManager::GetUIVars().Set("kind"_intern, "name");
            ASSERT_NO_FATAL_FAILURE(LoadScene(kFieldsXml));
            ASSERT_TRUE(_canvas);
            Draw();
        }

        void TearDown() override {
            CoreManager::GetTime().Reset();
            UISceneFixture::TearDown();
        }

        UITextFieldComponent& Field(const char* name = "Name") const {
            return ComponentOf<UITextFieldComponent>(name);
        }

        static void SetName(StringView value) {
            CoreManager::GetUIVars().Set("name"_intern, value);
        }

        static StringView Name() {
            return CoreManager::GetUIVars().Get("name"_intern);
        }

        /// The rect the text of the field @p name is drawn and clipped in
        Rect TextRect(const char* name = "Name") const {
            const Rect& rect = El(name).rect;
            return {rect.x + UITextFieldComponent::kPadding, rect.y, rect.w - 2.0f * UITextFieldComponent::kPadding, rect.h};
        }

        /// The glyph quads of the last draw tinted @p color
        Vector<DrawCall> Glyphs(const Color& color) const {
            Vector<DrawCall> found;
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Texture && ColorsEqual(call.color, color)) {
                    found.push_back(call);
                }
            }
            return found;
        }

        Vector<DrawCall> Rects(const Color& color) const {
            Vector<DrawCall> found;
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Rect && ColorsEqual(call.color, color)) {
                    found.push_back(call);
                }
            }
            return found;
        }

        /// The one caret of the last draw, an empty rect when there is none
        Rect Caret() const {
            const Vector<DrawCall> carets = Rects(kCaretInk);
            EXPECT_LE(carets.size(), 1u);
            return carets.empty() ? Rect{} : carets.front().rect;
        }

        /// Whether the last draw painted a mesh in the colour of the frame
        bool HasFrame() const {
            return eastl::any_of(_renderer->calls.begin(), _renderer->calls.end(), [](const DrawCall& call) {
                return call.kind == DrawKind::Geometry && eastl::any_of(call.vertices.begin(), call.vertices.end(), [](const GeometryVertex& vertex) { return ColorsEqual(vertex.color, kFrameInk); });
            });
        }

        /// The layout a label would give @p text in the font of the fields: what the caret positions must agree with
        static TextLayoutResult Reference(StringView text) {
            const auto font = CoreManager::GetResourceManager().Load<Font>(CoreManager::GetFontAtlasLibrary().ResolveFontPath(FontRequest{}).ToStringView());
            if (!font) {
                ADD_FAILURE() << "the default font does not load";
                return {};
            }
            TextLayoutOptions options;
            options.fontSize = kFieldFontSize;
            options.wrap = false;
            return TextLayout::Layout(*font.Get(), text, options);
        }

        /// Starts the edit of `Name` with the caret at @p fromStart units right of the start of its text
        void Begin(float fromStart) {
            Field().BeginEdit(El("Name"), TextRect().x + fromStart);
            Draw();
        }
    };

    TEST_F(UITextFieldTest, AnEmptyFieldShowsItsPlaceholderExpandedAndAValueReplacesIt) {
        EXPECT_EQ(Glyphs(kPlaceholderInk).size(), strlen("Yourname"));
        EXPECT_TRUE(Glyphs(kTextInk).empty());

        SetName("Ann");
        Draw();
        EXPECT_TRUE(Glyphs(kPlaceholderInk).empty());
        EXPECT_EQ(Glyphs(kTextInk).size(), 3u);
        EXPECT_EQ(Field().GetValue(), StringView("Ann"));
    }

    TEST_F(UITextFieldTest, TheTypedValueIsShownAsItIsBracesIncluded) {
        SetName("{kind}{#a}");
        Draw();
        EXPECT_EQ(Glyphs(kTextInk).size(), strlen("{kind}{#a}"));
    }

    TEST_F(UITextFieldTest, AFieldThatIsNotEditedHasNoCaretAndNoFrame) {
        SetName("Ann");
        Draw();
        EXPECT_TRUE(Caret().IsEmpty());
        EXPECT_FALSE(HasFrame());

        Begin(0.0f);
        EXPECT_FALSE(Caret().IsEmpty());
        EXPECT_TRUE(HasFrame());

        Field().EndEdit();
        Draw();
        EXPECT_TRUE(Caret().IsEmpty());
        EXPECT_FALSE(HasFrame());
    }

    TEST_F(UITextFieldTest, AClickPutsTheCaretAtTheNearestPlaceBetweenTwoCharacters) {
        SetName("Wave To");
        Draw();
        const TextLayoutResult reference = Reference("Wave To");
        ASSERT_EQ(reference.glyphs.size(), 7u);

        Begin(At(reference.glyphs, 3).x + 1.0f);
        EXPECT_EQ(Field().GetEdit().GetCaret(), 3u);
        EXPECT_NEAR(Caret().x, TextRect().x + At(reference.glyphs, 3).x, kPixelTolerance);

        Field().SetCaretAt(El("Name"), TextRect().x - 50.0f, false);
        EXPECT_EQ(Field().GetEdit().GetCaret(), 0u);
        Field().SetCaretAt(El("Name"), TextRect().x + 500.0f, false);
        EXPECT_EQ(Field().GetEdit().GetCaret(), 7u);
        Draw();
        EXPECT_NEAR(Caret().x, TextRect().x + reference.width, kPixelTolerance);
    }

    TEST_F(UITextFieldTest, TheCaretOfCharactersOfSeveralBytesStandsOnTheirBoundaries) {
        constexpr const char* kText = "\xD0\x9F\xD1\x80\xD0\xB8";  // three Cyrillic letters of two bytes
        SetName(kText);
        Draw();
        const TextLayoutResult reference = Reference(kText);
        ASSERT_EQ(reference.glyphs.size(), 3u);

        Begin(At(reference.glyphs, 2).x - 1.0f);
        EXPECT_EQ(Field().GetEdit().GetCaret(), 4u);
    }

    TEST_F(UITextFieldTest, ADragSelectsAndTheSelectionIsDrawnBehindTheText) {
        SetName("abcdef");
        Draw();
        const TextLayoutResult reference = Reference("abcdef");
        ASSERT_EQ(reference.glyphs.size(), 6u);

        Begin(At(reference.glyphs, 1).x);
        Field().SetCaretAt(El("Name"), TextRect().x + At(reference.glyphs, 4).x, true);
        Draw();
        EXPECT_EQ(Field().GetEdit().GetSelectedText(), StringView("bcd"));
        const Vector<DrawCall> selection = Rects(kSelectionInk);
        ASSERT_EQ(selection.size(), 1u);
        EXPECT_NEAR(selection.front().rect.x, TextRect().x + At(reference.glyphs, 1).x, kPixelTolerance);
        EXPECT_NEAR(selection.front().rect.w, At(reference.glyphs, 4).x - At(reference.glyphs, 1).x, kPixelTolerance);

        size_t selectionAt = _renderer->calls.size();
        size_t firstGlyph = _renderer->calls.size();
        for (size_t i = 0; i < _renderer->calls.size(); ++i) {
            const DrawCall& call = At(_renderer->calls, i);
            if (call.kind == DrawKind::Rect && ColorsEqual(call.color, kSelectionInk)) {
                selectionAt = i;
            } else if (call.kind == DrawKind::Texture && ColorsEqual(call.color, kTextInk)) {
                firstGlyph = std::min(firstGlyph, i);
            }
        }
        EXPECT_LT(selectionAt, firstGlyph);
    }

    TEST_F(UITextFieldTest, ALongValueScrollsToKeepTheCaretInsideAndShowsItsStartWhenNotEdited) {
        SetName("WWWWWWWWWWWWWWWWWWWWWWWWWWWWWW");
        Draw();
        const Rect area = TextRect();
        const Vector<DrawCall> resting = Glyphs(kTextInk);
        ASSERT_FALSE(resting.empty());
        EXPECT_LT(resting.front().rect.x, area.x + 2.0f);
        for (const DrawCall& glyph : resting) {
            ASSERT_TRUE(glyph.clip.has_value());
            EXPECT_TRUE(RectInside(*glyph.clip, area));
        }

        Begin(0.0f);
        Field().HandleKey(SDLK_END, SDL_KMOD_NONE);
        Draw();
        EXPECT_NEAR(Caret().x + Caret().w, area.x + area.w, kPixelTolerance);
        EXPECT_LT(Glyphs(kTextInk).front().rect.x, area.x);

        // A click lands on what is shown: just left of the end, not near the start of the value
        Field().SetCaretAt(El("Name"), area.x + area.w - UITextFieldComponent::kCaretWidth, false);
        EXPECT_EQ(Field().GetEdit().GetCaret(), 30u);

        // A value that got shorter comes back into view
        SetName("W");
        Draw();
        EXPECT_GT(Glyphs(kTextInk).front().rect.x, area.x - 2.0f);

        SetName("WWWWWWWWWWWWWWWWWWWWWWWWWWWWWW");
        Field().HandleKey(SDLK_END, SDL_KMOD_NONE);
        Field().EndEdit();
        Draw();
        EXPECT_LT(Glyphs(kTextInk).front().rect.x, area.x + 2.0f);
        EXPECT_GT(Glyphs(kTextInk).front().rect.x, area.x - 2.0f);
    }

    TEST_F(UITextFieldTest, EveryEditWritesTheVariableAndAChangeOfTheGameReachesTheEdit) {
        SetName("Ann");
        Draw();
        Begin(500.0f);
        Field().Insert("a");
        EXPECT_EQ(Name(), StringView("Anna"));
        Field().HandleKey(SDLK_BACKSPACE, SDL_KMOD_NONE);
        EXPECT_EQ(Name(), StringView("Ann"));

        SetName("Bo");
        EXPECT_EQ(Field().GetEdit().GetCaret(), 2u) << "the caret is pulled back onto the shorter value";
        Field().Insert("b");
        EXPECT_EQ(Name(), StringView("Bob"));
    }

    TEST_F(UITextFieldTest, AMoveOfTheCaretDoesNotWriteTheVariable) {
        SetName("Ann");
        Draw();
        Begin(500.0f);
        const uint64_t version = CoreManager::GetUIVars().GetVersion();
        Field().HandleKey(SDLK_LEFT, SDL_KMOD_NONE);
        Field().HandleKey(SDLK_A, SDL_KMOD_CTRL);
        Field().SetComposition("x");
        Field().EndEdit();
        EXPECT_EQ(CoreManager::GetUIVars().GetVersion(), version);
    }

    TEST_F(UITextFieldTest, AFieldWithNoBindKeepsItsValueAndAppliesItsLimitAndFilter) {
        UITextFieldComponent& field = Field("Free");
        field.BeginEdit(El("Free"), 0.0f);
        field.Insert("1a2-345");
        EXPECT_EQ(field.GetValue(), StringView("1234"));
        Draw();
        EXPECT_EQ(Glyphs(kTextInk).size(), 4u);
    }

    TEST_F(UITextFieldTest, ACutTakesTheSelectionOnlyWhenTheClipboardTookIt) {
        const auto clipboard = New<FakeClipboard>();
        const ScopedClipboardBackend backend(clipboard);
        SetName("abc");
        Draw();
        Begin(0.0f);
        Field().HandleKey(SDLK_A, SDL_KMOD_GUI);
        clipboard->SetRefuse(true);
        Field().HandleKey(SDLK_X, SDL_KMOD_CTRL);
        EXPECT_EQ(Name(), StringView("abc"));

        clipboard->SetRefuse(false);
        Field().HandleKey(SDLK_X, SDL_KMOD_CTRL);
        EXPECT_EQ(clipboard->Content(), "abc");
        EXPECT_EQ(Name(), StringView(""));
    }

    TEST_F(UITextFieldTest, ACompositionIsShownAtTheCaretUnderlinedAndIsNoPartOfTheValue) {
        SetName("xy");
        Draw();
        const TextLayoutResult reference = Reference("xaby");
        ASSERT_EQ(reference.glyphs.size(), 4u);
        Begin(At(reference.glyphs, 1).x);
        ASSERT_EQ(Field().GetEdit().GetCaret(), 1u);

        Field().SetComposition("ab");
        Draw();
        EXPECT_EQ(Glyphs(kTextInk).size(), 4u);
        EXPECT_EQ(Name(), StringView("xy"));
        EXPECT_NEAR(Caret().x, TextRect().x + At(reference.glyphs, 3).x, kPixelTolerance);
        const Vector<DrawCall> underline = Rects(kTextInk);
        ASSERT_EQ(underline.size(), 1u);
        EXPECT_NEAR(underline.front().rect.x, TextRect().x + At(reference.glyphs, 1).x, kPixelTolerance);
        EXPECT_NEAR(underline.front().rect.w, At(reference.glyphs, 3).x - At(reference.glyphs, 1).x, kPixelTolerance);

        // The editing keys are the input method's while it composes
        Field().HandleKey(SDLK_BACKSPACE, SDL_KMOD_NONE);
        EXPECT_EQ(Name(), StringView("xy"));

        Field().Insert("z");
        Draw();
        EXPECT_EQ(Name(), StringView("xzy"));
        EXPECT_TRUE(Rects(kTextInk).empty());
    }

    TEST_F(UITextFieldTest, TheCaretBlinksByGameTimeAndAnEditShowsItAgain) {
        SetName("a");
        Draw();
        Begin(500.0f);
        EXPECT_FALSE(Caret().IsEmpty());
        for (double passed = 0.0; passed < UITextFieldComponent::kCaretBlink; passed += Time::kMaxFrameTime) {
            CoreManager::GetTime().Advance(Time::kMaxFrameTime);
        }
        Draw();
        EXPECT_TRUE(Caret().IsEmpty());
        Field().HandleKey(SDLK_LEFT, SDL_KMOD_NONE);
        Draw();
        EXPECT_FALSE(Caret().IsEmpty());
    }

    TEST_F(UITextFieldTest, ADisabledFieldFadesItsText) {
        SetName("a");
        ComponentOf<UIInputClicker>("Name").disabled = true;
        Draw();
        EXPECT_TRUE(Glyphs(kTextInk).empty());
        EXPECT_EQ(Glyphs(WithAlpha(kTextInk, kDisabledAlpha)).size(), 1u);
    }

    TEST_F(UITextFieldTest, AThemeTokenColoursTheText) {
        CoreManager::GetUIThemes().Set("day"_intern, "ink", Color(1, 2, 3, 255));
        ASSERT_TRUE(CoreManager::GetUIThemes().SetTheme("day"_intern));
        Field().textColor = UIColor::FromToken("ink"_intern);
        El("Name").ResetTheme();
        SetName("a");
        Draw();
        EXPECT_EQ(Glyphs(Color(1, 2, 3, 255)).size(), 1u);
    }

    TEST_F(UITextFieldTest, TheValidatorRefusesALineHigherThanTheFieldAndCutsAWidePlaceholder) {
        const UIContentFit flat = El("Flat").CheckContent(El("Flat").rect.w, El("Flat").rect.h, 1.0f);
        EXPECT_FALSE(flat.fits);
        EXPECT_FALSE(flat.canShrink);

        const UIElement& narrow = El("Narrow");
        const UIContentFit placeholder = narrow.CheckContent(narrow.rect.w, narrow.rect.h, 1.0f);
        EXPECT_FALSE(placeholder.fits);
        EXPECT_TRUE(placeholder.canShrink);

        CoreManager::GetUIVars().Set("narrow"_intern, "a value far wider than the field");
        EXPECT_TRUE(narrow.CheckContent(narrow.rect.w, narrow.rect.h, 1.0f).fits) << "a value scrolls";

        size_t cut = 0;
        for (const UILayoutIssue& issue : _canvas->ValidateLayout()) {
            if (issue.kind == UILayoutIssueKind::TextDoesNotFit) {
                ++cut;
            }
        }
        EXPECT_EQ(cut, 1u) << "only the flat field";
    }

    TEST_F(UITextFieldTest, AnIconInTheValueIsDrawnAndTheCaretStandsAfterIt) {
        constexpr const char* kText = "a\uE038b";
        constexpr size_t kOffsetAfterIcon = 4;  // one byte of the letter and three of the icon
        SetName(kText);
        Draw();
        EXPECT_EQ(Glyphs(kTextInk).size(), 3u);

        TextFonts fonts;
        ASSERT_TRUE(fonts.Load(CoreManager::GetFontAtlasLibrary().ResolveFontChain(FontRequest{})));
        TextLayoutOptions options;
        options.fontSize = kFieldFontSize;
        options.wrap = false;
        const TextLayoutResult reference = TextLayout::Layout(fonts.GetChain(), kText, options);
        ASSERT_EQ(reference.glyphs.size(), 3u);
        ASSERT_NE(reference.glyphs[1].font, 0);

        Begin(At(reference.glyphs, 2).x + 1.0f);
        EXPECT_EQ(Field().GetEdit().GetCaret(), kOffsetAfterIcon);
        EXPECT_NEAR(Caret().x, TextRect().x + At(reference.glyphs, 2).x, kPixelTolerance);
        Field().SetCaretAt(El("Name"), TextRect().x + 500.0f, false);
        Draw();
        EXPECT_NEAR(Caret().x, TextRect().x + reference.width, kPixelTolerance);

        const uint32_t laidOut = Field().GetLayoutCount();
        const uint32_t textures = _renderer->texturesCreated;
        Draw();
        EXPECT_EQ(Field().GetLayoutCount(), laidOut);
        EXPECT_EQ(_renderer->texturesCreated, textures);
    }

}  // namespace BECore::Tests
