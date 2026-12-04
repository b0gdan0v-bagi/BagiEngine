#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    /**
     * The size of a node's box in scene units and the pivot of its turn, a point of the box from 0 (left, top) to 1 (right, bottom) on each
     * axis. The position and the rotation of the box are the TransformComponent's. Code reads and writes a box through NodeBox.h.
     */
    class RectComponent : public IComponent {
        BE_CLASS(RectComponent, ICON = proportions)
    public:
        BE_POOLED_SINGLE_THREAD(RectComponent)

        RectComponent() = default;
        ~RectComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }
        /// Other components read its fields whatever the flag says
        bool CanBeDisabled() const override {
            return false;
        }

        [[nodiscard]] Vec2 GetSize() const {
            return {_width, _height};
        }

        void SetSize(Vec2 size) {
            _width = size.x;
            _height = size.y;
        }

        [[nodiscard]] Vec2 GetPivot() const {
            return {_pivotX, _pivotY};
        }

        void SetPivot(Vec2 pivot) {
            _pivotX = pivot.x;
            _pivotY = pivot.y;
        }

    private:
        BE_REFLECT_FIELD float _width = 1.0f;
        BE_REFLECT_FIELD float _height = 1.0f;
        BE_REFLECT_FIELD float _pivotX = 0.5f;
        BE_REFLECT_FIELD float _pivotY = 0.5f;
    };

}  // namespace BECore
