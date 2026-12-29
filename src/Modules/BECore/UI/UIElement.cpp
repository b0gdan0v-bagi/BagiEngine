#include "UIElement.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIBoxTextureCache.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UISettings.h>
#include <BECore/UI/UIStatesComponent.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UITooltipComponent.h>
#include <Generated/UIElement.gen.hpp>

namespace BECore {

    namespace {

        /// The element whose caption gives the accent of @p element: itself with a `UITextComponent`, else its first child with one, else null
        template <typename TElement>
        TElement* FindAccentSource(TElement& element) {
            if (element.template GetComponent<UITextComponent>()) {
                return &element;
            }
            for (const auto& child : element.children) {
                if (child->template GetComponent<UITextComponent>()) {
                    return child.Get();
                }
            }
            return nullptr;
        }

    }  // namespace

    IntrusivePtr<UIElement> UIElement::AddChild(PoolString childName) {
        auto child = New<UIElement>();
        child->name = childName;
        children.push_back(child);
        return child;
    }

    UIElement* UIElement::FindByName(PoolString searched) {
        if (name == searched) {
            return this;
        }
        for (const auto& child : children) {
            if (UIElement* found = child->FindByName(searched)) {
                return found;
            }
        }
        return nullptr;
    }

    const UIElement* UIElement::FindParentOf(const UIElement& searched) const {
        for (const auto& child : children) {
            if (child.Get() == &searched) {
                return this;
            }
            if (const UIElement* found = child->FindParentOf(searched)) {
                return found;
            }
        }
        return nullptr;
    }

    bool UIElement::HoldsComponent(StringView typeName) const {
        return eastl::any_of(components.begin(), components.end(), [typeName](const IntrusivePtr<UIComponent>& component) { return component && component->GetTypeMeta().typeName == typeName; });
    }

    bool UIElement::HasInSubtree(const UIElement& searched) const {
        if (this == &searched) {
            return true;
        }
        for (const auto& child : GetShownChildren()) {
            if (child->HasInSubtree(searched)) {
                return true;
            }
        }
        return false;
    }

    bool UIElement::FindPathTo(const UIElement& searched, Vector<IntrusivePtr<UIElement>>& path) {
        path.push_back(IntrusivePtr<UIElement>(this));
        if (this == &searched) {
            return true;
        }
        for (const auto& child : GetShownChildren()) {
            if (child->FindPathTo(searched, path)) {
                return true;
            }
        }
        path.pop_back();
        return false;
    }

    void UIElement::Initialize() {
        opacity = IRenderer::ClampOpacity(opacity);
        // The second of a type is dropped, as `AddComponent` would never have made it
        for (size_t i = 0; i < components.size(); ++i) {
            const auto typeName = components[i]->GetTypeMeta().typeName;
            for (size_t j = 0; j < i; ++j) {
                if (components[j]->GetTypeMeta().typeName == typeName) {
                    LOG_WARNING("UIElement '{}': a second {} is ignored, an element holds one component of each type", name.ToStringView(), typeName);
                    components.erase(components.begin() + static_cast<ptrdiff_t>(i));
                    --i;
                    break;
                }
            }
        }
    }

    void UIElement::Recycle() {
        ++recycleStamp;
        hovered = false;
        pressed = false;
        _lookBlend.Reset();
        _opacityBlend.Reset();
        if (!_states.empty()) {
            _states.clear();
            CoreManager::GetUIEnvironment().NoteStatesChanged();
        }
        if (HasPopupChildren()) {
            ClosePopup();
        }
        if (UIScrollView* view = AsScrollView()) {
            view->ResetScroll();
        }
        for (const auto& component : components) {
            component->OnRecycled(*this);
        }
    }

    void UIElement::SetState(PoolString state, bool on) {
        const auto it = eastl::find(_states.begin(), _states.end(), state);
        if (state.Empty() || (it != _states.end()) == on) {
            return;
        }
        if (on) {
            _states.push_back(state);
        } else {
            _states.erase(it);
        }
        CoreManager::GetUIEnvironment().NoteStatesChanged();
        CoreManager::GetFrameDemand().Request();
    }

    bool UIElement::IsStateOn(PoolString state) const {
        if (eastl::find(_states.begin(), _states.end(), state) != _states.end()) {
            return true;
        }
        const UIStatesComponent* bound = GetComponent<UIStatesComponent>();
        return bound && bound->IsBoundOn(state);
    }

    void UIElement::ForEachStateOn(FunctionRef<void(PoolString)> visit) const {
        for (const PoolString state : _states) {
            visit(state);
        }
        if (const UIStatesComponent* bound = GetComponent<UIStatesComponent>()) {
            bound->ForEachBoundOn(visit);
        }
    }

    void UIElement::BindItemTokens(const UIElement& from, const UIListItemScope& scope) {
        const size_t count = std::min(components.size(), from.components.size());
        for (size_t i = 0; i < count; ++i) {
            components[i]->BindItemTokens(*from.components[i], scope);
        }
    }

    bool UIElement::IsInteractive() const {
        if (interactive) {
            return true;
        }
        return std::any_of(components.begin(), components.end(), [](const auto& component) { return component->MakesInteractive(); });
    }

    bool UIElement::TakesPointer() const {
        return std::any_of(components.begin(), components.end(), [](const auto& component) { return component->TakesPointer(); });
    }

    bool UIElement::HoldsPointer() const {
        return std::any_of(components.begin(), components.end(), [](const auto& component) { return component->HoldsPointer(); });
    }

    bool UIElement::ClaimsDrag(bool horizontal) const {
        return std::any_of(components.begin(), components.end(), [this, horizontal](const auto& component) { return component->ClaimsDrag(*this, horizontal); });
    }

    bool UIElement::OwnsState() const {
        return stateOwner || GetComponent<UIInputClicker>() != nullptr || HoldsPointer();
    }

    void UIElement::SetInheritedState(const UIStateLook::State* state, float duration) {
        _hasInheritedState = state != nullptr;
        if (state) {
            _inheritedState = *state;
            _inheritedDuration = duration;
        }
    }

    float UIElement::GetStateDuration() const {
        if (_hasInheritedState && !OwnsState()) {
            return _inheritedDuration;
        }
        // A negative number (and a NaN) is "the setting"
        return stateDuration >= 0.0f ? UISettings::ClampStateTransition(stateDuration) : CoreManager::GetUIEnvironment().GetSettings().stateTransition;
    }

    template <typename T>
    const T& UIElement::FollowState(UIBlend<T>& blend, const T& target) const {
        const double now = CoreManager::GetTime().GetTotalTime();
        const T& shown = blend.Follow(target, now, GetStateDuration(), UIStateLook::kTransitionEase);
        if (blend.IsRunning()) {
            CoreManager::GetFrameDemand().WakeAtGameTime(now);  // the next frame in which game time moves
        }
        return shown;
    }

    template const Color& UIElement::FollowState<Color>(UIBlend<Color>&, const Color&) const;
    template const UIStateLook::Look& UIElement::FollowState<UIStateLook::Look>(UIBlend<UIStateLook::Look>&, const UIStateLook::Look&) const;
    template const double& UIElement::FollowState<double>(UIBlend<double>&, const double&) const;

    float UIElement::ShownOpacity() {
        const double target = IRenderer::ClampOpacity(activePaint.opacity.value_or(opacity));
        return static_cast<float>(_repaintable ? FollowState(_opacityBlend, target) : target);
    }

    const UIStateLook::Look& UIElement::ShownLook(const UIStateLook::Look& target) {
        return FollowState(_lookBlend, target);
    }

    UIStateLook::State UIElement::GetVisualState() const {
        if (_hasInheritedState && !OwnsState()) {
            return _inheritedState;
        }
        // A press that moved off the element is not shown as pressed: letting go there does nothing
        const bool checked = std::any_of(components.begin(), components.end(), [this](const auto& component) { return component->IsChecked(*this); });
        return {hovered, (pressed && hovered) || held, IsDisabled(), selected, checked};
    }

    bool UIElement::IsDisabled() const {
        if (groupDisabled) {
            return true;
        }
        const UIInputClicker* clicker = GetComponent<UIInputClicker>();
        return clicker && clicker->disabled;
    }

    const String* UIElement::GetTextOverride() const {
        for (const auto& component : components) {
            if (const String* text = component->GetTextOverride(*this)) {
                return text;
            }
        }
        return nullptr;
    }

    const String& UIElement::GetTooltipText() const {
        static const String none;
        const UITooltipComponent* tooltip = GetComponent<UITooltipComponent>();
        return tooltip ? tooltip->text : none;
    }

    UIStateLook::Look UIElement::GetBaseLook() const {
        UIStateLook::Look look{box, activePaint.color.value_or(color), {}};
        activePaint.ApplyTo(look.box);
        look.gradientEnd = look.box.gradientColor;
        return look;
    }

    UIStateLook::Look UIElement::GetStateLook() const {
        const UIStateLook::Look base = GetBaseLook();
        const UIStateLook::Colors stateColors{activePaint.hoverColor.value_or(hoverColor), activePaint.pressedColor.value_or(pressedColor), activePaint.disabledColor.value_or(disabledColor),
                                              activePaint.selectedColor.value_or(selectedColor)};
        return UIStateLook::ResolveBox(base.box, base.fill, stateColors, GetVisualState(), GetStateAccent());
    }

    Color UIElement::GetStateAccent() const {
        const UIElement* source = FindAccentSource(*this);
        // White: the accent of a box without a caption
        return source ? source->activePaint.textColor.value_or(source->GetComponent<UITextComponent>()->textColor) : kWhite;
    }

    void UIElement::ResolveAccentTheme(UIThemes& themes) {
        UIElement* source = FindAccentSource(*this);
        if (source && source != this) {
            source->ResolveTheme(themes);
        }
    }

    bool UIElement::GivesStateLook() const {
        if (std::any_of(components.begin(), components.end(), [](const auto& component) { return component->GivesStateLook(); })) {
            return true;
        }
        // A clicker that reaches here has `stateLook="false"`, which keeps the box of a row still too
        return stateOwner && !GetComponent<UIInputClicker>();
    }

    void UIElement::DrawStateBox(IRenderer& renderer) {
        const UIStateLook::Look target = GetStateLook();
        const UIStateLook::Look& look = ShownLook(target);
        DrawBox(renderer, look.box, look.fill, look.gradientEnd);
        if (!selected) {
            return;
        }
        const Rect bar = UIStateLook::SelectedBar(rect, box);
        if (!bar.IsEmpty()) {
            const Color accent = GetStateAccent();
            renderer.DrawFilledRect(bar.x, bar.y, bar.w, bar.h, IsDisabled() ? WithAlpha(accent, kDisabledAlpha) : accent);
        }
    }

    void UIElement::DrawComponents(IRenderer& renderer) {
        // By index and with a copy of the pointer: a component that changes the list while it draws does not invalidate the loop
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            component->DrawSelf(renderer, *this);
        }
    }

    bool UIElement::DrawsOverSubtree() const {
        return std::any_of(components.begin(), components.end(), [](const auto& component) { return component->DrawsOverSubtree(); });
    }

    void UIElement::DrawComponentsOverSubtree(IRenderer& renderer) {
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            if (component->DrawsOverSubtree()) {
                component->DrawOverSubtree(renderer, *this);
            }
        }
    }

    void UIElement::ResolveTheme(UIThemes& themes) {
        if (!IsThemeStale(themes.GetVersion())) {
            return;
        }
        ApplyTheme(themes);
        _themeVersion = themes.GetVersion();
    }

    void UIElement::ApplyTheme(UIThemes& themes) {
        themes.Resolve(color);
        themes.Resolve(hoverColor);
        themes.Resolve(pressedColor);
        themes.Resolve(disabledColor);
        themes.Resolve(selectedColor);
        box.ResolveTheme(themes);
        activePaint.ResolveTheme(themes);
        for (const auto& component : components) {
            component->ApplyTheme(themes);
        }
    }

    void UIElement::OnClick() {
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            component->OnClick(*this);
        }
    }

    void UIElement::OnPress(float x, float y) {
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            component->OnPress(*this, x, y);
        }
    }

    void UIElement::OnDrag(float x, float y) {
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            component->OnDrag(*this, x, y);
        }
    }

    void UIElement::OnPointerOver(float x, float y) {
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            component->OnPointerOver(*this, x, y);
        }
    }

    void UIElement::OnPointerOut() {
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            component->OnPointerOut(*this);
        }
    }

    void UIElement::OnHold(uint32_t which, float x, float y) {
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            component->OnHold(*this, which, x, y);
        }
    }

    void UIElement::OnHoldEnd(uint32_t which) {
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            component->OnHoldEnd(*this, which);
        }
    }

    bool UIElement::OnWheel(float x, float y, float dx, float dy) {
        for (size_t i = 0; i < components.size(); ++i) {
            const IntrusivePtr<UIComponent> component = components[i];
            if (component->OnWheel(*this, x, y, dx, dy)) {
                return true;
            }
        }
        return false;
    }

    void UIElement::DrawBox(IRenderer& renderer, const UIBoxStyle& boxStyle, const Color& fill, const Color& gradientEnd) {
        DrawBoxIn(renderer, rect, boxStyle, fill, gradientEnd);
    }

    void UIElement::DrawBoxIn(IRenderer& renderer, const Rect& area, const UIBoxStyle& boxStyle, const Color& fill, const Color& gradientEnd) {
        if (area.IsEmpty()) {
            return;
        }
        if (!boxStyle.HasEffect()) {
            if (fill.a > 0) {
                renderer.DrawFilledRect(area.x, area.y, area.w, area.h, fill);
            }
            return;
        }

        const GeometryDetail detail = renderer.GetGeometryDetail();
        // A renderer that pays for every triangle draws the box as blits of a cached texture; what cannot be one is the mesh below
        if (detail == GeometryDetail::Reduced && CoreManager::GetUIBoxTextureCache().Draw(renderer, area, boxStyle, fill, gradientEnd)) {
            return;
        }
        const float pixelsPerUnit = renderer.GetViewTransform().scale;
        // Scratch, not the frame arena: the mesh dies with this call, and one of a shadowed box is large
        const ScratchScope scratch;
        ArenaVector<GeometryVertex> vertices;
        ArenaVector<int> indices;
        {
            BE_PROFILE_SCOPE("UIElement::DrawBoxIn");
            UIBoxMesh::AppendBox(vertices, indices, area, boxStyle.MakePaint(fill, gradientEnd), pixelsPerUnit, detail);
        }
        if (!vertices.empty()) {
            renderer.DrawGeometry(nullptr, vertices, indices, 0.0f, 0.0f);
        }
    }

    void UIElement::DrawPart(IRenderer& renderer, const Rect& area, const Color& fill, UIPartShape shape) {
        if (shape == UIPartShape::Square) {
            renderer.DrawFilledRect(area.x, area.y, area.w, area.h, fill);
            return;
        }
        UIBoxStyle round;
        round.cornerRadius = UICorners::Uniform(std::min(area.w, area.h) * 0.5f);
        DrawBoxIn(renderer, area, round, fill, fill);
    }

    void UIElement::DrawFrame(IRenderer& renderer, const Color& color, float width) {
        UIBoxStyle frame;
        frame.cornerRadius = box.cornerRadius;
        frame.borderWidth = width;
        frame.borderColor = color;
        const Color none{0, 0, 0, 0};
        DrawBoxIn(renderer, rect, frame, none, none);
    }

    void UIElement::DrawSelf(IRenderer& renderer) {
        if (GivesStateLook()) {
            DrawStateBox(renderer);
            return;
        }
        if (!_repaintable) {
            // No variant paints it, so the authored box is the look, with no copy of it each draw
            DrawBox(renderer, box, color, box.gradientColor);
            return;
        }
        const UIStateLook::Look target = GetBaseLook();
        const UIStateLook::Look& look = ShownLook(target);
        DrawBox(renderer, look.box, look.fill, look.gradientEnd);
    }

    UIContentFit UIElement::CheckContent(float width, float height, float scale) const {
        bool hasContent = false;
        bool defect = false;  // a part that does not fit and cannot shrink
        bool shrunk = false;  // a part that does not fit but cuts or shrinks its content
        for (const auto& component : components) {
            const UIContentFit fit = component->CheckContent(*this, width, height, scale);
            if (!fit.hasContent) {
                continue;
            }
            hasContent = true;
            if (!fit.fits) {
                (fit.canShrink ? shrunk : defect) = true;
            }
        }
        return {hasContent, !defect && !shrunk, shrunk && !defect};
    }

}  // namespace BECore
