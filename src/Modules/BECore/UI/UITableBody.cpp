#include "UITableBody.h"

#include <BECore/UI/UIGeometryBounds.h>
#include <BECore/UI/UITreeLayout.h>

namespace BECore {

    Rect UITableBody::GetBarArea() const {
        const float left = std::max(rect.x, rect.x + _viewOffset);
        const float right = std::min(rect.x + rect.w, rect.x + _viewOffset + _viewWidth);
        return {left, rect.y, std::max(right - left, 0.0f), rect.h};
    }

    bool UITableBody::ShowsItemPart(size_t index) const {
        return index < _columns.size() && _columns[index].shown;
    }

    void UITableBody::LayoutItemContent(UIElement& row, const Rect& contentBounds, const Rect& fullBounds) {
        if (!row.active.visible) {
            UITreeLayout::LayoutSubtree(row, contentBounds, fullBounds);  // clears the rects
            return;
        }
        row.rect.w = rect.w;  // whatever width the template names
        for (size_t i = 0; i < row.children.size(); ++i) {
            UIElement& cell = *row.children[i];
            if (i < _columns.size()) {
                cell.rect = UIBounds::Bound(Rect{row.rect.x + _columns[i].offset, row.rect.y, _columns[i].width, row.rect.h});
            }
            UITreeLayout::LayoutSubtree(cell, contentBounds, fullBounds);
        }
    }

}  // namespace BECore
