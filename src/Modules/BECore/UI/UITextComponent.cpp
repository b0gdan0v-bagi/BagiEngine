#include "UITextComponent.h"

#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIListItemScope.h>
#include <BECore/UI/UIThemes.h>
#include <Generated/UITextComponent.gen.hpp>

namespace BECore {

    const String& UITextComponent::ShownText(const UIElement& owner, const String& own) {
        const String* replacement = owner.GetTextOverride();
        return replacement ? *replacement : own;
    }

    UITextParams UITextComponent::MakeParams(float fontSize, const String& shown) const {
        UITextParams params;
        params.text = StringView(shown);
        params.font = font;
        params.fontFamily = fontFamily;
        params.fontWeight = fontWeight;
        params.fontSize = fontSize;
        params.align = align;
        params.verticalAlign = verticalAlign;
        params.overflow = overflow;
        params.wrap = wrap;
        params.lineSpacing = lineSpacing;
        params.minFontSize = minFontSize;
        params.effects = textEffects;
        return params;
    }

    Color UITextComponent::GetStateColor(const UIStateLook::State& state, const Optional<UIColor>& repaint) const {
        const Color base = repaint.value_or(textColor);
        const auto given = [&](const UIColor& stateColor) { return stateColor.a > 0 ? Color(stateColor) : base; };
        if (state.disabled) {
            return fadeWhenDisabled && disabledTextColor.a == 0 ? WithAlpha(base, kDisabledAlpha) : given(disabledTextColor);
        }
        if (state.pressed) {
            return given(pressedTextColor);
        }
        if (state.selected) {
            return given(selectedTextColor);
        }
        if (state.hovered) {
            return given(hoverTextColor);
        }
        return base;
    }

    void UITextComponent::ApplyTheme(UIThemes& themes) {
        themes.Resolve(textColor);
        themes.Resolve(hoverTextColor);
        themes.Resolve(pressedTextColor);
        themes.Resolve(disabledTextColor);
        themes.Resolve(selectedTextColor);
        textEffects.ResolveTheme(themes);
    }

    void UITextComponent::DrawSelf(IRenderer& renderer, UIElement& owner) {
        const Optional<UIColor>& repaint = owner.activePaint.textColor;
        const Color targetColor = GetStateColor(owner.GetVisualState(), repaint);
        const Color& stateColor = owner.FollowState(_colorBlend, targetColor);
        _painter.Draw(renderer, MakeParams(owner.active.fontSize, ShownText(owner, text)), owner.GetComponentArea(), stateColor, repaint.value_or(textColor));
    }

    void UITextComponent::OnRecycled(UIElement& /*owner*/) {
        _colorBlend.Reset();
    }

    UIContentFit UITextComponent::CheckContent(const UIElement& owner, float width, float height, float scale) const {
        return _painter.Check(MakeParams(owner.active.fontSize, ShownText(owner, text)), width, height, scale);
    }

    StringView UITextComponent::GetDisplayText() const {
        return _painter.GetDisplayText(StringView(text));
    }

    StringView UITextComponent::GetDisplayText(const UIElement& owner) const {
        const String& shown = ShownText(owner, text);
        return _painter.GetDisplayText(StringView(shown));
    }

    Vec2 UITextComponent::MeasureText(const UIElement& owner, float maxWidth, float scale) const {
        return _painter.Measure(MakeParams(owner.active.fontSize, ShownText(owner, text)), maxWidth, scale);
    }

    PoolString UITextComponent::GetResolvedFontPath() const {
        return _painter.GetResolvedFontPath(MakeParams(0.0f, text));
    }

    void UITextComponent::BindItemTokens(const UIComponent& from, const UIListItemScope& scope) {
        if (const auto* part = from.Cast<UITextComponent>()) {
            scope.BindText(part->text, text);
        }
    }

}  // namespace BECore
