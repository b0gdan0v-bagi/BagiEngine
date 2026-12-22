#pragma once

#include <BECore/RefCounted/RefCounted.h>
#include <cstdint>

namespace BECore {

    class UIElement;

    /**
     * @brief The data of a UIListView: how many items there are and what each one shows. Given to a list with `UIListView::SetSource`.
     *
     * The list holds the source by reference count, so **a source holds no pointer to the canvas, its node or the list**: that would be a cycle that keeps both alive.
     */
    class UIListSource : public RefCounted {
    public:
        /// How many items there are; a list shows at most `UIListView::kMaxItemCount` of them
        [[nodiscard]] virtual uint32_t GetCount() const = 0;

        /// Moves when what some item shows changes: at its next draw the list binds its shown items again in place, with no `Invalidate()`, and what the pointer or the keyboard did with them stays
        [[nodiscard]] virtual uint64_t GetVersion() const = 0;

        /**
         * @brief Writes item @p index (below `GetCount()`) into @p item, a copy of the list's item template that shows another index a moment later.
         *
         * It **adds and removes no element or component**, and it **writes every field it ever writes, for any index**: what one index wrote stays in the element for the next one that is
         * not told otherwise. The list wrote the template's tokens first (`UIListItemScope`), so what the source writes stands. Of the style only `style.visible` reaches the screen, and only where no
         * variant decides it. It runs while a list scrolls, so a scroll allocates what this does.
         */
        virtual void BindItem(uint32_t index, UIElement& item) = 0;
    };

}  // namespace BECore
