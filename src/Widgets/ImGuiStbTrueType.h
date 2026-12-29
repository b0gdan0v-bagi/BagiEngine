#pragma once

// imgui_draw.cpp includes this in place of imstb_truetype.h (IMGUI_STB_TRUETYPE_FILENAME, cmake/BagiEngine.cmake). ImGui's copy of the parser reads
// the fonts of a project, which CheckFontData() accepted for the engine's parser: BECore/Text/Font.cpp holds that one in the ways below, ImGui
// does not. The guards cover what imgui_draw.cpp calls, so a new stbtt_ call of ImGui needs its own. It reads no kerning and no name table, so
// the FontOptionalTables of the check need no action here.

namespace BECore {

    /// The longest side of a glyph the editor draws, in ems: a font of a UI needs no wider one, and ImGui asserts when the atlas cannot take a box
    inline constexpr float kImGuiMaxGlyphEms = 4.0f;
    /// The line height, in ems, that a font is scaled by at the least: the check does not read the two numbers it comes from
    inline constexpr float kImGuiMinLineEms = 0.5f;

}  // namespace BECore

// ImGui maps it to assert(), and an accepted file can reach one (a composite placed by matching points, a CFF table read past its end)
#undef STBTT_assert
#define STBTT_assert(x) ((void)0)

#ifdef STB_TRUETYPE_IMPLEMENTATION
// The parser's own functions get another name, and the guarded ones below take theirs
#define stbtt_FindGlyphIndex stbtt_FindGlyphIndexRaw
#define stbtt_GetGlyphBitmapBox stbtt_GetGlyphBitmapBoxRaw
#define stbtt_GetGlyphBitmapBoxSubpixel stbtt_GetGlyphBitmapBoxSubpixelRaw
#define stbtt_ScaleForPixelHeight stbtt_ScaleForPixelHeightRaw
#endif

#include <imstb_truetype.h>

#ifdef STB_TRUETYPE_IMPLEMENTATION
#undef stbtt_FindGlyphIndex
#undef stbtt_GetGlyphBitmapBox
#undef stbtt_GetGlyphBitmapBoxSubpixel
#undef stbtt_ScaleForPixelHeight

/// Glyph 0 (.notdef) for a glyph the font does not have: a character map may name one, and its metrics and CFF outline lie outside their tables
static int stbtt_FindGlyphIndex(const stbtt_fontinfo* info, int codepoint) {
    const int glyph = stbtt_FindGlyphIndexRaw(info, codepoint);
    // Unsigned: a format 12 map can give a negative one
    return static_cast<unsigned int>(glyph) < static_cast<unsigned int>(info->numGlyphs) ? glyph : 0;
}

/// Whether the box of a glyph can size a bitmap: a TrueType header may lie, and the check does not bound a CFF outline by ems
static bool BagiGlyphBoxFits(const stbtt_fontinfo* info, int glyph) {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    if (stbtt_GetGlyphBox(info, glyph, &x0, &y0, &x1, &y1) == 0) {
        return true;  // no outline: the parser answers with an empty box
    }
    const float em = stbtt_ScaleForMappingEmToPixels(info, 1.0f);
    const float width = (static_cast<float>(x1) - static_cast<float>(x0)) * em;
    const float height = (static_cast<float>(y1) - static_cast<float>(y0)) * em;
    return width >= 0.0f && height >= 0.0f && width <= BECore::kImGuiMaxGlyphEms && height <= BECore::kImGuiMaxGlyphEms;
}

static void stbtt_GetGlyphBitmapBoxSubpixel(const stbtt_fontinfo* info, int glyph, float scaleX, float scaleY, float shiftX, float shiftY, int* ix0, int* iy0, int* ix1, int* iy1) {
    if (BagiGlyphBoxFits(info, glyph)) {
        stbtt_GetGlyphBitmapBoxSubpixelRaw(info, glyph, scaleX, scaleY, shiftX, shiftY, ix0, iy0, ix1, iy1);
        return;
    }
    int* const sides[] = {ix0, iy0, ix1, iy1};
    for (int* const side : sides) {
        if (side != nullptr) {
            *side = 0;
        }
    }
}

static void stbtt_GetGlyphBitmapBox(const stbtt_fontinfo* info, int glyph, float scaleX, float scaleY, int* ix0, int* iy0, int* ix1, int* iy1) {
    stbtt_GetGlyphBitmapBoxSubpixel(info, glyph, scaleX, scaleY, 0.0f, 0.0f, ix0, iy0, ix1, iy1);
}

/// A line height of zero gives an infinite scale, and a negative or tiny one glyphs of any size
static float stbtt_ScaleForPixelHeight(const stbtt_fontinfo* info, float pixels) {
    int ascent = 0;
    int descent = 0;
    int lineGap = 0;
    stbtt_GetFontVMetrics(info, &ascent, &descent, &lineGap);
    const float line = static_cast<float>(ascent - descent);
    const float least = BECore::kImGuiMinLineEms / stbtt_ScaleForMappingEmToPixels(info, 1.0f);
    return pixels / (line > least ? line : least);
}
#endif  // STB_TRUETYPE_IMPLEMENTATION
