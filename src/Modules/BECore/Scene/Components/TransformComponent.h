#pragma once

#include <BECore/Math/Affine2D.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Scene/IComponent.h>

namespace BECore {

    /// Where the box of a node stands in scene space: its transform composed with those above it
    struct TransformPlacement {
        Vec2 corner;                   ///< the top left corner of the box without its turn, placed so that the pivot of the turn is where the scene has it
        float rotationDegrees = 0.0f;  ///< the turns of the node and of those above it, summed; clockwise on the screen
    };

    /// The map from the box space of a box into the space of @p corner: its top left corner is there without the turn, which is clockwise on the screen about @p pivot, a point of box space
    [[nodiscard]] Affine2D MakeBoxMap(Vec2 corner, float rotationDegrees, Vec2 pivot);

    /**
     * The position and the turn of a node in the space of its parent: the nearest ancestor node with a TransformComponent (one without passes
     * through), and the scene when there is none. A child's position is measured from the parent's box corner, and the child turns with the
     * parent about the parent's pivot. @c _rotation turns the node's quad, sprite and the hit shapes taken from its box about the pivot,
     * clockwise on the screen (y points down). Text, particle areas, UI canvases and clips ignore the turn. The size and the pivot of the box
     * are the node's RectComponent. Code outside reads and writes the box through NodeBox.h.
     *
     * The place in the scene is cached. The invariant: below a stale transform every transform is stale, so a read of a clean one walks
     * nothing and a write to a stale one costs nothing. The setters, those of the RectComponent, Initialize(), OnPropertyWritten() and the
     * edits of the tree invalidate it; a write of the fields past all of these (reflection) has to call OnPropertyWritten(). A component
     * without a node, and one whose node has no scene, caches nothing.
     */
    class TransformComponent : public IComponent {
        BE_CLASS(TransformComponent, ICON = move)
    public:
        BE_POOLED_SINGLE_THREAD(TransformComponent)

        TransformComponent() = default;
        ~TransformComponent() override = default;
        void Initialize() override {
            InvalidateWorld();
        }
        void OnPropertyWritten(StringView /*field*/) override {
            InvalidateWorld();
        }
        bool HasOnDraw() const override {
            return false;
        }
        /// Other components read its fields whatever the flag says
        bool CanBeDisabled() const override {
            return false;
        }

        /// The top left corner of the unturned box, in the parent's space
        [[nodiscard]] Vec2 GetPosition2D() const {
            return {_x, _y};
        }

        void SetPosition2D(Vec2 position) {
            // The same value again keeps the cache: a frame that rewrites what stands recomputes nothing
            if (position.x != _x || position.y != _y) {
                _x = position.x;
                _y = position.y;
                InvalidateWorld();
            }
        }

        /// The turn against the parent
        [[nodiscard]] float GetRotationDegrees() const {
            return _rotation;
        }

        /// Clockwise on the screen
        void SetRotationDegrees(float degrees) {
            if (degrees != _rotation) {
                _rotation = degrees;
                InvalidateWorld();
            }
        }

        /// Where the box stands in scene space
        [[nodiscard]] TransformPlacement GetWorldPlacement() const {
            if (_worldStale) {
                ResolveWorld();
            }
            return _world;
        }

        /// The map from the box space of the node (the top left corner of its unturned box is (0, 0) there) to scene space
        [[nodiscard]] Affine2D GetWorld2D() const;

        /// Marks the cached place of this node, and of those below it, stale
        void InvalidateWorld();

    private:
        /// Composes the place from the parents, the nearest first resolved, and keeps it where every later change reaches it
        void ResolveWorld() const;

        BE_REFLECT_FIELD float _x = 0.0f;
        BE_REFLECT_FIELD float _y = 0.0f;
        BE_REFLECT_FIELD float _rotation = 0.0f;  ///< degrees, clockwise on the screen
        mutable bool _worldStale = true;
        mutable bool _mapStale = true;  ///< of _worldMap, which is made on demand
        mutable TransformPlacement _world;
        mutable Affine2D _worldMap;
    };

}  // namespace BECore
