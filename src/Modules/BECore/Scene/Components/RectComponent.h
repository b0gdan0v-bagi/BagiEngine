#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    /**
     * The size of a node's box in scene units and the pivot of its turn, a point of the box from 0 (left, top) to 1 (right, bottom) on each
     * axis. The position and the rotation of the box are the TransformComponent's. Code reads and writes a box through NodeBox.h.
     *
     * The place of a turned node and of the nodes below it depends on both, so every write invalidates the node's transform
     * (TransformComponent); a write of the fields by reflection has to call OnPropertyWritten().
     */
    class RectComponent : public IComponent {
        BE_CLASS(RectComponent, ICON = proportions)
    public:
        BE_POOLED_SINGLE_THREAD(RectComponent)

        RectComponent() = default;
        ~RectComponent() override = default;
        void Initialize() override {
            InvalidateNodeWorld();
        }
        void OnPropertyWritten(StringView /*field*/) override {
            InvalidateNodeWorld();
        }
        bool HasOnDraw() const override {
            return false;
        }
        bool WantsInspectorWrites() const override {
            return true;
        }

        /// Other components read its fields whatever the flag says
        bool CanBeDisabled() const override {
            return false;
        }

        bool KeepsPlaceOnOriginShift() const override {
            return true;
        }

        BE_CPP_ONLY("a script reads the fields width, height") [[nodiscard]] Vec2 GetSize() const {
            return {_width, _height};
        }

        BE_CPP_ONLY("a script writes the fields width, height") void SetSize(Vec2 size) {
            if (size.x != _width || size.y != _height) {
                _width = size.x;
                _height = size.y;
                InvalidateNodeWorld();
            }
        }

        BE_CPP_ONLY("a script reads the fields pivotX, pivotY") [[nodiscard]] Vec2 GetPivot() const {
            return {_pivotX, _pivotY};
        }

        BE_CPP_ONLY("a script writes the fields pivotX, pivotY") void SetPivot(Vec2 pivot) {
            if (pivot.x != _pivotX || pivot.y != _pivotY) {
                _pivotX = pivot.x;
                _pivotY = pivot.y;
                InvalidateNodeWorld();
            }
        }

    private:
        void InvalidateNodeWorld();

        BE_REFLECT_FIELD float _width = 1.0f;
        BE_REFLECT_FIELD float _height = 1.0f;
        BE_REFLECT_FIELD float _pivotX = 0.5f;
        BE_REFLECT_FIELD float _pivotY = 0.5f;
    };

    /// The pivot of the turn and the scale in box space: the corner without a rect
    [[nodiscard]] Vec2 PivotInBox(const RectComponent* rect);

}  // namespace BECore
