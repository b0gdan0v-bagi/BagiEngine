#include "TextCoverage.h"

#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr int kDefaultFontWeight = 400;

        /// An inclusive block of code points that TextLayout would draw wrong
        struct ShapingBlock {
            char32_t first = 0;
            char32_t last = 0;
            StringView script;
        };

        constexpr StringView kArabic = "Arabic";
        constexpr StringView kBidiControl = "a bidirectional control";

        constexpr ShapingBlock kShapingBlocks[] = {
            {0x0590, 0x05FF, "Hebrew"},    {0x0600, 0x06FF, kArabic},      {0x0700, 0x074F, "Syriac"},     {0x0750, 0x077F, kArabic},      {0x0780, 0x07BF, "Thaana"},     {0x07C0, 0x07FF, "NKo"},
            {0x0800, 0x083F, "Samaritan"}, {0x0840, 0x085F, "Mandaic"},    {0x0860, 0x086F, "Syriac"},     {0x0870, 0x08FF, kArabic},      {0x0900, 0x097F, "Devanagari"}, {0x0980, 0x09FF, "Bengali"},
            {0x0A00, 0x0A7F, "Gurmukhi"},  {0x0A80, 0x0AFF, "Gujarati"},   {0x0B00, 0x0B7F, "Oriya"},      {0x0B80, 0x0BFF, "Tamil"},      {0x0C00, 0x0C7F, "Telugu"},     {0x0C80, 0x0CFF, "Kannada"},
            {0x0D00, 0x0D7F, "Malayalam"}, {0x0D80, 0x0DFF, "Sinhala"},    {0x0E00, 0x0E7F, "Thai"},       {0x0E80, 0x0EFF, "Lao"},        {0x0F00, 0x0FFF, "Tibetan"},    {0x1000, 0x109F, "Myanmar"},
            {0x1780, 0x17FF, "Khmer"},     {0x200E, 0x200F, kBidiControl}, {0x202A, 0x202E, kBidiControl}, {0x2066, 0x2069, kBidiControl}, {0xFB1D, 0xFB4F, "Hebrew"},     {0xFB50, 0xFDFF, kArabic},
            {0xFE70, 0xFEFE, kArabic},  // ends before U+FEFF, the byte order mark
        };

    }  // namespace

    StringView FindShapingScript(char32_t codePoint) {
        const auto block =
            eastl::find_if(eastl::begin(kShapingBlocks), eastl::end(kShapingBlocks), [codePoint](const ShapingBlock& entry) { return codePoint >= entry.first && codePoint <= entry.last; });
        return block != eastl::end(kShapingBlocks) ? block->script : StringView{};
    }

    TextCoverage::TextCoverage(const TextSettings& settings) {
        for (const FontFamily& family : settings.families) {
            for (const FontFace& face : family.faces) {
                Add(family.name, settings.ResolveFontChain({}, family.name, face.weight));
            }
        }
        Add({}, settings.ResolveFontChain(settings.defaultFont, {}, kDefaultFontWeight));
    }

    Optional<PoolString> TextCoverage::FindLackingChain(char32_t codePoint) const {
        for (const Chain& chain : _chains) {
            if (!chain.fonts.GetChain().Find(codePoint)) {
                return chain.family;
            }
        }
        return std::nullopt;
    }

    void TextCoverage::Add(PoolString family, const FontChainPaths& paths) {
        if (eastl::any_of(_chains.begin(), _chains.end(), [&paths](const Chain& chain) { return chain.fonts.GetPaths() == paths; })) {
            return;
        }
        TextFonts fonts;
        if (fonts.Load(paths)) {
            _chains.push_back({family, eastl::move(fonts)});
        }
    }

}  // namespace BECore
