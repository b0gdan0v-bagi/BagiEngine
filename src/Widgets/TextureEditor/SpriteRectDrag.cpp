#include "SpriteRectDrag.h"

#include <cmath>

namespace BECore {

    void SpriteRectDrag::Press(Vec2 point, Vec2 pixelScale, Vec2 textureSize) {
        _press = point;
        _current = point;
        _pixelScale = pixelScale;
        _textureSize = textureSize;
        _isPressed = true;
        _isDrag = false;
    }

    void SpriteRectDrag::SetButton(bool held, bool released) {
        if (!held && !released) {
            Cancel();
        }
    }

    void SpriteRectDrag::Move(Vec2 point, float threshold) {
        if (!_isPressed) {
            return;
        }
        _current = point;
        const Vec2 moved = point - _press;
        _isDrag = _isDrag || moved.x * moved.x + moved.y * moved.y > threshold * threshold;
    }

    Optional<Rect> SpriteRectDrag::Release() {
        const Optional<Rect> rect = GetRect();
        Cancel();
        return rect;
    }

    void SpriteRectDrag::Cancel() {
        _isPressed = false;
        _isDrag = false;
    }

    Optional<Rect> SpriteRectDrag::GetRect() const {
        if (!_isDrag) {
            return {};
        }
        const Vec2 from = ToTexture(_press);
        const Vec2 to = ToTexture(_current);
        return Rect(std::min(from.x, to.x), std::min(from.y, to.y), std::abs(to.x - from.x), std::abs(to.y - from.y));
    }

    Vec2 SpriteRectDrag::ToTexture(Vec2 point) const {
        return {std::clamp(point.x * _pixelScale.x, 0.0f, _textureSize.x), std::clamp(point.y * _pixelScale.y, 0.0f, _textureSize.y)};
    }

}  // namespace BECore
