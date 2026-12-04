#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    /**
     * The rect of a node in scene units. @c _rotation turns the node's quad, sprite and the hit shapes taken from its box about a pivot, clockwise
     * on the screen (y points down); the pivot is normalized in the node's rect (0.5, 0.5 is the center). Text, particle areas, UI canvases and
     * clips ignore the rotation. Code outside reads and writes the position and the rotation through the accessors and the box through NodeBox.h.
     */
    class TransformComponent : public IComponent {
        BE_CLASS(TransformComponent, ICON = move)
    public:
        BE_POOLED_SINGLE_THREAD(TransformComponent)

        TransformComponent() = default;
        ~TransformComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }
        /// Other components read its fields whatever the flag says
        bool CanBeDisabled() const override {
            return false;
        }

        /// The top left corner of the unturned rect
        [[nodiscard]] Vec2 GetPosition2D() const {
            return {_x, _y};
        }

        void SetPosition2D(Vec2 position) {
            _x = position.x;
            _y = position.y;
        }

        [[nodiscard]] float GetRotationDegrees() const {
            return _rotation;
        }

        /// Clockwise on the screen
        void SetRotationDegrees(float degrees) {
            _rotation = degrees;
        }

        BE_REFLECT_FIELD float _x = 0.0f;
        BE_REFLECT_FIELD float _y = 0.0f;
        BE_REFLECT_FIELD float _width = 1.0f;
        BE_REFLECT_FIELD float _height = 1.0f;
        BE_REFLECT_FIELD float _rotation = 0.0f;  ///< degrees, clockwise on the screen
        BE_REFLECT_FIELD float _pivotX = 0.5f;    ///< the pivot of the rotation in the node's rect, 0 left edge to 1 right edge
        BE_REFLECT_FIELD float _pivotY = 0.5f;    ///< 0 top edge to 1 bottom edge
    };

}  // namespace BECore
