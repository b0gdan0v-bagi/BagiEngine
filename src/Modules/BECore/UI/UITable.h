#pragma once

#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UITableBody.h>

namespace BECore {

    class UITableColumnComponent;

    /**
     * @brief A table: a header row over virtual rows made from a row template, the cells of both standing in the same columns (`.claude/rules/ui-table.md`).
     *
     * `children[0]` is the header row, one child per column; `children[1]` is the row template, one child per column too. Both are authored, saved and edited like any element. What is on the screen
     * is the header and a body that the table makes (a `UIListView` whose item template is `children[1]`): `GetShownChildren()` answers these two.
     *
     * As a scroll view it moves header and body sideways, over columns wider than itself, and the body alone scrolls the rows, so the header stays on top. `ScrollToItem` brings a row up.
     * `scrollAxis` and `snap` are the table's own, whatever a file says; `scrollBar` and `thumbColor` are those of both bars.
     *
     * A click on a header cell with a `UITableColumnComponent` asks for a sort (`sortAction`), and the table marks as `selected` the header cell that `sortBind` names and the row that
     * `selectionBind` names. It changes neither variable and sorts nothing.
     *
     * A drag of the right edge of such a header cell resizes its column (`SetColumnWidth` does the same).
     */
    class UITable : public UIScrollView {
        BE_CLASS(UITable)
    public:
        static constexpr float kMinColumnWidth = 24.0f;  ///< units; the floor of a column whose header cell names no `minWidth`

        UITable();
        ~UITable() override = default;

        BE_REFLECT_FIELD PoolString bind;           ///< `UIListView::bind` of the rows
        BE_REFLECT_FIELD PoolString sortBind;       ///< the variable that says how the rows are sorted: a column's `sortKey`, with `-` in front for descending
        BE_REFLECT_FIELD PoolString sortAction;     ///< emitted by a click on a sortable header cell, with the value `sortBind` is to take
        BE_REFLECT_FIELD PoolString selectionBind;  ///< the variable that holds the index of the chosen row

        void DrawSelf(IRenderer& renderer) override;

        /// Sets `selected` of the sortable header cells and of the shown rows from the variables. The draw does it; a reader of the flags that draws nothing calls it first
        void SyncState();

        [[nodiscard]] UITable* AsTable() override {
            return this;
        }
        [[nodiscard]] Span<const IntrusivePtr<UIElement>> GetShownChildren() const override {
            return {_parts.data(), _parts.size()};
        }

        /// The header row; null for a table with no children
        [[nodiscard]] UIElement* GetHeader() const {
            return children.empty() ? nullptr : children.front().Get();
        }

        /// Where the rows come from (`UIListView::SetSource`)
        void SetSource(IntrusivePtr<UIListSource> source);

        /// Gives the column whose header cell is named @p column this width in canvas units, as a drag of its edge does: the limits of the cell hold. Runtime, not saved; a live canvas shows
        /// it at its next draw, with no `Invalidate()`. @return false when there is no such header cell with a `UITableColumnComponent`
        bool SetColumnWidth(PoolString column, float width);
        /// Gives the column the `width` and `flex` of its header cell again
        void ResetColumnWidth(PoolString column);
        /// The width of the column as the last layout found it; 0 for a hidden or unknown one and before a layout
        [[nodiscard]] float GetColumnWidth(PoolString column) const;
        /// The same by the place of the header cell, which also tells two columns of one name apart
        [[nodiscard]] float GetColumnWidthAt(size_t index) const;

        /**
         * @brief The canvas asks at every look at its layout, once the table was laid out: places the header row and the rows again when a column was given another width.
         *
         * @return true when the rows also have another count or source, so the canvas has to be laid out again
         */
        [[nodiscard]] bool Poll();

        /// Brings the shown children and the rows' template in line with `children`: the canvas calls it before it walks the tree, the layout before it places it
        void SyncParts();

        /// The tree layout calls it once the table has its rect: places the header row, its cells and the body, which makes the rows. The bounds are those the tree was laid out in
        void LayoutParts(const Rect& contentBounds, const Rect& fullBounds);

    protected:
        /// The width of the columns: the header row and the body are not measured, they are at least as wide as the table
        [[nodiscard]] float MeasureContentExtent(Span<UIElement* const> visibleChildren) const override;
        void MoveContent(float delta) override;
        /// Row @p index, by the body
        void BringItemToStart(size_t index, bool animated) override;

    private:
        /// The height the header row asks for, 0 when it is hidden
        [[nodiscard]] float MeasureHeader() const;
        /// Gives the body the columns of the header cells. @return the width they take, the gaps between them included
        float PlaceColumns();
        [[nodiscard]] UITableColumnComponent* FindColumn(PoolString column) const;
        /// Moves when a column is given another width
        [[nodiscard]] uint64_t ReadWidthRevision() const;
        void WarnAboutParts();

        IntrusivePtr<UITableBody> _body;
        Vector<IntrusivePtr<UIElement>> _parts;  ///< the header row, when there is one, and the body
        Rect _contentBounds;                     ///< of the last layout, which `Poll` repeats
        Rect _fullBounds;
        uint64_t _placedWidthRevision = 0;
        float _columnsExtent = 0.0f;  ///< of the last layout
        bool _warnedParts = false;
        bool _warnedCells = false;
    };

}  // namespace BECore
