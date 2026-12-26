#include "UIImageComponent.h"

#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIListItemScope.h>
#include <BECore/UI/UIThemes.h>
#include <Generated/UIImageComponent.gen.hpp>

namespace BECore {

    Color UIImageComponent::GetStateTint(const UIStateLook::State& state, const Optional<UIColor>& repaint) const {
        return UIStateLook::ResolveTint(repaint.value_or(tint), {hoverTint, pressedTint, disabledTint}, state);
    }

    void UIImageComponent::ApplyTheme(UIThemes& themes) {
        themes.Resolve(tint);
        themes.Resolve(hoverTint);
        themes.Resolve(pressedTint);
        themes.Resolve(disabledTint);
    }

    void UIImageComponent::OnRecycled(UIElement& /*owner*/) {
        _tintBlend.Reset();
    }

    void UIImageComponent::DrawSelf(IRenderer& renderer, UIElement& owner) {
        const Optional<UIColor>& repaint = owner.activePaint.tint;
        const Color base = repaint.value_or(tint);
        // A repaintable picture goes on: it fades out to a transparent tint
        if (owner.rect.IsEmpty() || (base.a == 0 && !owner.IsRepaintable())) {
            return;
        }
        ITexture* texture = _sprite.Resolve(sprite);
        if (!texture) {
            return;
        }
        // A transparent tint draws nothing in any visual state
        const Color targetTint = base.a == 0 ? base : GetStateTint(owner.GetVisualState(), repaint);
        const Color& stateTint = owner.FollowState(_tintBlend, targetTint);
        if (stateTint.a == 0) {
            return;
        }
        const Rect source = _sprite.GetSource();
        const Rect target = stretch ? owner.rect : UISprite::FitInto(owner.rect, source);
        material.Load();
        const ScopedDrawMaterial drawMaterial(renderer, material.GetResource(), material.GetValues());
        renderer.DrawTexture(*texture, &source, target.x, target.y, target.w, target.h, stateTint);
    }

    void UIImageComponent::BindItemTokens(const UIComponent& from, const UIListItemScope& scope) {
        if (const auto* part = from.Cast<UIImageComponent>()) {
            scope.BindData(part->sprite, sprite);
        }
    }

}  // namespace BECore
