#include "UITouchStickComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIThemes.h>
#include <Generated/UITouchStickComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        /// The largest square in the middle of @p area
        Rect BaseRect(const Rect& area) {
            const float side = std::max(0.0f, std::min(area.w, area.h));
            return {area.x + (area.w - side) * 0.5f, area.y + (area.h - side) * 0.5f, side, side};
        }

    }  // namespace

    UITouchStickComponent::~UITouchStickComponent() {
        Release();
    }

    Vec2 UITouchStickComponent::OffsetAt(const Rect& area, float x, float y) {
        const Rect base = BaseRect(area);
        const float radius = base.w * 0.5f;
        if (!(radius > 0.0f) || !std::isfinite(x) || !std::isfinite(y)) {
            return {};
        }
        const Vec2 offset{(x - (base.x + radius)) / radius, (y - (base.y + radius)) / radius};
        const float length = std::hypot(offset.x, offset.y);
        return length > 1.0f ? offset * (1.0f / length) : offset;
    }

    Vec2 UITouchStickComponent::ApplyDeadzone(const Vec2& offset, float deadzone) {
        const float dead = std::isfinite(deadzone) ? std::clamp(deadzone, 0.0f, 1.0f) : 0.0f;
        const float length = std::hypot(offset.x, offset.y);
        const float reach = std::min(length, 1.0f);
        if (!(reach > dead)) {
            return {};
        }
        return offset * ((reach - dead) / (1.0f - dead) / length);
    }

    Rect UITouchStickComponent::KnobRect(const Rect& area, const Vec2& offset) {
        const Rect base = BaseRect(area);
        const float size = base.w * kKnobShare;
        const float travel = (base.w - size) * 0.5f;
        return {base.x + travel * (1.0f + offset.x), base.y + travel * (1.0f + offset.y), size, size};
    }

    void UITouchStickComponent::DrawSelf(IRenderer& renderer, UIElement& owner) {
        if (owner.rect.IsEmpty()) {
            return;
        }
        Color base = baseColor.a > 0 ? Color(baseColor) : kBaseFallback;
        Color knob = knobColor.a > 0 ? Color(knobColor) : kKnobFallback;
        if (owner.IsDisabled()) {
            base = WithAlpha(base, kDisabledAlpha);
            knob = WithAlpha(knob, kDisabledAlpha);
        } else if (owner.held) {
            knob = ShiftColor(knob, -kPressDarken);
        }
        owner.DrawPart(renderer, BaseRect(owner.rect), base, UIPartShape::Round);
        owner.DrawPart(renderer, KnobRect(owner.rect, _offset), knob, UIPartShape::Round);
    }

    void UITouchStickComponent::OnHold(UIElement& owner, uint32_t which, float x, float y) {
        InputMap& map = CoreManager::GetInputMap();
        WarnOfBadAxis(owner);
        _which = which;
        _releaseCount = map.GetPointerReleaseCount();
        _offset = OffsetAt(owner.rect, x, y);
        const Vec2 value = ApplyDeadzone(_offset, deadzone);
        map.SetPointerAxis(which, axisX, value.x);
        map.SetPointerAxis(which, axisY, value.y);
    }

    void UITouchStickComponent::OnHoldEnd(UIElement& /*owner*/, uint32_t which) {
        if (_which == which) {
            Release();
        }
    }

    void UITouchStickComponent::Release() {
        if (!_which) {
            return;
        }
        const uint32_t which = *_which;
        _which.reset();
        _offset = {};
        InputMap& map = CoreManager::GetInputMap();
        // After a release of all pointers the number may be that of a new hold elsewhere
        if (map.GetPointerReleaseCount() == _releaseCount) {
            map.ReleasePointer(which);
        }
    }

    void UITouchStickComponent::WarnOfBadAxis(const UIElement& owner) {
        if (_warned) {
            return;
        }
        const InputMap& map = CoreManager::GetInputMap();
        for (const PoolString axis : {axisX, axisY}) {
            if (!axis.Empty() && (!map.HasAxis(axis) || map.IsMouseAxis(axis))) {
                _warned = true;
                LOG_WARNING("UITouchStickComponent of '{}': '{}' is {}, the stick does not feed it", owner.name.ToStringView(), axis.ToStringView(),
                            map.HasAxis(axis) ? "a mouse axis" : "no axis of the input map");
                return;
            }
        }
    }

    bool UITouchStickComponent::MakesInteractive() const {
        return true;
    }

    bool UITouchStickComponent::HoldsPointer() const {
        return true;
    }

    void UITouchStickComponent::ApplyTheme(UIThemes& themes) {
        themes.Resolve(baseColor);
        themes.Resolve(knobColor);
    }

}  // namespace BECore
