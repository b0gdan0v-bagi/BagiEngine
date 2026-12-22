#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIStateBlend.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief A number that rolls: `<component type="UICounterComponent" bind="gold"/>` beside a `UITextComponent`.
     *
     * The text component shows the number of the variable instead of its own `text` and keeps the styling, the measure and the check. The first number seen is shown at once; a new
     * one is reached from what is shown in `duration` of game time, with as many decimals as the text of the variable has. At rest it is that text as it is. A text that is no
     * finite number, and a variable nobody set, is shown as it is, and the number after it is shown at once.
     */
    class UICounterComponent : public UIComponent {
        BE_CLASS(UICounterComponent)
    public:
        static constexpr float kDefaultDuration = 0.5f;
        static constexpr float kMaxDuration = 60.0f;  ///< a longer `duration` is cut to this
        static constexpr int kMaxDecimals = 6;        ///< a rolling number shows no more

        UICounterComponent() = default;
        ~UICounterComponent() override = default;

        BE_REFLECT_FIELD PoolString bind;                    ///< the variable shown; empty: no counter
        BE_REFLECT_FIELD float duration = kDefaultDuration;  ///< seconds of a roll; 0: a new number is shown at once

        /// The number was on its way when it was last brought up to the present (`GetTextOverride`, a draw)
        [[nodiscard]] bool IsRolling() const {
            return _blend.IsRunning();
        }

        /// Brings the number to the present game time first, unless the owner has no rect: a counter nobody sees rolls when it is shown. Null before it was ever brought up
        [[nodiscard]] const String* GetTextOverride(const UIElement& owner) override;
        /// Draws nothing: it keeps the number going when no text component asks for it first, and the loop awake while it rolls
        void DrawSelf(IRenderer& renderer, UIElement& owner) override;
        /// The next number is shown at once
        void OnRecycled(UIElement& owner) override;
        void BindItemTokens(const UIComponent& from, const UIListItemScope& scope) override;

    private:
        void Refresh();

        UIBlend<double> _blend;
        String _target;  ///< the text of the variable as last read
        String _rolled;  ///< the number on its way
        Optional<double> _number;
        PoolString _readBind;       ///< `bind` when `_target` was read; empty: never
        uint64_t _readVersion = 0;  ///< `UIVars::GetVersion()` when `_target` was read
        int _decimals = 0;
    };

}  // namespace BECore
