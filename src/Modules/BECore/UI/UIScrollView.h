#pragma once

#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIScrollModel.h>

namespace BECore {

    /// The one axis a scroll view moves its content along
    CORE_ENUM(UIScrollAxis, uint8_t, Vertical, Horizontal)

    /// Where a scroll view comes to rest after a release or a wheel notch: anywhere, with a direct child at the start of the view, or with one in its middle
    CORE_ENUM(UIScrollSnap, uint8_t, None, Start, Center)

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
     * The offset is runtime state, like hover: neither reflected nor saved. It is the distance scrolled from the start of the content, and how it moves is its UIScrollModel. The layout reads it and
     * never changes it, so laying the canvas out for another shape (UICanvasLayout::Probe) loses nothing; content that shrank can therefore leave it past `GetMaxOffset()` until `Advance`.
     */
    class UIScrollView : public UIElement {
        BE_CLASS(UIScrollView)
    public:
        UIScrollView() {
            blocksInput = true;
        }
        ~UIScrollView() override = default;

        BE_REFLECT_FIELD UIScrollAxis scrollAxis = UIScrollAxis::Vertical;
        BE_REFLECT_FIELD UIScrollSnap snap = UIScrollSnap::None;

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
            return _model.GetOffset();
        }

        /// The motion of the offset, to read
        [[nodiscard]] const UIScrollModel& GetMotion() const {
            return _model;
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

        /// The offsets `snap` comes to rest at, as the last layout found them: one per visible direct child, in their order and not cut to the range; empty with no snapping
        [[nodiscard]] Span<const float> GetSnapPoints() const {
            return {_snapPoints.data(), _snapPoints.size()};
        }

        /// Shows the content at @p offset, cut to [0, GetMaxOffset()] of the last layout (so before the first one it is 0). A NaN is 0. Ends a drag and a motion; @p animated glides there over
        /// the next frames of the canvas instead of at once
        void ScrollTo(float offset, bool animated = false);

        /// Brings `children[index]` to the start of the view (behind the leading padding of a stack), cut as by `ScrollTo`. Nothing for an index past the end, a hidden child or a view with no rect
        void ScrollToItem(size_t index, bool animated = false);

        /// Whether a pointer or the wheel can move it and its motion goes on: it is shown, enabled and not locked by a transition
        [[nodiscard]] bool TakesScroll() const {
            return !rect.IsEmpty() && !inputLocked && !IsDisabled();
        }

        /// The input of the canvas, passed to the motion (`UIScrollModel`, the same names) with the content moved along. A delta is in canvas units of the offset
        void BeginDrag();
        void Drag(float delta);
        void EndDrag();
        void Wheel(float notches);
        bool Advance(float seconds);

        /// Ends a drag and what one left moving; a glide of the wheel or of `ScrollTo` goes on
        void StopUserMotion();

        /// The tree layout calls it once the direct children have their places, not yet shifted and before their own children are laid out: measures the content and shifts it by the offset
        void PlaceContent(Span<UIElement* const> visibleChildren);

    private:
        [[nodiscard]] bool IsVertical() const {
            return scrollAxis == UIScrollAxis::Vertical;
        }

        /// How far the first child of a view starts behind the view: the leading padding of a stack
        [[nodiscard]] float GetLeadingPadding() const;

        /// The one writer of what the content and the view measure and of the snap points
        void Measure(Span<UIElement* const> visibleChildren);

        /// The one writer of the rects for the offset: moves the content that is laid out to where the model says it is shown. After every call that moves the model
        void Present();

        UIScrollModel _model;
        float _shownOffset = 0.0f;  ///< the offset the rects of the content are placed at
        float _contentExtent = 0.0f;
        float _viewExtent = 0.0f;
        Vector<float> _snapPoints;
    };

}  // namespace BECore
