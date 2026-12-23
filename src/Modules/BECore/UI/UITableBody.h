#pragma once

#include <BECore/UI/UIListView.h>

namespace BECore {

    /// A column of a `UITable` as its last layout found it
    struct UITableColumn {
        float offset = 0.0f;  ///< from the left edge of a row
        float width = 0.0f;
        bool shown = false;  ///< its header cell is visible; a hidden column takes no room and its cells are not shown
    };

    /**
     * @brief The rows of a `UITable`: a vertical list whose items are rows, the cells of each standing in the columns of the table.
     *
     * The table makes it at run time and it is in no authored tree, so it is neither reflected nor in the factory: it reads as a `UIListView` everywhere.
     */
    class UITableBody : public UIListView {
    public:
        /// The table writes them before it lays the rows out
        [[nodiscard]] Vector<UITableColumn>& EditColumns() {
            return _columns;
        }

    protected:
        /// A cell of a hidden column, or past the last column, is not shown
        [[nodiscard]] bool ShowsItemPart(size_t index) const override;
        /// Puts the cells of @p row at their columns, whatever the row's own `layout` says
        void LayoutItemContent(UIElement& row, const Rect& contentBounds, const Rect& fullBounds) override;

    private:
        Vector<UITableColumn> _columns;
    };

}  // namespace BECore
