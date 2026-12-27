#include <BECore/Text/Font.h>
#include <BECore/Text/FontCheck.h>
#include <BECore/Text/Utf8.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>
#include <cmath>

namespace BECore::Fuzz {

    namespace {

        // Codes that take different ways through a character map, the last one past Unicode
        constexpr char32_t kCodePoints[] = {U'\0', U' ', U'?', U'A', U'B', U'é', U'一', U'�', U'￿', U'\U0001F600', Utf8::kMaxCodePoint, Utf8::kMaxCodePoint + 1};
        // The glyphs asked for by number: the first ones, where a small font has all of its own, and some that a font may lack
        constexpr uint32_t kFirstGlyphs = 12;
        constexpr uint32_t kFarGlyphs[] = {255, 4095, 0xFFFE, 0xFFFF, 0xFFFFFFFF};
        constexpr float kSizes[] = {1.0f, 17.0f, 96.0f};
        // A picture of a box of many ems is large: the pictures of one font share this
        constexpr size_t kPixelBudget = 1 << 21;

        /// What the check itself promises: a sentence for a refusal, and an accepted file, rewritten or not, is accepted again as it is
        [[nodiscard]] bool CheckTheCheck(const uint8_t* data, size_t size) {
            Vector<uint8_t> bytes(data, data + size);
            const auto first = CheckFontData(Span<uint8_t>(bytes.data(), bytes.size()));
            if (!first) {
                FUZZ_CHECK(IsTidyMessage(first.error()));
                return false;
            }
            const Vector<uint8_t> rewritten = bytes;
            const auto second = CheckFontData(Span<uint8_t>(bytes.data(), bytes.size()));
            FUZZ_CHECK(second.has_value());
            FUZZ_CHECK(second->kern == first->kern && second->gpos == first->gpos && second->name == first->name);
            FUZZ_CHECK(bytes == rewritten);
            return true;
        }

        void CheckGlyph(const Font& font, uint32_t glyph, float fontSize, size_t& pixels) {
            FUZZ_CHECK(std::isfinite(font.GetAdvance(glyph, fontSize)));
            const GlyphBox box = font.GetGlyphBox(glyph, fontSize);
            const float longestSide = fontSize * static_cast<float>(kMaxGlyphEms) + 2.0f;
            FUZZ_CHECK(static_cast<float>(box.width) <= longestSide && static_cast<float>(box.height) <= longestSide);
            if (box.PixelCount() > pixels) {
                return;
            }
            pixels -= box.PixelCount();
            const GlyphBitmap bitmap = font.RasterizeGlyph(glyph, fontSize);
            FUZZ_CHECK(bitmap.coverage.size() == box.PixelCount());
            FUZZ_CHECK(box.Empty() || (bitmap.width == box.width && bitmap.height == box.height && bitmap.offsetX == box.offsetX && bitmap.offsetY == box.offsetY));
        }

    }  // namespace

    void FuzzFontFile(const uint8_t* data, size_t size) {
        const bool accepted = CheckTheCheck(data, size);
        const auto font = Font::CreateFromMemory("fuzz font"_intern, Vector<uint8_t>(data, data + size));
        if (font->GetState() != ResourceState::Loaded) {
            // The parser may refuse what passed the check, never the other way around
            FUZZ_CHECK(font->GetState() == ResourceState::Failed);
        } else {
            FUZZ_CHECK(accepted);
        }

        // A font that failed to load answers every query too
        const String family = font->GetFamilyName();
        FUZZ_CHECK(family.size() <= size * 3);

        Vector<uint32_t> glyphs;
        for (const char32_t codePoint : kCodePoints) {
            glyphs.push_back(font->ResolveGlyph(codePoint));
            glyphs.push_back(font->FindGlyph(codePoint));
        }
        for (uint32_t glyph = 0; glyph < kFirstGlyphs; ++glyph) {
            glyphs.push_back(glyph);
        }
        glyphs.insert(glyphs.end(), std::begin(kFarGlyphs), std::end(kFarGlyphs));
        std::sort(glyphs.begin(), glyphs.end());
        glyphs.erase(std::unique(glyphs.begin(), glyphs.end()), glyphs.end());

        size_t pixels = kPixelBudget;
        for (const float fontSize : kSizes) {
            const FontVerticalMetrics metrics = font->GetVerticalMetrics(fontSize);
            FUZZ_CHECK(std::isfinite(metrics.ascent) && std::isfinite(metrics.descent) && std::isfinite(metrics.lineGap));
            for (const uint32_t glyph : glyphs) {
                CheckGlyph(*font, glyph, fontSize, pixels);
            }
        }
        for (const uint32_t left : glyphs) {
            for (const uint32_t right : glyphs) {
                FUZZ_CHECK(std::isfinite(font->GetKerning(left, right, kSizes[1])));
            }
        }
    }

}  // namespace BECore::Fuzz
