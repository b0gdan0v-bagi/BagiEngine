#pragma once

#include <BECore/UI/UIElement.h>

namespace BECore {

    /// The one axis a scroll view moves its content along
    CORE_ENUM(UIScrollAxis, uint8_t, Vertical, Horizontal)

    /**
     * @brief An element whose content may be larger than its rect and is shown shifted along one axis.
     *
     * `layout`, `spacing` and `padding` are the ordinary ones: a list is a vertical stack, a grid a wrapping horizontal stack in a vertical view. The direct children are laid out against the view's
     * rect, and may reach past it.
     *
     * **`rect` is where an element is shown.** The layout places the direct children shifted by the offset, and a later change of the offset moves the laid-out rects of the whole subtree in place:
     * no `Invalidate()`, no relayout, no allocation. So nothing that reads a rect needs to know about scrolling.
     *
     * The view cuts its content to its rect (`ClipsChildren`): a rectangle, whatever the corners of its box.
     *
     * The offset is runtime state, like hover: neither reflected nor saved. It is the distance scrolled from the start of the content. The layout reads it and never changes it, so laying the canvas
     * out for another shape (UICanvasLayout::Probe) loses nothing; content that shrank can therefore leave it past `GetMaxOffset()`.
     */
    class UIScrollView : public UIElement {
        BE_CLASS(UIScrollView)
    public:
        UIScrollView() {
            blocksInput = true;
        }
        ~UIScrollView() override = default;

        BE_REFLECT_FIELD UIScrollAxis scrollAxis = UIScrollAxis::Vertical;

        [[nodiscard]] bool ClipsChildren() const override {
            return true;
        }
        [[nodiscard]] UIScrollView* AsScrollView() override {
            return this;
        }
        [[nodiscard]] const UIScrollView* AsScrollView() const override {
            return this;
        }

        [[nodiscard]] float GetOffset() const {
            return _offset;
        }

        /// How far the content of the last layout reaches from the start of the view, the trailing padding of a stack included
        [[nodiscard]] float GetContentExtent() const {
            return _contentExtent;
        }

        /// The length of the view along the axis at the last layout
        [[nodiscard]] float GetViewExtent() const {
            return _viewExtent;
        }

        /// The content past the view at the last layout; 0 when it fits
        [[nodiscard]] float GetMaxOffset() const;

        /// Shows the content at @p offset, cut to [0, GetMaxOffset()] of the last layout (so before the first one it is 0). A NaN is 0
        void ScrollTo(float offset);

        /// Brings `children[index]` to the start of the view (behind the leading padding of a stack), cut as by `ScrollTo`. Nothing for an index past the end, a hidden child or a view with no rect
        void ScrollToItem(size_t index);

        /// The tree layout calls it once the direct children have their places, not yet shifted and before their own children are laid out: measures the content and shifts it by the offset
        void PlaceContent(Span<UIElement* const> visibleChildren);

    private:
        [[nodiscard]] bool IsVertical() const {
            return scrollAxis == UIScrollAxis::Vertical;
        }

        /// The one writer of what the content and the view measure
        void Measure(Span<UIElement* const> visibleChildren);

        /// The one writer of the offset: moves the content that is laid out along with it
        void SetOffset(float offset);

        float _offset = 0.0f;
        float _contentExtent = 0.0f;
        float _viewExtent = 0.0f;
    };

}  // namespace BECore
