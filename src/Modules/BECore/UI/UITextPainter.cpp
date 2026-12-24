#include "UITextPainter.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Text/TextRenderer.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIVars.h>

namespace BECore {

    namespace {

        /// What `GetDisplayText` hands to `Derived`: its reads are plain counters and no level, so the context is never read
        const Context kNoContext;

        TextLayoutOptions MakeOptions(const UITextParams& params, float width, float height, float scale) {
            // The text is laid out and rasterized in output pixels, so that a glyph lands on the pixels it was drawn for (the way TextComponent does it)
            TextLayoutOptions options;
            options.fontSize = static_cast<float>(FontAtlasLibrary::QuantizeSize(UITextPainter::EffectiveFontSize(params.fontSize) * scale));
            options.minFontSize = params.minFontSize * scale;
            options.maxWidth = width * scale;
            options.maxHeight = height * scale;
            options.align = params.align;
            options.overflow = params.overflow;
            options.wrap = params.wrap;
            options.lineSpacing = params.lineSpacing;
            return options;
        }

    }  // namespace

    float UITextPainter::EffectiveFontSize(float fontSize) {
        return fontSize > 0.0f ? fontSize : kDefaultFontSize;
    }

    StringView UITextPainter::GetDisplayText(StringView source) {
        if (!UIVars::HasPlaceholders(source)) {
            return source;
        }
        const UIVars& variables = CoreManager::GetUIVars();
        UIStrings& strings = CoreManager::GetUIStrings();
        if (StringView(_expandedSource) != source) {
            DerivedReads reads;
            [[maybe_unused]] const bool added = reads.AddSource(*variables.GetVersionCounter()) && (!UIStrings::HasReferences(source) || reads.AddSource(*strings.GetVersionCounter()));
            ASSERT(added, "UITextPainter: two sources always fit");
            _expanded.Reset(reads);
            _expandedSource.assign(source.data(), source.size());
        }
        const auto build = [&](String& out, const Context& /*view*/) {
            if (!UIStrings::HasReferences(source)) {
                variables.Expand(source, out);
                return;
            }
            // Strings first, variables second: a translation may hold `{score}`, and a string is not resolved again
            const size_t missingBefore = strings.GetMissing().size();
            // The translated text is a temporary of this call: only `out`, a heap String that keeps its capacity, outlives it
            const ScratchScope scratch;
            ArenaString resolved;
            strings.Resolve(source, variables, resolved);
            const auto& missing = strings.GetMissing();
            for (size_t i = missingBefore; i < missing.size(); ++i) {
                LOG_WARNING("UIText: the string '{}' or its form is missing in the language '{}' and in the default one", missing[i].key, missing[i].language.ToStringView());
            }
            variables.Expand(StringView(resolved.data(), resolved.size()), out);
        };
        return StringView(_expanded.Get(kNoContext, build));
    }

    StringView UITextPainter::ShownText(const UITextParams& params) {
        return params.literal ? params.text : GetDisplayText(params.text);
    }

    Font* UITextPainter::ResolveFont(const UITextParams& params) {
        const FontRequest request{params.font, params.fontFamily, params.fontWeight};
        bool known = true;
        const PoolString path = CoreManager::GetFontAtlasLibrary().ResolveFontPath(request, &known);
        if (request != _fontRequest) {
            _fontRequest = request;
            if (!known) {
                LOG_WARNING("UIText: no font family '{}' in TextConfig.xml, using the default font", params.fontFamily.ToStringView());
            }
        }
        if (path != _fontPath) {
            // First use, or a field was changed. A path that does not load is logged once and tried again only when it changes
            _fontPath = path;
            ResetLayouts();  // a font loaded again can sit at the address of the old one
            _fontHandle = CoreManager::GetResourceManager().Load<Font>(path.ToStringView());
            if (!_fontHandle || _fontHandle->GetState() != ResourceState::Loaded) {
                LOG_ERROR("UIText: cannot load the font '{}'", path.ToStringView());
                _fontHandle.Reset();
            }
        }
        return _fontHandle ? _fontHandle.Get() : nullptr;
    }

    void UITextPainter::ResetLayouts() {
        _layoutCache.Reset();
        _measureCache.Reset();
        _checkCache.Reset();
    }

    PoolString UITextPainter::GetResolvedFontPath(const UITextParams& params) {
        return ResolveFont(params) ? _fontPath : PoolString{};
    }

    void UITextPainter::Draw(IRenderer& renderer, const UITextParams& params, const Rect& area, const Color& color, const Color& fullColor) {
        const StringView shown = ShownText(params);
        if (shown.empty() || area.IsEmpty() || color.a == 0) {
            return;
        }
        Font* resolved = ResolveFont(params);
        const ViewTransform& view = renderer.GetViewTransform();
        const float scale = params.literal || _measured ? view.scale : view.RasterScale();
        if (!resolved || scale <= 0.0f) {
            return;
        }

        const TextLayoutResult& layout = _layoutCache.Get(*resolved, shown, MakeOptions(params, area.w, area.h, scale));
        if (layout.glyphs.empty()) {
            return;
        }
        const int pixelSize = FontAtlasLibrary::QuantizeSize(layout.fontSize);
        auto atlas = CoreManager::GetFontAtlasLibrary().Get(renderer, IntrusivePtr<Font>(resolved), pixelSize);
        if (!atlas) {
            return;
        }

        // A control that fades its text (a disabled toggle) passes the faded colour: the effects fade by the same share, so no strong outline stays round faded text
        const float fade = fullColor.a > 0 ? std::min(1.0f, static_cast<float>(color.a) / static_cast<float>(fullColor.a)) : 1.0f;
        const TextEffects effects = params.effects.ToPixels(scale, fade);
        IntrusivePtr<FontAtlas> outlineAtlas;
        if (effects.HasOutline()) {
            outlineAtlas = CoreManager::GetFontAtlasLibrary().Get(renderer, IntrusivePtr<Font>(resolved), pixelSize, static_cast<int>(effects.outlineWidth));
        }

        // The layout is in output pixels, the origin in the units of the canvas
        const float freeHeight = std::max(0.0f, area.h * scale - layout.height);
        float offset = 0.0f;
        if (params.verticalAlign == UIVerticalAlign::Center) {
            offset = freeHeight * 0.5f;
        } else if (params.verticalAlign == UIVerticalAlign::Bottom) {
            offset = freeHeight;
        }

        const bool clip = layout.overflowed && params.overflow == TextOverflow::Clip;
        if (clip) {
            renderer.PushClipRect(renderer.GetViewTransform().ToOutput(area.x, area.y, area.w, area.h));
        }
        TextRenderer::Draw(renderer, *atlas, outlineAtlas.Get(), layout, area.x, area.y + offset / scale, color, effects, scale);
        if (clip) {
            renderer.PopClipRect();
        }
    }

    Vec2 UITextPainter::Measure(const UITextParams& params, float maxWidth, float scale) {
        _measured = true;
        const StringView shown = ShownText(params);
        Font* resolved = shown.empty() ? nullptr : ResolveFont(params);
        if (!resolved || maxWidth <= 0.0f || scale <= 0.0f) {
            return {};
        }
        // No height limit: the text is as tall as its lines
        const TextLayoutResult& layout = _measureCache.Get(*resolved, shown, MakeOptions(params, maxWidth, 0.0f, scale));
        return {layout.width / scale, layout.height / scale};
    }

    UIContentFit UITextPainter::Check(const UITextParams& params, float width, float height, float scale) {
        UIContentFit fit;
        const StringView shown = ShownText(params);
        Font* resolved = shown.empty() ? nullptr : ResolveFont(params);
        if (!resolved || width <= 0.0f || height <= 0.0f || scale <= 0.0f) {
            return fit;
        }
        const TextLayoutResult& layout = _checkCache.Get(*resolved, shown, MakeOptions(params, width, height, scale));
        fit.hasContent = true;
        fit.fits = !layout.overflowed && !layout.truncated;
        fit.canShrink = params.overflow != TextOverflow::Clip;
        return fit;
    }

}  // namespace BECore
