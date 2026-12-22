#include "UICounterComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIListItemScope.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/UI/UIVars.h>
#include <Generated/UICounterComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr EaseType kRollEase = EaseType::QuadOut;

        /// The digits after the point of @p text, at most `kMaxDecimals`: 2 for "1.50"
        int CountDecimals(StringView text) {
            const size_t point = text.find('.');
            if (point == StringView::npos) {
                return 0;
            }
            int decimals = 0;
            for (size_t i = point + 1; i < text.size() && text[i] >= '0' && text[i] <= '9' && decimals < UICounterComponent::kMaxDecimals; ++i) {
                ++decimals;
            }
            return decimals;
        }

    }  // namespace

    void UICounterComponent::Refresh() {
        const UIVars& vars = CoreManager::GetUIVars();
        if (bind != _readBind || vars.GetVersion() != _readVersion) {
            if (bind != _readBind) {
                _blend.Reset();
            }
            _readBind = bind;
            _readVersion = vars.GetVersion();
            const StringView text = vars.Get(bind);
            _target.assign(text.data(), text.size());
            _number = UIText::ParseFiniteDouble(text);
            _decimals = CountDecimals(text);
        }
        if (!_number) {
            _blend.Reset();
            return;
        }
        // A NaN fails the comparison and snaps, like 0
        const float length = duration > 0.0f ? std::min(duration, kMaxDuration) : 0.0f;
        const double shown = _blend.Update(*_number, CoreManager::GetTime().GetTotalTime(), length, kRollEase);
        if (_blend.IsRunning()) {
            // What would round to zero is written as zero, with no minus sign
            const double roundsToZero = 0.5 * std::pow(10.0, -_decimals);
            _rolled.clear();
            FormatTo(eastl::back_inserter(_rolled), "{:.{}f}", std::abs(shown) < roundsToZero ? 0.0 : shown, _decimals);
        }
    }

    void UICounterComponent::OnRecycled(UIElement& /*owner*/) {
        _blend.Reset();
        _readBind = {};  // read again, also with no change of the variables
    }

    const String* UICounterComponent::GetTextOverride(const UIElement& owner) {
        if (bind.Empty()) {
            return nullptr;
        }
        if (!owner.rect.IsEmpty()) {
            Refresh();
        }
        if (_readBind.Empty()) {
            return nullptr;
        }
        return _blend.IsRunning() ? &_rolled : &_target;
    }

    void UICounterComponent::DrawSelf(IRenderer& /*renderer*/, UIElement& owner) {
        // With no rect the number is not brought up to date, so a roll left there would ask for frames for ever
        if (bind.Empty() || owner.rect.IsEmpty()) {
            return;
        }
        Refresh();
        if (_blend.IsRunning()) {
            CoreManager::GetFrameDemand().WakeAtGameTime(CoreManager::GetTime().GetTotalTime());  // the next frame in which game time moves
        }
    }

    void UICounterComponent::BindItemTokens(const UIComponent& from, const UIListItemScope& scope) {
        if (const auto* part = from.Cast<UICounterComponent>()) {
            scope.BindName(part->bind, bind);
        }
    }

}  // namespace BECore
