#include "UIComponent.h"

#include <BECore/UI/UIElement.h>
#include <Generated/UIComponent.gen.hpp>

namespace BECore {

    void UIComponent::DrawSelf(IRenderer& /*renderer*/, UIElement& /*owner*/) {}

    const String* UIComponent::GetTextOverride(const UIElement& /*owner*/) {
        return nullptr;
    }

    bool UIComponent::DrawsOverSubtree() const {
        return false;
    }

    void UIComponent::DrawOverSubtree(IRenderer& /*renderer*/, UIElement& /*owner*/) {}

    UIContentFit UIComponent::CheckContent(const UIElement& /*owner*/, float /*width*/, float /*height*/, float /*scale*/) const {
        return {};
    }

    void UIComponent::OnPress(UIElement& /*owner*/, float /*x*/, float /*y*/) {}

    void UIComponent::OnDrag(UIElement& /*owner*/, float /*x*/, float /*y*/) {}

    void UIComponent::OnClick(UIElement& /*owner*/) {}

    void UIComponent::OnPointerOver(UIElement& /*owner*/, float /*x*/, float /*y*/) {}

    void UIComponent::OnPointerOut(UIElement& /*owner*/) {}

    bool UIComponent::OnWheel(UIElement& /*owner*/, float /*x*/, float /*y*/, float /*dx*/, float /*dy*/) {
        return false;
    }

    bool UIComponent::TakesPointer() const {
        return false;
    }

    bool UIComponent::HoldsPointer() const {
        return false;
    }

    void UIComponent::OnHold(UIElement& /*owner*/, uint32_t /*which*/, float /*x*/, float /*y*/) {}

    void UIComponent::OnHoldEnd(UIElement& /*owner*/, uint32_t /*which*/) {}

    void UIComponent::OnRecycled(UIElement& /*owner*/) {}

    void UIComponent::BindItemTokens(const UIComponent& /*from*/, const UIListItemScope& /*scope*/) {}

    void UIComponent::ApplyTheme(UIThemes& /*themes*/) {}

    bool UIComponent::MakesInteractive() const {
        return false;
    }

    bool UIComponent::ClaimsDrag(const UIElement& /*owner*/, bool /*horizontal*/) const {
        return false;
    }

    bool UIComponent::GivesStateLook() const {
        return false;
    }

    bool UIComponent::IsChecked(const UIElement& /*owner*/) const {
        return false;
    }

}  // namespace BECore
