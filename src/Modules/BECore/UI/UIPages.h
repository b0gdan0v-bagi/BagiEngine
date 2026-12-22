#pragma once

#include <BECore/UI/UIElement.h>

namespace BECore {

    /**
     * @brief Tab pages: of its direct children one is shown (`<element type="UIPages" bind="tab">`), each child a page whose value is its `name`.
     *
     * The page shown is the child named like the value of the `UIVars` variable `bind`; when none is (an unset variable, an unknown value, an empty `bind`), the first
     * visible child. Choosing is layout, not paint: the other children get `active.visible` false right after the variants are applied, so draw, hit test, validator, popups,
     * text focus and transitions treat them as hidden. The shown page keeps what `visible` and the variants say, so a hidden one stays hidden. The next
     * `UICanvasLayout::Update` notices a change of the variable, with no `Invalidate()`.
     *
     * The pages own no choice: the tab bar is a `UISegmented` on the same variable, and the app sets it on the action of a segment.
     */
    class UIPages : public UIElement {
        BE_CLASS(UIPages)
    public:
        UIPages() = default;
        ~UIPages() override = default;

        BE_REFLECT_FIELD PoolString bind;  ///< the variable that holds the `name` of the page to show

        [[nodiscard]] UIPages* AsPages() override {
            return this;
        }

        /// The direct child whose `name` is the value of the variable, hidden or not; null when there is none. Allocates and interns nothing
        [[nodiscard]] UIElement* FindNamedPage() const;

        /// The layout's step: sets `active.visible` false on every direct child but the shown one. Only right after `active` was reset from the variants, since the fallback
        /// reads it. @return FindNamedPage()
        UIElement* HideOtherPages();
    };

}  // namespace BECore
