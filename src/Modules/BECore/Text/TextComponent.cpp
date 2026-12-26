#include "TextComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Text/TextRenderer.h>
#include <Generated/TextComponent.gen.hpp>

namespace BECore {

    void TextComponent::OnAttached() {
        ReloadFont();
    }

    void TextComponent::ReloadFont() {
        _fontTried = true;
        _layoutCache.Reset();  // the cached layout belongs to the old fonts

        _fontRequest = FontRequest{_fontPath, _fontFamily, _fontWeight};
        bool known = true;
        const FontChainPaths paths = CoreManager::GetFontAtlasLibrary().ResolveFontChain(_fontRequest, &known);
        if (!known) {
            LOG_WARNING("TextComponent: no font family '{}' in TextConfig.xml, using the default font", _fontFamily.ToStringView());
        }
        if (!_fonts.Load(paths)) {
            LOG_ERROR("TextComponent: cannot load the font '{}'", paths.fonts[0].path.ToStringView());
        }
    }

    void TextComponent::SetText(StringView text) {
        _text.assign(text.data(), text.size());
    }

    void TextComponent::OnDraw() {
        BE_PROFILE_SCOPE("TextComponent::OnDraw");
        const auto& renderer = CoreManager::GetRenderer();
        if (!renderer || _text.empty()) {
            return;
        }
        if (!_fontTried || _fontRequest != FontRequest{_fontPath, _fontFamily, _fontWeight}) {
            ReloadFont();  // first draw, or the path, family or weight changed
        }
        if (_fonts.GetChain().Empty()) {
            return;
        }

        // The text takes the size of the box as the scale leaves it, but does not turn with its node
        const Optional<NodeBox> nodeBox = FindNodeBox(GetNode());
        // A box flattened to nothing shows no text: to the layout a width of 0 is no limit
        if (nodeBox && nodeBox->IsFlat()) {
            return;
        }
        const Rect box = nodeBox ? nodeBox->GetUprightRect() : Rect{};

        // The text is laid out and rasterized in pixels of the raster scale, so that a glyph lands on the pixels it was drawn for (nearly so under a camera zoom)
        const float scale = renderer->GetViewTransform().RasterScale();
        if (scale <= 0.0f) {
            return;
        }
        TextLayoutOptions options;
        options.fontSize = static_cast<float>(FontAtlasLibrary::QuantizeSize(_fontSize * scale));
        options.minFontSize = _minFontSize * scale;
        options.maxWidth = box.w * scale;
        options.maxHeight = box.h * scale;
        options.align = _align;
        options.overflow = _overflow;
        options.wrap = _wrap;
        options.lineSpacing = _lineSpacing;
        const TextLayoutResult& layout = _layoutCache.Get(_fonts.GetChain(), _text, options);
        if (layout.glyphs.empty()) {
            return;
        }

        TextEffects effects;
        effects.outlineColor = _outlineColor;
        effects.shadowColor = _shadowColor;
        if (_outlineWidth > 0.0f && _outlineColor.a > 0) {
            effects.outlineWidth = static_cast<float>(FontAtlasLibrary::QuantizeOutline(_outlineWidth * scale));
        }
        effects.shadowOffsetX = std::round(_shadowOffsetX * scale);
        effects.shadowOffsetY = std::round(_shadowOffsetY * scale);
        const int outlinePixels = effects.HasOutline() ? static_cast<int>(effects.outlineWidth) : 0;
        const TextAtlases atlases = _fonts.GetAtlases(*renderer, layout.fontMask, FontAtlasLibrary::QuantizeSize(layout.fontSize), outlinePixels);

        const bool clip = layout.overflowed && _overflow == TextOverflow::Clip;
        if (clip) {
            renderer->PushClipRect(renderer->GetViewTransform().ToOutput(box.x, box.y, box.w, box.h));
        }
        TextRenderer::Draw(*renderer, atlases, layout, box.x, box.y, _color, effects, scale);
        if (clip) {
            renderer->PopClipRect();
        }
    }

}  // namespace BECore
