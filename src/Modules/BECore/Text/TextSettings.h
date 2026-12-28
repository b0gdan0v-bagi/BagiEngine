#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Text/FontChain.h>
#include <BECore/Utils/StringUtils.h>

namespace BECore {

    class XmlNode;

    /// One font file of a family and the CSS weight it is drawn at (400 regular, 700 bold)
    struct FontFace {
        int weight = 400;
        PoolString path;
    };

    struct FontFamily {
        PoolString name;
        Vector<FontFace> faces;
        Vector<PoolString> fallback;  ///< the families that give a text of this one the characters its face lacks, the preferred first
        float baselineShift = 0.0f;   ///< em, positive is down: moves the glyphs of this family when it is a fallback (FontChain::Add)
    };

    /// One font file of a chain as the settings name it
    struct FontChainEntry {
        PoolString path;
        float baselineShift = 0.0f;

        bool operator==(const FontChainEntry&) const = default;
    };

    /// The font files of one text, the primary first: what a FontChain is loaded from (TextFonts). The slots from `size` on keep their defaults
    struct FontChainPaths {
        Array<FontChainEntry, FontChain::kMaxFonts> fonts{};
        size_t size = 0;

        bool operator==(const FontChainPaths&) const = default;
    };

    /// The family names of a `fallback` attribute: comma separated, without the blanks around a name and without empty names. Views into @p list
    [[nodiscard]] StringUtils::SmallStrVector SplitFamilyList(StringView list);

    /// The bounds `TextSettings::FromConfig` holds a file to; a document of the file (`TextConfigShape`) refuses what the reader would skip or cut
    namespace TextSettingsLimits {
        inline constexpr uint32_t kMaxPageSize = 8192;  ///< `pageSize` is clamped to `FontAtlas::kMinPageSize` .. this
        inline constexpr int kMinFaceWeight = 1;        ///< A face outside kMinFaceWeight .. kMaxFaceWeight is skipped
        inline constexpr int kMaxFaceWeight = 1000;
    }  // namespace TextSettingsLimits

    /// An inclusive range of code points
    struct GlyphRange {
        char32_t first = 0;
        char32_t last = 0;
    };

    /// The font and the family `TextSettings` starts from, before a `TextConfig.xml` changes them
    struct TextDefaults {
        static constexpr auto font = "assets/fonts/PT_Sans-Web-Regular.ttf"_intern;
        static constexpr auto family = "PT Sans"_intern;
    };

    /**
     * @brief Settings of the text system, read from `config/TextConfig.xml`.
     *
     * ```xml
     * <TextConfig defaultFont="assets/fonts/PT_Sans-Web-Regular.ttf" defaultFamily="PT Sans" pageSize="1024" fallback="PT Sans, Icons">
     *   <families>
     *     <family name="PT Sans"><face weight="400" path="..."/><face weight="700" path="..."/></family>
     *     <family name="Icons" baselineShift="0.15"><face weight="400" path="..."/></family>
     *   </families>
     *   <preload><range name="Basic Latin" from="32" to="126"/>...</preload>
     * </TextConfig>
     * ```
     * `preload` lists the code points whose glyphs a FontAtlas draws up front, when a font is first used at a size;
     * any other glyph is drawn the first time a text needs it, in a page of its own.
     *
     * `families` lets a label name a face by family and weight instead of a file path (ResolveFontPath()):
     * - the weight is clamped to 100..900; an empty family means `defaultFamily`;
     * - the face is the one of that family whose weight is nearest by the CSS rule: for a weight under 400 the
     *   faces below are looked at first (the nearest), then those above; for 400..500 the faces from the weight up to
     *   500, then those below, then those above 500; for a weight over 500 the faces above first, then those below;
     * - a family that is not in the table gives `defaultFont` and reports it through `known`; an empty family whose
     *   `defaultFamily` is not in the table also gives `defaultFont`, silently (a table without families is valid);
     * - a face with an empty path or a weight outside 1..1000, and a family with no valid face, are skipped with a
     *   warning; of two families with one name the first wins.
     *
     * `fallback` (comma separated family names, on a family and on the root) is what ResolveFontChain() builds a text's fonts from (how a layout
     * uses the chain: Text/CLAUDE.md, "Font chains"). A name no family of the table has is left out with a warning.
     */
    struct TextSettings {
        PoolString defaultFont = TextDefaults::font;
        PoolString defaultFamily = TextDefaults::family;
        uint32_t pageSize = 1024;
        Vector<GlyphRange> preload;
        Vector<FontFamily> families;
        Vector<PoolString> fallback;  ///< the families every text takes the characters from that its own fonts lack

        /// The settings and the preload ranges of the shipped TextConfig.xml; no families, so no fallbacks
        [[nodiscard]] static TextSettings Default();

        /// The file for @p family at @p weight (rules in the class comment). @p known, when given, is set to false only
        /// when a non-empty @p family is not in the table, so a caller can log it once
        [[nodiscard]] PoolString ResolveFontPath(PoolString family, int weight, bool* known = nullptr) const;

        /**
         * @brief The fonts of a text: its own face (@p fontPath, else the face of @p family at @p weight), then the families of the `fallback` of the family that gave that face,
         * then those of the root `fallback`, each at @p weight.
         *
         * A file already in the chain is left out, and so is what does not fit into FontChain::kMaxFonts. A @p fontPath, an unknown family and a default font that no family
         * gave have only the root fallbacks. @p known is as in ResolveFontPath(), and true for a @p fontPath
         */
        [[nodiscard]] FontChainPaths ResolveFontChain(PoolString fontPath, PoolString family, int weight, bool* known = nullptr) const;

        /// Reads @p node over the defaults: a missing attribute keeps its default, a `preload` element replaces the ranges
        [[nodiscard]] static TextSettings FromConfig(const XmlNode& node);
    };

}  // namespace BECore
