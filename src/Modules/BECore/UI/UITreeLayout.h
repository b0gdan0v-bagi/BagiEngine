#pragma once

#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIRegions.h>

namespace BECore {

    /// Lays out a whole UI tree with the rules of UILayout
    class UITreeLayout {
    public:
        /**
         * @brief Sets `rect` of every element under @p root from its `active` style, in canvas coordinates.
         *
         * The root is the canvas itself: its rect is @p contentBounds, and its children are laid out in it by the root's layout (anchor, or stack). A child of the root with `ignoreSafeArea` is laid
         * out against @p fullBounds instead. A hidden element and everything under it gets an empty rect and takes no room in a stack. The children of an element with `HasPopupChildren()` are out of
         * flow: empty while it is closed, placed by `LayoutPopup` against
         * @p contentBounds while open.
         *
         * A child of an anchor layout whose `region` is published in @p regions is laid out in that rect instead of in its parent's (a region wins over `ignoreSafeArea`; a region with no width or
         * height gives a zero rect). A region that is not published leaves the element in its parent. A child of a stack and a child of a popup element have their place from the parent, so their
         * `region` is ignored; the stack itself or the popup element, like any element, may name one.
         *
         * The direct children of a `UIScrollView` are laid out against its rect and then shifted by its offset. The `region` of anything below a view is ignored: it moves with the content.
         * A `UIListView` places its items itself; its authored children get no rect.
         */
        static void Run(UIElement& root, const Rect& contentBounds, const Rect& fullBounds, const UIRegionSet& regions = {});

        /// Lays out what is below @p element, which has its rect already (an item of a list); a hidden element loses the rect and so does everything under it. No region holds any of it
        static void LayoutSubtree(UIElement& element, const Rect& contentBounds, const Rect& fullBounds);

        /// Empties the rect of @p element and of everything under it
        static void ClearSubtree(UIElement& element);
    };

}  // namespace BECore
