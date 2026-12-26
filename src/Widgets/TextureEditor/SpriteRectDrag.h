#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief The drag-to-select gesture over the sprite preview, with no ImGui
     *
     * A pointer position is in screen pixels from the top left of the drawn image. A press is not a drag: the gesture becomes one once the pointer is
     * further from the press than the threshold of `Move`, and stays one, so a rect smaller than the threshold is made by dragging out and back.
     * The rect is in texture pixels, inside the texture, whichever way the drag went.
     */
    class SpriteRectDrag {
    public:
        /// A new gesture at @p point; @p pixelScale is texture pixels per screen pixel of the drawn image
        void Press(Vec2 point, Vec2 pixelScale, Vec2 textureSize);
        /**
         * @brief The button of the press in this frame, told before `Move`
         *
         * @p held and @p released are of this press alone, never of a later click. A press that is neither has lost its release (a lost window
         * focus, a closed window) and is cancelled: a later hover would drag it on, and the next click would end it.
         */
        void SetButton(bool held, bool released);
        /// Does nothing without a press
        void Move(Vec2 point, float threshold);
        /// Ends the gesture and returns what `GetRect` had
        [[nodiscard]] Optional<Rect> Release();
        void Cancel();

        [[nodiscard]] bool IsPressed() const {
            return _isPressed;
        }

        /// The rect of the drag so far; none while the press is not a drag
        [[nodiscard]] Optional<Rect> GetRect() const;

    private:
        [[nodiscard]] Vec2 ToTexture(Vec2 point) const;

        Vec2 _press;
        Vec2 _current;
        Vec2 _pixelScale;
        Vec2 _textureSize;
        bool _isPressed = false;
        bool _isDrag = false;
    };

}  // namespace BECore
