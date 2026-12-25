#include "UIPaintOverride.h"

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UIAttributeIO.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UIThemes.h>

namespace BECore {

    namespace {

        template <typename T>
        void Take(const Optional<T>& from, Optional<T>& to) {
            if (from) {
                to = from;
            }
        }

        void Resolve(UIThemes& themes, Optional<UIColor>& color) {
            if (color) {
                themes.Resolve(*color);
            }
        }

        void SaveShadow(ISerializer& s, StringView key, const Optional<UIPaintShadow>& shadow) {
            if (shadow) {
                UIAttr::WriteShadow(s, key, shadow->spec, shadow->colorToken);
            }
        }

        void LoadShadow(IDeserializer& d, StringView key, Optional<UIPaintShadow>& out) {
            UIPaintShadow shadow;
            if (UIAttr::ReadShadow(d, key, shadow.spec, shadow.colorToken)) {
                out = shadow;
            }
        }

    }  // namespace

    void UIPaintOverride::MergeInto(UIPaintOverride& target) const {
        Take(color, target.color);
        Take(hoverColor, target.hoverColor);
        Take(pressedColor, target.pressedColor);
        Take(disabledColor, target.disabledColor);
        Take(selectedColor, target.selectedColor);
        Take(gradientColor, target.gradientColor);
        Take(borderColor, target.borderColor);
        Take(borderWidth, target.borderWidth);
        Take(highlight, target.highlight);
        Take(shadow, target.shadow);
        Take(glow, target.glow);
        Take(opacity, target.opacity);
        Take(textColor, target.textColor);
        Take(tint, target.tint);
    }

    void UIPaintOverride::ApplyTo(UIBoxStyle& box) const {
        box.gradientColor = gradientColor.value_or(box.gradientColor);
        box.borderColor = borderColor.value_or(box.borderColor);
        box.borderWidth = borderWidth.value_or(box.borderWidth);
        box.highlight = highlight.value_or(box.highlight);
        if (shadow) {
            box.shadow = shadow->spec;
            box.shadowColorToken = shadow->colorToken;
        }
        if (glow) {
            box.glow = glow->spec;
            box.glowColorToken = glow->colorToken;
        }
    }

    void UIPaintOverride::ResolveTheme(UIThemes& themes) {
        Resolve(themes, color);
        Resolve(themes, hoverColor);
        Resolve(themes, pressedColor);
        Resolve(themes, disabledColor);
        Resolve(themes, selectedColor);
        Resolve(themes, gradientColor);
        Resolve(themes, borderColor);
        Resolve(themes, highlight);
        Resolve(themes, textColor);
        Resolve(themes, tint);
        if (shadow) {
            UIBoxStyle::ResolveShadowColor(themes, shadow->colorToken, shadow->spec.color);
        }
        if (glow) {
            UIBoxStyle::ResolveShadowColor(themes, glow->colorToken, glow->spec.color);
        }
    }

    void UIPaintOverride::Serialize(ISerializer& s) const {
        UIAttr::WriteOptional(s, "color", color);
        UIAttr::WriteOptional(s, "hoverColor", hoverColor);
        UIAttr::WriteOptional(s, "pressedColor", pressedColor);
        UIAttr::WriteOptional(s, "disabledColor", disabledColor);
        UIAttr::WriteOptional(s, "selectedColor", selectedColor);
        UIAttr::WriteOptional(s, "gradientColor", gradientColor);
        UIAttr::WriteOptional(s, "borderColor", borderColor);
        UIAttr::WriteOptional(s, "borderWidth", borderWidth);
        UIAttr::WriteOptional(s, "highlight", highlight);
        SaveShadow(s, "shadow", shadow);
        SaveShadow(s, "glow", glow);
        UIAttr::WriteOptional(s, "opacity", opacity);
        UIAttr::WriteOptional(s, "textColor", textColor);
        UIAttr::WriteOptional(s, "tint", tint);
    }

    void UIPaintOverride::Deserialize(IDeserializer& d) {
        UIAttr::ReadOptional(d, "color", color);
        UIAttr::ReadOptional(d, "hoverColor", hoverColor);
        UIAttr::ReadOptional(d, "pressedColor", pressedColor);
        UIAttr::ReadOptional(d, "disabledColor", disabledColor);
        UIAttr::ReadOptional(d, "selectedColor", selectedColor);
        UIAttr::ReadOptional(d, "gradientColor", gradientColor);
        UIAttr::ReadOptional(d, "borderColor", borderColor);
        UIAttr::ReadOptional(d, "borderWidth", borderWidth);
        UIAttr::ReadOptional(d, "highlight", highlight);
        LoadShadow(d, "shadow", shadow);
        LoadShadow(d, "glow", glow);
        UIAttr::ReadOptional(d, "opacity", opacity);
        UIAttr::ReadOptional(d, "textColor", textColor);
        UIAttr::ReadOptional(d, "tint", tint);
        if (borderWidth) {
            borderWidth = std::max(0.0f, UIBounds::Bound(*borderWidth));
        }
        if (opacity) {
            opacity = IRenderer::ClampOpacity(*opacity);
        }
    }

}  // namespace BECore
