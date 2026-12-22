#include "TextRenderer.h"

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Text/FontAtlas.h>

namespace BECore {

    namespace {

        /// One pass over the whole layout: a quad per inked glyph, moved by (shiftX, shiftY) pixels of the layout; a pixel of the layout is `stretch` output pixels
        size_t DrawPass(IRenderer& renderer, const FontAtlas& atlas, const TextLayoutResult& layout, const ViewTransform& view, const Rect& originInOutput, float stretch, float shiftX, float shiftY,
                        const Color& tint) {
            // A stretched picture is resampled anyway, so only the origin of the text is snapped: corners rounded one by one would shake the baseline
            const bool stretched = stretch != 1.0f;
            const float originX = originInOutput.x + shiftX * stretch;
            const float originY = originInOutput.y + shiftY * stretch;
            const float baseX = stretched ? std::round(originX) : originX;
            const float baseY = stretched ? std::round(originY) : originY;
            size_t drawn = 0;
            for (const PositionedGlyph& positioned : layout.glyphs) {
                const AtlasGlyph* glyph = atlas.Find(positioned.glyph);
                if (glyph == nullptr || glyph->page < 0) {
                    continue;
                }
                ITexture* page = atlas.GetPage(glyph->page);
                if (page == nullptr) {
                    continue;
                }
                // The corner of the picture in output pixels (on a whole pixel when it is drawn 1:1); then back to the units of the view
                float outputX = baseX + positioned.x * stretch + glyph->offsetX * stretch;
                float outputY = baseY + positioned.y * stretch + glyph->offsetY * stretch;
                if (!stretched) {
                    outputX = std::round(outputX);
                    outputY = std::round(outputY);
                }
                const float unitsX = view.ToViewX(outputX);
                const float unitsY = view.ToViewY(outputY);
                renderer.DrawTexture(*page, &glyph->source, unitsX, unitsY, glyph->source.w * stretch / view.scale, glyph->source.h * stretch / view.scale, tint);
                ++drawn;
            }
            return drawn;
        }

        /// Prepare() of the glyphs of the layout, but only when the atlas lacks one of them: a text drawn again (every frame) finds them all
        /// and builds no list, so a frame at rest does not allocate here
        void PrepareLayout(IRenderer& renderer, FontAtlas& atlas, const TextLayoutResult& layout) {
            const bool complete = eastl::all_of(layout.glyphs.begin(), layout.glyphs.end(), [&atlas](const PositionedGlyph& positioned) { return atlas.Find(positioned.glyph) != nullptr; });
            if (complete) {
                return;
            }
            const ScratchScope scratch;  // the list is read by Prepare() and not kept
            ArenaVector<uint32_t> glyphs;
            glyphs.reserve(layout.glyphs.size());
            for (const PositionedGlyph& positioned : layout.glyphs) {
                glyphs.push_back(positioned.glyph);
            }
            atlas.Prepare(renderer, glyphs);
        }

    }  // namespace

    size_t TextRenderer::Draw(IRenderer& renderer, FontAtlas& atlas, const TextLayoutResult& layout, float originX, float originY, const Color& tint) {
        return Draw(renderer, atlas, nullptr, layout, originX, originY, tint, TextEffects{});
    }

    size_t TextRenderer::Draw(IRenderer& renderer, FontAtlas& fillAtlas, FontAtlas* outlineAtlas, const TextLayoutResult& layout, float originX, float originY, const Color& tint,
                              const TextEffects& effects, Optional<float> layoutScale) {
        BE_PROFILE_SCOPE("TextRenderer::Draw");
        BE_MEM_TAG(Text);
        if (layout.glyphs.empty()) {
            return 0;
        }

        PrepareLayout(renderer, fillAtlas, layout);
        const bool outlined = outlineAtlas != nullptr && effects.HasOutline();
        if (outlined) {
            PrepareLayout(renderer, *outlineAtlas, layout);
        }

        const ViewTransform view = renderer.GetViewTransform();
        const float pixelsPerUnit = layoutScale.value_or(view.scale);
        if (view.scale <= 0.0f || pixelsPerUnit <= 0.0f) {
            return 0;
        }
        const float stretch = view.scale / pixelsPerUnit;
        const Rect originInOutput = view.ToOutput(originX, originY, 0.0f, 0.0f);

        size_t drawn = 0;
        if (effects.HasShadow()) {
            const FontAtlas& shadowAtlas = outlined ? *outlineAtlas : fillAtlas;
            drawn += DrawPass(renderer, shadowAtlas, layout, view, originInOutput, stretch, effects.shadowOffsetX, effects.shadowOffsetY, effects.shadowColor);
        }
        if (outlined) {
            drawn += DrawPass(renderer, *outlineAtlas, layout, view, originInOutput, stretch, 0.0f, 0.0f, effects.outlineColor);
        }
        drawn += DrawPass(renderer, fillAtlas, layout, view, originInOutput, stretch, 0.0f, 0.0f, tint);
        return drawn;
    }

}  // namespace BECore
