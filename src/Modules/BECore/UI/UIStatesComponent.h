#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    /**
     * @brief The named states its element takes from variables: `<component type="UIStatesComponent" bind="hinted:puzzle.hinted;warning:timer.low"/>`.
     *
     * A state is on while its variable (`UIVars`) is `true`, beside what `UIElement::SetState` turned on (`UIElement::IsStateOn` answers both), so a canvas follows a change of the
     * variable with no `Invalidate()`. In the template of a list a variable may be a field of the item (`hinted:.hinted`, `.claude/rules/ui-virtual-list.md`). A part that is no `state:variable` is
     * warned about and skipped, and so is what exceeds `kMaxBindings`.
     */
    class UIStatesComponent : public UIComponent {
        BE_CLASS(UIStatesComponent)
    public:
        UIStatesComponent() = default;
        ~UIStatesComponent() override = default;

        /// The most states one element binds: the text comes from a file
        static constexpr size_t kMaxBindings = 16;

        BE_REFLECT_FIELD String bind;  ///< `state:variable` pairs separated by `;`; a state named twice is on while either variable is

        /// Whether a variable bound to @p state is `true` now. Allocates only after a change of `bind`
        [[nodiscard]] bool IsBoundOn(PoolString state) const;

        /// Calls @p visit with the state of each binding whose variable is `true` now; a state bound twice may come twice
        void ForEachBoundOn(FunctionRef<void(PoolString)> visit) const;

        void BindItemTokens(const UIComponent& from, const UIListItemScope& scope) override;

    private:
        struct Binding {
            PoolString state;
            PoolString variable;
        };

        void ParseIfChanged() const;

        mutable String _parsed;  ///< the `bind` that `_bindings` was read from
        mutable Vector<Binding> _bindings;
    };

}  // namespace BECore
