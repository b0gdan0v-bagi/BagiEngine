#include "UIBadgeComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UIListItemScope.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIVars.h>
#include <Generated/UIBadgeComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr float kTextShare = 0.65f;  // of the height of the pill: the font size of the count
        constexpr float kPillAir = 0.5f;     // of the height of the pill: what the text keeps from the two ends together

    }  // namespace

    uint32_t UIBadgeComponent::GetCount() {
        const UIVars& vars = CoreManager::GetUIVars();
        if (bind != _countedBind || vars.GetVersion() != _countedVersion) {
            _count = vars.CountUnder(bind);
            _countedBind = bind;
            _countedVersion = vars.GetVersion();
        }
        return _count;
    }

    void UIBadgeComponent::DrawOverSubtree(IRenderer& renderer, UIElement& owner) {
        const uint32_t count = GetCount();
        if (count == 0 || owner.rect.IsEmpty()) {
            return;
        }
        // Both are false for a NaN, which then means the default
        const float standard = kind == UIBadgeKind::Count ? kCountSize : kDotSize;
        const float height = size > 0.0f ? std::min(size, kMaxSize) : standard;
        const Vec2 centre{owner.rect.x + owner.rect.w + UIBounds::Bound(offsetX), owner.rect.y + UIBounds::Bound(offsetY)};
        Rect area{centre.x - height * 0.5f, centre.y - height * 0.5f, height, height};
        if (kind == UIBadgeKind::Dot) {
            owner.DrawPart(renderer, area, color, UIPartShape::Round);
            return;
        }

        if (count != _textCount) {
            _textCount = count;
            _text.clear();
            if (count > kMaxShown) {
                FormatTo(eastl::back_inserter(_text), "{}+", kMaxShown);
            } else {
                FormatTo(eastl::back_inserter(_text), "{}", count);
            }
        }
        UITextParams params;
        params.text = StringView(_text);
        params.literal = true;
        params.fontSize = height * kTextShare;
        params.minFontSize = 0.0f;
        params.align = TextAlign::Center;
        params.verticalAlign = UIVerticalAlign::Center;
        params.overflow = TextOverflow::Clip;
        params.wrap = false;
        const float textWidth = _painter.Measure(params, UIBounds::kMaxExtent, renderer.GetViewTransform().RestScale()).x;
        area.w = std::max(height, textWidth + height * kPillAir);
        area.x = centre.x - area.w * 0.5f;
        owner.DrawPart(renderer, area, color, UIPartShape::Round);
        _painter.Draw(renderer, params, area, textColor, textColor);
    }

    void UIBadgeComponent::ApplyTheme(UIThemes& themes) {
        themes.Resolve(color);
        themes.Resolve(textColor);
    }

    void UIBadgeComponent::BindItemTokens(const UIComponent& from, const UIListItemScope& scope) {
        if (const auto* part = from.Cast<UIBadgeComponent>()) {
            scope.BindName(part->bind, bind);
        }
    }

}  // namespace BECore
