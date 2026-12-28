#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    /// What a motion of the tracked pointer was to the scroll views: nothing (the press stays with its element), the move that gave a view the drag, or a further move of that drag
    CORE_ENUM(UIScrollMove, uint8_t, None, Started, Dragged)

    /**
     * @brief Which scroll view the pointer and the wheel of a canvas move. A member of the canvas, which hands it its events after deciding that it takes them.
     *
     * The views a press or a wheel can move are those from the element under the pointer up to the popup that holds it, or to the root. A view that is disabled, hidden or locked by a
     * transition, or has nothing to scroll, is not one of them. A press tracks its pointer (`which`); once the pointer went past the slop, the innermost view whose axis is the dominant direction and
     * whose content is larger than it has the drag until the release. A press on the shown bar of a view takes its thumb at once, with no slop, and that view has the drag. Positions are render
     * output pixels. Allocates nothing once it has seen a chain of its size.
     */
    class UIScrollGesture {
    public:
        static constexpr float kSlop = 8.0f;  ///< window units a press moves before it is a drag

        /// A view is tracked for another pointer than @p which: the canvas does nothing with that one's events (`UICanvasComponent::IsAnotherPointer`)
        [[nodiscard]] bool Ignores(uint32_t which) const {
            return !_chain.empty() && which != _which;
        }

        /// The left button went down on @p hit at @p output. Holds the views that move. @return true when that stopped one that moved on after a release, or took a thumb: the press is no click
        [[nodiscard]] bool Press(const UICanvasLayout& layout, const UIElement& hit, uint32_t which, Vec2 output);

        /**
         * @brief The tracked pointer moved to @p output with the button held.
         *
         * @p pressed is the element the canvas holds the press of, null for none: one that claims a drag of this direction (`UIElement::ClaimsDrag`) keeps it, and the views are let go.
         * On `Started` the canvas releases that element, and `GetDragged` is the view
         */
        [[nodiscard]] UIScrollMove Move(const UICanvasLayout& layout, uint32_t which, Vec2 output, const UIElement* pressed);

        /// The tracked pointer came up: the views that are held go on by themselves
        void Release(uint32_t which);

        /// The canvas can take no input: the views stop
        void Cancel();

        /// Whether a view that the tracked press holds, or the dragged one, passes @p test
        [[nodiscard]] bool HoldsViewThat(FunctionRef<bool(const UIElement&)> test) const;

        /// The view that has the drag, null before `Started` unless the press took its thumb
        [[nodiscard]] UIScrollView* GetDragged() const {
            return _dragged.Get();
        }

        /**
         * @brief The wheel turned over @p hit, @p dx and @p dy as SDL gives them.
         *
         * The innermost view that can still move that way takes it: a vertical one takes `dy` (positive scrolls up), a horizontal one `dx`, and `dy` too when no vertical view of the chain
         * has more content than it. @return the view that moves, null for none
         */
        [[nodiscard]] UIScrollView* Wheel(const UICanvasLayout& layout, const UIElement& hit, float dx, float dy);

    private:
        /// The views @p hit is in that can scroll, the innermost first, into @p views
        void FindViews(const UICanvasLayout& layout, const UIElement& hit, Vector<IntrusivePtr<UIScrollView>>& views);
        /// Lets go of the held views and forgets the pointer
        void LetGo();
        /// Drops the held views that are in an item a list gave another index since the press; the dragged one ends the gesture
        void DropRecycled();

        Vector<IntrusivePtr<UIScrollView>> _chain;  ///< of the tracked press; empty: no press is tracked
        Vector<uint32_t> _stamps;                   ///< `recycleStamp` of each view of `_chain` at the press
        Vector<IntrusivePtr<UIScrollView>> _wheelChain;
        Vector<IntrusivePtr<UIElement>> _path;  ///< scratch of FindViews
        IntrusivePtr<UIScrollView> _dragged;
        uint32_t _which = 0;
        Vec2 _last;             ///< where the press was, or the last move of a drag of the content, in output pixels
        bool _onThumb = false;  ///< `_dragged` is held by its thumb
        bool _thumbMoved = false;
    };

}  // namespace BECore
