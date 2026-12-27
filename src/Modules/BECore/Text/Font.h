#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Resource/IResource.h>

namespace BECore {

    /// Vertical metrics of a font at one size, in pixels. Ascent is above the baseline (positive), descent below it (negative).
    struct FontVerticalMetrics {
        float ascent = 0.0f;
        float descent = 0.0f;
        float lineGap = 0.0f;

        [[nodiscard]] float LineHeight() const {
            return ascent - descent + lineGap;
        }
    };

    /// A glyph drawn as coverage (0 to 255) at one size. The offset is from the pen position on the baseline to the
    /// top-left corner of the bitmap, x to the right and y down, so a glyph that rises above the baseline has a negative y.
    struct GlyphBitmap {
        uint32_t width = 0;
        uint32_t height = 0;
        int32_t offsetX = 0;
        int32_t offsetY = 0;
        Vector<uint8_t> coverage;
    };

    /// The pixels a glyph covers at one size, without drawing it: the size of the bitmap that RasterizeGlyphInto() fills and the offset of its top-left
    /// corner from the pen position (as in GlyphBitmap). A zero width or height is a glyph with no ink.
    struct GlyphBox {
        uint32_t width = 0;
        uint32_t height = 0;
        int32_t offsetX = 0;
        int32_t offsetY = 0;

        [[nodiscard]] bool Empty() const {
            return width == 0 || height == 0;
        }
        [[nodiscard]] size_t PixelCount() const {
            return static_cast<size_t>(width) * height;
        }
    };

    /**
     * @brief A TrueType or OpenType font file: the bytes, parsed on the CPU.
     *
     * Needs no window and no GPU, so it loads on a pool thread (FontLoader). Glyph textures are FontAtlas's job (main thread).
     *
     * Sizes are CSS-like: a size of 16 maps the em square of the font to 16 pixels (not the ascent plus descent).
     * Glyph indices are the font's own; 0 is the font's .notdef glyph. All queries are const and thread safe.
     *
     * The file is input nobody trusts: the parser checks no offset of it, so CheckFontData() judges it first and a file it refuses is in the Failed state.
     */
    class Font : public IResource {
        BE_CLASS(Font)
    public:
        Font();
        ~Font() override;

        /// @p name is what GetPath() answers. A font that cannot be parsed is in the Failed state.
        [[nodiscard]] static IntrusivePtr<Font> CreateFromMemory(PoolString name, Vector<uint8_t> data);

        ResourceState GetState() const override;
        PoolString GetPath() const override;
        uint64_t GetMemoryUsage() const override;
        PoolString GetTypeName() const override;

        /// The family name from the font's own name table ("PT Sans"), empty when it has none: what a CSS `font-family` names
        [[nodiscard]] String GetFamilyName() const;

        /// The glyph of @p codePoint, or 0 when the font has none
        [[nodiscard]] uint32_t FindGlyph(char32_t codePoint) const;

        /// The glyph to draw for @p codePoint: its own, else U+FFFD, else '?', else the .notdef glyph (0)
        [[nodiscard]] uint32_t ResolveGlyph(char32_t codePoint) const;

        [[nodiscard]] FontVerticalMetrics GetVerticalMetrics(float fontSize) const;
        [[nodiscard]] float GetAdvance(uint32_t glyph, float fontSize) const;

        /// The extra advance between two glyphs: GPOS pair positioning when the font has that table, else its 'kern' table
        [[nodiscard]] float GetKerning(uint32_t left, uint32_t right, float fontSize) const;

        /// Draws one glyph. An empty bitmap (width or height 0) is a glyph with no ink, such as a space.
        [[nodiscard]] GlyphBitmap RasterizeGlyph(uint32_t glyph, float fontSize) const;

        /// The box that RasterizeGlyph() would draw into, without drawing. Allocates nothing on the heap (the parser's temporaries are in the thread's scratch arena)
        [[nodiscard]] GlyphBox GetGlyphBox(uint32_t glyph, float fontSize) const;

        /**
         * @brief RasterizeGlyph() into a buffer of the caller, with no heap allocation (the parser's temporaries are in the thread's scratch arena
         * and given back before the call returns).
         * @p box must be GetGlyphBox() of the same glyph and size; @p coverage is `box.PixelCount()` bytes (Debug asserts it) and is overwritten, row after row, with no gap.
         */
        void RasterizeGlyphInto(uint32_t glyph, float fontSize, const GlyphBox& box, Span<uint8_t> coverage) const;

    private:
        struct Impl;

        void SetFailed(PoolString name);

        Vector<uint8_t> _data;
        UniquePtr<Impl> _impl;
        PoolString _path;
        ResourceState _state = ResourceState::Unloaded;
    };

}  // namespace BECore
