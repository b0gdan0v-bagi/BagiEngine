#pragma once

#include <BECore/UI/UIElement.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class UITextComponent;

    /**
     * @brief What a child of a choice group (`UISegmented`, `UIDropdown`) is: the one place that tells a segment or an option apart.
     *
     * An option is any element with a `UIInputClicker` (a composed button, with or without an icon). The groups ask only this. Nothing allocates: the answers are views and references into the
     * element or `UIVars`.
     */
    namespace UIChoice {

        /// An element that has a `UIInputClicker`
        [[nodiscard]] bool IsOption(const UIElement& element);

        /// The value the option goes out with: the `value` of the clicker; empty for a non-option
        [[nodiscard]] PoolString GetValue(const UIElement& element);

        /// The element or its first descendant that has a `UITextComponent` (depth first, never into a descendant that has a clicker of its own); null when there is none
        [[nodiscard]] const UIElement* FindCaptionElement(const UIElement& element);

        /// The `UITextComponent` of FindCaptionElement(); null when there is none
        [[nodiscard]] const UITextComponent* FindCaption(const UIElement& element);

        /// The caption of the option: the `text` of FindCaption(); empty when there is none. The reference stays valid as long as the element and its tree do
        [[nodiscard]] const String& GetText(const UIElement& element);

        /// The `UIVars` text of the variable a group is bound to; empty when @p bind is empty or the variable is not set
        [[nodiscard]] StringView GetBoundValue(PoolString bind);

        /// Whether @p option goes out with @p value; false for an empty @p value, so that nothing is chosen while the variable is empty
        [[nodiscard]] bool HasValue(const UIElement& option, StringView value);

        /// The state a group writes on its direct options: `selected` as @p isChosen answers, `groupDisabled` as @p disabled says
        void SyncOptions(UIElement& group, FunctionRef<bool(const UIElement&)> isChosen, bool disabled);

    }  // namespace UIChoice

}  // namespace BECore
