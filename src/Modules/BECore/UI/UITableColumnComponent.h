#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/UI/UIComponent.h>

namespace BECore {

    /// Which way the rows are sorted by a column
    CORE_ENUM(UITableSort, uint8_t, None, Ascending, Descending)

    /**
     * @brief What a header cell of a `UITable` does: sorts by a click (`.claude/rules/ui-table.md`). `<component type="UITableColumnComponent" sortKey="score"/>`.
     *
     * A click emits `InputEvents::ActionEvent(sortAction of the table, sortKey)`, or `"-" + sortKey` when the variable `sortBind` of the table already says `sortKey`. Nothing is sorted
     * here: whoever owns the rows does it and writes the variable. While the variable names `sortKey`, with or without the `-`, the component draws a triangle at the right of its element.
     *
     * The element is `IsInteractive()` and shows the state look when the column is sortable or resizable.
     */
    class UITableColumnComponent : public UIComponent {
        BE_CLASS(UITableColumnComponent)
    public:
        UITableColumnComponent() = default;
        ~UITableColumnComponent() override = default;

        BE_REFLECT_FIELD PoolString sortKey;     ///< what the sort action says for this column; empty: not sortable
        BE_REFLECT_FIELD bool resizable = true;  ///< a person can change the width of the column

        /// The table calls it at every layout with its own `sortAction` and `sortBind`: the component holds no pointer to the table. Makes the value of the descending sort, so no click
        /// and no draw makes a string
        void Connect(PoolString sortAction, PoolString sortBind);

        /// What the variable says about this column; `None` before `Connect`, or with no `sortKey`
        [[nodiscard]] UITableSort GetSort() const;

        void DrawSelf(IRenderer& renderer, UIElement& owner) override;
        void OnClick(UIElement& owner) override;
        [[nodiscard]] bool MakesInteractive() const override;
        [[nodiscard]] bool GivesStateLook() const override;

    private:
        PoolString _sortAction;
        PoolString _sortBind;
        PoolString _descending;     ///< `-<sortKey>`
        PoolString _descendingKey;  ///< the `sortKey` `_descending` was made from
    };

}  // namespace BECore
