#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Text/TextFonts.h>
#include <BECore/Text/TextLayoutCache.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UITextEffects.h>
#include <BECore/Values/Derived/Derived.h>

namespace BECore {

    /// Where the text sits in the height of its rect when it does not fill it
    CORE_ENUM(UIVerticalAlign, uint8_t, Top, Center, Bottom)

    /// What the painter reads of a text: the fields of a `UITextComponent`, taken as they are now. A view, never kept
    struct UITextParams {
        StringView text;  ///< the source text, with its `{#key}` and `{name}` (the painter expands them)
        PoolString font;
        PoolString fontFamily;
        uint16_t fontWeight = 400;
        float fontSize = 0.0f;  ///< UI units; 0 is `UITextPainter::kDefaultFontSize`
        TextAlign align = TextAlign::Left;
        UIVerticalAlign verticalAlign = UIVerticalAlign::Top;
        TextOverflow overflow = TextOverflow::Ellipsis;
        bool wrap = true;
        float lineSpacing = 1.0f;
        float minFontSize = 8.0f;  ///< UI units
        UITextEffects effects;
        bool literal = false;  ///< `text` is shown as it is, braces included: what a person typed. Its owner measures it itself (a caret), so it is drawn at the view's resting scale
    };

    /**
     * @brief The text machinery of a label and of a text component: the placeholder expansion, the fonts, the layout cache, the drawing, the measure and the fit check.
     *
     * Not reflected and kept by its owner, one per text, because it caches: the expanded text (a `Derived`, made again only when the source, a variable or, for a text with a `{#key}`, the string
     * table changed), the fonts of the chain (loaded again when a file of the chain changes; a family nobody knows and a font that does not load are logged once) and the layouts of a draw, a measure
     * and a check (each made again only when the text or what shapes it changed, so a steady screen and a shown tooltip cost no layout). It knows nothing of the element it serves: every call takes
     * the fields as a `UITextParams`.
     */
    class UITextPainter {
    public:
        static constexpr float kDefaultFontSize = 24.0f;

        /// @p fontSize, or `kDefaultFontSize` when it is 0
        [[nodiscard]] static float EffectiveFontSize(float fontSize);

        /// The text as it is shown: @p source with every `{#key}` replaced by the string of the current language (UIStrings), then every `{name}` by the variable of that name
        /// (UIVars; `{{` and `}}` are literal braces). A key nobody translated shows as the key and is logged once. The view is valid until the next call
        [[nodiscard]] StringView GetDisplayText(StringView source);

        /// The font file the text is measured and drawn with (the path of `font`, else the face of family and weight), empty when it did not load. Its fallbacks are not named
        [[nodiscard]] PoolString GetResolvedFontPath(const UITextParams& params);

        /// The font itself, the primary of ResolveFonts(), null when it did not load; valid until a call with another font, family or weight
        [[nodiscard]] Font* ResolveFont(const UITextParams& params) {
            return ResolveFonts(params).GetPrimary();
        }

        /// The fonts the text is measured and drawn with: that font and its fallbacks (`TextSettings::ResolveFontChain`), an empty chain when it did not load.
        /// TextFonts::GetLoadCount() tells what was made from them that they changed
        [[nodiscard]] const TextFonts& ResolveFonts(const UITextParams& params);

        /// Draws the text laid out in @p area (canvas units) in @p color. @p fullColor is the colour of the text when it is not faded: a @p color that is fainter fades the outline and the
        /// shadow by the same share. Nothing for an empty text or area, a transparent @p color or a font that did not load. `verticalAlign` is applied inside @p area.
        /// The text is rasterized at ViewTransform::RasterScale(), except a `literal` one and any text of a painter that Measure() was asked: those at ViewTransform::RestScale()
        void Draw(IRenderer& renderer, const UITextParams& params, const Rect& area, const Color& color, const Color& fullColor);

        /// The size the text takes when wrapped at @p maxWidth canvas units, in canvas units at @p scale (output pixels per unit): its widest line and the height of all lines. `{0, 0}`
        /// for an empty text or a font that did not load. The owner sizes a box from the answer, so from here on Draw() lays out at the view's resting scale: at another size the
        /// text could wrap differently and lose its last line
        [[nodiscard]] Vec2 Measure(const UITextParams& params, float maxWidth, float scale);

        /// The text against a box of @p width x @p height units, for the layout validator
        [[nodiscard]] UIContentFit Check(const UITextParams& params, float width, float height, float scale);

        /// The layout of the last draw (empty before the first one)
        [[nodiscard]] const TextLayoutResult& GetLastLayout() const {
            return _layoutCache.GetLast();
        }

        /// How many times the display text was expanded: a steady text, variable and string table cost none (tests read it)
        [[nodiscard]] uint32_t GetExpandCount() const {
            return _expanded.Rebuilds();
        }

        /// How many times the text was laid out for a draw
        [[nodiscard]] uint32_t GetLayoutCount() const {
            return _layoutCache.GetLayoutCount();
        }

    private:
        /// `params.text` as it is shown: itself when literal, else expanded
        [[nodiscard]] StringView ShownText(const UITextParams& params);
        void ResetLayouts();

        bool _measured = false;  // see Measure()
        TextFonts _fonts;
        FontRequest _fontRequest;  // the request of the last resolve: an unknown family is logged when it changes, not on every frame
        // One cache per kind of call: a draw, a measure and a check ask with different limits, so one cache would lay out again on each switch between them. The key holds the
        // displayed text and every option, so a changed variable or string measures again
        TextLayoutCache _layoutCache;
        TextLayoutCache _measureCache;
        TextLayoutCache _checkCache;
        String _expandedSource;               // the source that _expanded was declared for: a new source declares the reads again
        bool _expandedHasReferences = false;  // _expandedSource holds a `{#key}`
        // The reads are the UIVars counter, and the UIStrings counter only for a source that holds a `{#key}`, so a language switch leaves a text with no string alone
        Derived<String> _expanded{DerivedReads{}};
    };

}  // namespace BECore
