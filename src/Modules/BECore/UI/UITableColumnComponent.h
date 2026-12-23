#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/Utils/EnumUtils.h>

namespace BECore {

    /// Which way the rows are sorted by a column
    CORE_ENUM(UITableSort, uint8_t, None, Ascending, Descending)

    /**
     * @brief What a header cell of a `UITable` does: sorts by a click, and its right edge is dragged to resize the column (`.claude/rules/ui-table.md`). `<component type="UITableColumnComponent"
     * sortKey="score"/>`.
     *
     * A click emits `InputEvents::ActionEvent(sortAction of the table, sortKey)`, or `"-" + sortKey` when the variable `sortBind` of the table already says `sortKey`. Nothing is sorted
     * here: whoever owns the rows does it and writes the variable. While the variable names `sortKey`, with or without the `-`, the component draws a triangle at the right of its element.
     *
     * A press within `kResizeStripWidth` of the right edge of a resizable element takes the edge: a drag from there sets the width, and the release is no click. The width is runtime state:
     * neither reflected nor saved.
     *
     * The element is `IsInteractive()` and shows the state look when the column is sortable or resizable.
     */
    class UITableColumnComponent : public UIComponent {
        BE_CLASS(UITableColumnComponent)
    public:
        UITableColumnComponent() = default;
        ~UITableColumnComponent() override = default;

        static constexpr float kResizeStripWidth = 16.0f;  ///< units at the right edge of the header cell
        /// The strip is at most this share of the cell: under a half, so the middle of a narrow cell, where `ui_click` presses, still sorts
        static constexpr float kResizeStripShare = 0.4f;

        BE_REFLECT_FIELD PoolString sortKey;     ///< what the sort action says for this column; empty: not sortable
        BE_REFLECT_FIELD bool resizable = true;  ///< a person can change the width of the column

        /// The table calls it at every layout with its own `sortAction` and `sortBind`: the component holds no pointer to the table. Makes the value of the descending sort, so no click
        /// and no draw makes a string
        void Connect(PoolString sortAction, PoolString sortBind);

        /// What the variable says about this column; `None` before `Connect`, or with no `sortKey`
        [[nodiscard]] UITableSort GetSort() const;

        /// The width that stands in for the `width` and `flex` of the header cell, in canvas units, cut by its limits at layout; empty: the authored ones
        [[nodiscard]] Optional<float> GetWidth() const {
            return _width;
        }
        /// The table notices it at its next `Poll`
        void SetWidth(Optional<float> width);
        /// Moves with every other width: what tells the table to place its columns again
        [[nodiscard]] uint32_t GetWidthRevision() const {
            return _widthRevision;
        }

        void DrawSelf(IRenderer& renderer, UIElement& owner) override;
        void OnPress(UIElement& owner, float x, float y) override;
        void OnDrag(UIElement& owner, float x, float y) override;
        [[nodiscard]] bool ClaimsDrag(const UIElement& owner, bool horizontal) const override;
        void OnClick(UIElement& owner) override;
        [[nodiscard]] bool MakesInteractive() const override;
        [[nodiscard]] bool GivesStateLook() const override;

    private:
        PoolString _sortAction;
        PoolString _sortBind;
        PoolString _descending;     ///< `-<sortKey>`
        PoolString _descendingKey;  ///< the `sortKey` `_descending` was made from
        Optional<float> _width;
        uint32_t _widthRevision = 0;
        float _grabX = 0.0f;      ///< where the edge was taken
        float _grabWidth = 0.0f;  ///< of the element then
        bool _grabbed = false;    ///< the last press took the edge; its click clears it, or the next press when it got none
        bool _resized = false;    ///< this grab has set a width
    };

}  // namespace BECore
