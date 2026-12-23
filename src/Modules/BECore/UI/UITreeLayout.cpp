#include "UITreeLayout.h"

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/UI/UILayout.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UITable.h>

namespace BECore {

    namespace {

        void LayoutChildren(UIElement& parent, const Rect& contentBounds, const Rect& fullBounds, const UIRegionSet& regions, bool parentIsRoot);

        void ClearRects(UIElement& element) {
            element.rect = {};
            for (const auto& child : element.GetShownChildren()) {
                ClearRects(*child);
            }
        }

        // The children of a popup element are out of flow: closed they have no rect, open the element places them
        void LayoutPopupChildren(UIElement& parent, const Rect& contentBounds, const Rect& fullBounds, const UIRegionSet& regions) {
            if (!parent.IsPopupOpen()) {
                for (const auto& child : parent.GetShownChildren()) {
                    ClearRects(*child);
                }
                return;
            }
            parent.LayoutPopup(contentBounds);
            for (const auto& child : parent.GetShownChildren()) {
                if (child->active.visible) {
                    LayoutChildren(*child, contentBounds, fullBounds, regions, false);
                } else {
                    ClearRects(*child);
                }
            }
        }

        void LayoutChildren(UIElement& parent, const Rect& contentBounds, const Rect& fullBounds, const UIRegionSet& regions, bool parentIsRoot) {
            if (parent.HasPopupChildren()) {
                LayoutPopupChildren(parent, contentBounds, fullBounds, regions);
                return;
            }
            if (UITable* table = parent.AsTable()) {
                // The row template, and whatever else was authored past the header row, is never on the screen
                for (size_t i = 1; i < table->children.size(); ++i) {
                    ClearRects(*table->children[i]);
                }
                table->LayoutParts(contentBounds, fullBounds);
                return;
            }
            if (UIListView* list = parent.AsListView()) {
                // The template, and whatever else was authored, is never on the screen
                for (const auto& child : list->children) {
                    ClearRects(*child);
                }
                list->LayoutItems(contentBounds, fullBounds);
                return;
            }

            // The lists die with this call, and the recursion below nests, so they take the scratch arena and a scope of this call
            const ScratchScope scratch;
            ArenaVector<UIElement*> visible;
            ArenaVector<UIRectSpec> specs;
            const Span<const IntrusivePtr<UIElement>> children = parent.GetShownChildren();
            visible.reserve(children.size());
            specs.reserve(children.size());
            for (const auto& child : children) {
                if (child->active.visible) {
                    visible.push_back(child.Get());
                    specs.push_back(child->active.rect);
                } else {
                    ClearRects(*child);
                }
            }

            UIScrollView* scrollView = parent.AsScrollView();
            // What is below a scroll view moves with it, so no region can hold any of it
            static const UIRegionSet noRegions;
            const UIRegionSet& regionsBelow = scrollView ? noRegions : regions;
            if (parent.layout == UILayoutKind::Stack) {
                ArenaVector<Rect> rects(visible.size());
                UILayout::LayoutStack(parent.rect, parent.active.stack, Span<const UIRectSpec>(specs.data(), specs.size()), Span<Rect>(rects.data(), rects.size()));
                for (size_t i = 0; i < visible.size(); ++i) {
                    visible[i]->rect = rects[i];
                }
            } else {
                for (size_t i = 0; i < visible.size(); ++i) {
                    // A published region is the box of the element; one that is not published leaves it in its parent
                    const Rect* region = regionsBelow.Find(specs[i].region);
                    const Rect& area = region ? *region : parentIsRoot && visible[i]->ignoreSafeArea ? fullBounds : parent.rect;
                    visible[i]->rect = UILayout::ResolveRect(area, specs[i]);
                }
            }

            if (scrollView) {
                scrollView->PlaceContent(Span<UIElement* const>(visible.data(), visible.size()));
            }

            for (UIElement* child : visible) {
                LayoutChildren(*child, contentBounds, fullBounds, regionsBelow, false);
            }
        }

    }  // namespace

    void UITreeLayout::LayoutSubtree(UIElement& element, const Rect& contentBounds, const Rect& fullBounds) {
        if (element.active.visible) {
            static const UIRegionSet noRegions;
            LayoutChildren(element, contentBounds, fullBounds, noRegions, false);
        } else {
            ClearRects(element);
        }
    }

    void UITreeLayout::Run(UIElement& root, const Rect& contentBounds, const Rect& fullBounds, const UIRegionSet& regions) {
        root.rect = contentBounds;
        LayoutChildren(root, contentBounds, fullBounds, regions, true);
    }

}  // namespace BECore
