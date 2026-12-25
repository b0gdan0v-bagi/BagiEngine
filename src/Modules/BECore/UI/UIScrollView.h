#pragma once

#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIScrollModel.h>

namespace BECore {

    /// The one axis a scroll view moves its content along
    CORE_ENUM(UIScrollAxis, uint8_t, Vertical, Horizontal)

    /// Where a scroll view comes to rest after a release or a wheel notch: anywhere, with a direct child at the start of the view, or with one in its middle
    CORE_ENUM(UIScrollSnap, uint8_t, None, Start, Center)

    /// When a scroll view shows its bar: while it moves and a moment after, whenever its content is larger than it, or not at all
    CORE_ENUM(UIScrollBarMode, uint8_t, Auto, Always, Never)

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
     * The bar is a thumb over the content's trailing edge (the right one of a vertical view, the lower one of a horizontal one) that says which part is shown. It is drawn after the content
     * (`DrawOverlay`), takes no room in the layout, and while shown can be dragged.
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
        BE_REFLECT_FIELD UIScrollBarMode scrollBar = UIScrollBarMode::Auto;
        BE_REFLECT_FIELD UIColor thumbColor;  ///< transparent: kThumbFallback

        static constexpr float kThumbThickness = 6.0f;  ///< units across the thumb
        static constexpr float kThumbMargin = 2.0f;     ///< units between the thumb and the edges of the view
        static constexpr float kMinThumbLength = 24.0f;
        static constexpr float kThumbStripWidth = 20.0f;            ///< units along the trailing edge a press takes the shown thumb in: wider than the thumb, which is too thin to hit
        static constexpr double kThumbLingerSeconds = 0.8;          ///< game time an `Auto` bar stays after the last motion
        static constexpr double kThumbFadeSeconds = 0.3;            ///< game time it then fades over
        static constexpr Color kThumbFallback{128, 128, 128, 180};  ///< a grey that shows on a light and on a dark fill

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

        /// The offsets `snap` comes to rest at, as the last layout found them: one per visible direct child (a list: per row), in their order and not cut to the range; empty with no snapping
        [[nodiscard]] Span<const float> GetSnapPoints() const {
            return {_snapPoints.data(), _snapPoints.size()};
        }

        /// Where the thumb of the bar is, whether it is shown now or not; empty for a view with no bar (`Never`, content that fits, no rect)
        [[nodiscard]] Rect GetThumbRect() const;

        /// How much of the thumb shows, 0..1: an `Auto` bar as of the last `AdvanceBar`
        [[nodiscard]] float GetThumbOpacity() const;

        /// Whether a press at this point of the canvas takes the thumb: the bar shows and the point is in the strip along its edge
        [[nodiscard]] bool IsOnThumbStrip(float x, float y) const;

        [[nodiscard]] bool IsThumbHeld() const {
            return _thumbHeld;
        }

        /// Shows the content at @p offset, cut to [0, GetMaxOffset()] of the last layout (so before the first one it is 0). A NaN is 0. Ends a drag and a motion; @p animated glides there over
        /// the next frames of the canvas instead of at once
        void ScrollTo(float offset, bool animated = false);

        /// Brings item `index` to the start of the view (behind the leading padding of a stack), cut as by `ScrollTo`; an item of a plain view is `children[index]`. Nothing for an index
        /// past the end, a hidden child or a view with no rect
        void ScrollToItem(size_t index, bool animated = false) {
            BringItemToStart(index, animated);
        }

        /// Whether a pointer or the wheel can move it: it is shown, enabled and not locked by a transition. While it is not, a drag and the inertia end
        [[nodiscard]] bool TakesScroll() const {
            return !rect.IsEmpty() && !inputLocked && !IsDisabled();
        }

        /// The input of the canvas, passed to the motion (`UIScrollModel`, the same names) with the content moved along. A delta is in canvas units of the offset
        void BeginDrag();
        void Drag(float delta);
        void EndDrag();
        void Wheel(float notches);
        bool Advance(float seconds);

        /// Back to the start of the content with no motion and no bar: what the view shows is another thing now (`UIElement::Recycle`)
        void ResetScroll();

        /// Ends a drag (also of the thumb) and what one left moving; a glide of the wheel or of `ScrollTo` goes on
        void StopUserMotion();

        /// Puts a glide at its target at once
        void FinishGlide();

        /// The pointer took the thumb: a motion ends and the offset is the pointer's until `EndThumbDrag`
        void BeginThumbDrag();
        /// The pointer is @p along units from where it took the thumb, along the axis: the thumb follows, cut to its track (no rubber band). Nothing unless the thumb is held
        void DragThumb(float along);
        /// Lets the thumb go; with `snap` the offset goes on to the nearest point
        void EndThumbDrag();

        /// The time of the bar, once a frame after the motion, @p now in game time. @return the game time the bar next changes by itself at (@p now: every frame), nothing when it does not
        [[nodiscard]] Optional<double> AdvanceBar(double now);

        void DrawOverlay(IRenderer& renderer) override;

        /// The tree layout calls it once the direct children have their places, not yet shifted and before their own children are laid out: measures the content and shifts it by the offset
        void PlaceContent(Span<UIElement* const> visibleChildren);

    protected:
        /// `thumbColor` as well (UIElement::ApplyTheme)
        void ApplyTheme(UIThemes& themes) override;

        [[nodiscard]] bool IsVertical() const {
            return scrollAxis == UIScrollAxis::Vertical;
        }

        /// The offset the rects of the content are placed at
        [[nodiscard]] float GetShownOffset() const {
            return _shownOffset;
        }

        /// The one writer of what the content and the view measure and of the snap points; @p visibleChildren is for the two hooks below
        void Measure(Span<UIElement* const> visibleChildren);

        /// Moves the laid-out content @p delta units along the axis, after the offset changed
        virtual void MoveContent(float delta);

        /// What `ScrollToItem` does for this kind of view
        virtual void BringItemToStart(size_t index, bool animated);

        /// The part of the view the bar sits in: its thumb, and the strip a press takes it by, run along the trailing edge of this rect
        [[nodiscard]] virtual Rect GetBarArea() const {
            return rect;
        }

        /// Moves every laid-out rect of the subtree; a rect the layout cleared (a hidden element, a closed popup) stays cleared
        static void ShiftSubtree(UIElement& element, float deltaX, float deltaY);

        /// How far the content reaches from the start of the view: the farthest child, plus the trailing padding of a stack
        [[nodiscard]] virtual float MeasureContentExtent(Span<UIElement* const> visibleChildren) const;

        /// Appends the offsets `snap` comes to rest at, once the extents are measured; not called with no snapping
        virtual void AppendSnapPoints(Span<UIElement* const> visibleChildren, Vector<float>& points) const;

    private:
        /// How far the first child of a view starts behind the view: the leading padding of a stack
        [[nodiscard]] float GetLeadingPadding() const;

        /// The length of the track the thumb runs along and of the thumb on it; both 0 for a view with no bar
        [[nodiscard]] Pair<float, float> MeasureThumb() const;

        /// The one writer of the rects for the offset: moves the content that is laid out to where the model says it is shown. After every call that moves the model
        void Present();

        UIScrollModel _model;
        float _shownOffset = 0.0f;  ///< the offset the rects of the content are placed at
        float _contentExtent = 0.0f;
        float _viewExtent = 0.0f;
        Vector<float> _snapPoints;
        Optional<double> _stirredAt;  ///< game time of the last motion an `Auto` bar is shown for; empty once it has faded
        float _barOpacity = 0.0f;     ///< of an `Auto` bar
        float _thumbStart = 0.0f;     ///< the offset the thumb was taken at
        bool _thumbHeld = false;
        bool _stirred = false;  ///< the offset moved since the last AdvanceBar
    };

}  // namespace BECore
