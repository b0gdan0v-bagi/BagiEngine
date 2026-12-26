#pragma once

#include <BECore/Text/FontAtlas.h>
#include <BECore/Text/FontChain.h>
#include <BECore/Text/TextEffects.h>
#include <BECore/Text/TextLayout.h>

namespace BECore {

    class IRenderer;

    /// The atlases of one draw, indexed by PositionedGlyph::font: each is of that font of the chain at the pixel size of the layout.
    /// A glyph whose fill atlas is null is not drawn
    struct TextAtlases {
        Array<IntrusivePtr<FontAtlas>, FontChain::kMaxFonts> fill;
        Array<IntrusivePtr<FontAtlas>, FontChain::kMaxFonts> outline;  ///< with the outline pixels of the effects; null: no outline for the glyphs of that font
    };

    /**
     * @brief Draws a TextLayoutResult through IRenderer::DrawTexture(), one quad per glyph.
     *
     * The layout is in pixels: made with the effective pixel size (font size times the pixels per unit) and the atlas of
     * that size. At the scale of IRenderer::GetViewTransform() a glyph is drawn 1:1, snapped to a whole output pixel. A
     * layout made for another scale (ViewTransform::RasterScale()) is stretched to the view's, and then only the origin
     * of the text is snapped; a scale that differs by rounding alone counts as the view's. @p originX and @p originY are the top-left corner of the text box in the units of the view transform.
     * The glyphs are white, so the tint is the text color.
     *
     * With TextEffects the whole layout is drawn in up to three passes, so neighbouring glyphs never paint over each
     * other's effects: the shadow, then the outline, then the fill. The shadow uses the pictures of the outline atlas
     * when there is an outline (so it is the shape of outline and fill together), else those of the fill atlas.
     *
     * The single-atlas forms are for a layout of one font: they skip the glyphs of any other font of a chain.
     */
    class TextRenderer {
    public:
        /// Prepares the glyphs of the atlas (new pages are made now), then draws. Returns the number of quads drawn.
        static size_t Draw(IRenderer& renderer, FontAtlas& atlas, const TextLayoutResult& layout, float originX, float originY, const Color& tint);

        /// The same with effects. @p outlineAtlas is the atlas of the same font and size with the outline pixels of the
        /// effects (null: no outline pass, whatever the effects say). Prepares the glyphs of both atlases.
        /// Clipping is the caller's. Returns the number of quads drawn in all the passes. @p layoutScale is the pixels per unit
        /// that the layout, the atlases and the effects were made for; empty: the scale of the view.
        static size_t Draw(IRenderer& renderer, FontAtlas& fillAtlas, FontAtlas* outlineAtlas, const TextLayoutResult& layout, float originX, float originY, const Color& tint,
                           const TextEffects& effects, Optional<float> layoutScale = {});

        /// The form above for a layout of a chain of fonts. Prepares, in each atlas, the glyphs of its font
        static size_t Draw(IRenderer& renderer, const TextAtlases& atlases, const TextLayoutResult& layout, float originX, float originY, const Color& tint, const TextEffects& effects = {},
                           Optional<float> layoutScale = {});
    };

}  // namespace BECore
