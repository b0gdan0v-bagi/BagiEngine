#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Text/TextFonts.h>
#include <BECore/Text/TextLayoutCache.h>

namespace BECore {

    /**
     * @brief Draws text in the node's box (NodeBox.h): in its upright rect, so a scale sizes the box and not the letters, and a turn is not followed.
     *
     * A width of 0 means no limit: no wrap, no cut on the width; the same for the height. The font size is in scene
     * units: the text is rasterized at that size times ViewTransform::RasterScale(), so a scene fitted to a bigger
     * output gets sharper text, not stretched text.
     *
     * The outline and the hard shadow are paint: the layout never counts them, and a Clip box cuts them.
     */
    class TextComponent : public IComponent {
        BE_CLASS(TextComponent, ICON = type, CATEGORY = render)
    public:
        TextComponent() = default;
        ~TextComponent() override = default;

        BE_REFLECT_FIELD String _text;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Font)) PoolString _fontPath;           ///< a font path; empty: the face of `_fontFamily` and `_fontWeight`. A path wins over them
        BE_REFLECT_FIELD BE_FIELD_ATTRS(drawer(fontFamily)) PoolString _fontFamily;  ///< a family of the `families` table of TextConfig.xml; empty is its default family
        BE_REFLECT_FIELD uint16_t _fontWeight = 400;                                 ///< the CSS weight (400 regular, 700 bold); the nearest face of the family is used
        BE_REFLECT_FIELD float _fontSize = 24.0f;
        BE_REFLECT_FIELD Color _color{255, 255, 255, 255};
        BE_REFLECT_FIELD TextAlign _align = TextAlign::Left;
        BE_REFLECT_FIELD TextOverflow _overflow = TextOverflow::Clip;
        BE_REFLECT_FIELD bool _wrap = true;
        BE_REFLECT_FIELD float _lineSpacing = 1.0f;
        BE_REFLECT_FIELD float _minFontSize = 8.0f;
        BE_REFLECT_FIELD float _outlineWidth = 0.0f;  ///< scene units; 0 or a transparent `_outlineColor`: no outline
        BE_REFLECT_FIELD Color _outlineColor{0, 0, 0, 0};
        BE_REFLECT_FIELD float _shadowOffsetX = 0.0f;  ///< scene units, to the right; a transparent `_shadowColor` or a zero offset: no shadow
        BE_REFLECT_FIELD float _shadowOffsetY = 0.0f;  ///< scene units, down
        BE_REFLECT_FIELD Color _shadowColor{0, 0, 0, 0};

        void OnAttached() override;
        void OnDraw() override;

        BE_CPP_ONLY("a script writes the field text") void SetText(StringView text);

        /// Loads the fonts again. A changed path, family or weight is noticed by the next draw by itself; call this to read the file again
        BE_CPP_ONLY("tools and tests: reads the font file again") void ReloadFont();

        /// The layout that the last draw used (empty before the first draw)
        BE_CPP_ONLY("a call carries no TextLayoutResult") [[nodiscard]] const TextLayoutResult& GetLastLayout() const {
            return _layoutCache.GetLast();
        }

        /// How many times the text was laid out
        BE_CPP_ONLY("tools and tests: the count of layouts") [[nodiscard]] uint32_t GetLayoutCount() const {
            return _layoutCache.GetLayoutCount();
        }

    private:
        TextFonts _fonts;  // the face of the request and its fallbacks
        bool _fontTried = false;
        FontRequest _fontRequest;  // what the loaded fonts (or the failed try) were asked for
        TextLayoutCache _layoutCache;
    };

}  // namespace BECore
