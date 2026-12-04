#pragma once

#include <BECore/Math/Affine2D.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <numbers>

namespace BECore {

    class RectComponent;

    /// Where the box of a node stands in scene space as 2D sees it: an upright rect (the box scaled, not turned) turned about its pivot
    struct TransformPlacement {
        Vec2 corner;                   ///< the top left corner of the upright rect, placed so that its pivot is where the scene has it
        float rotationDegrees = 0.0f;  ///< of the upright rect about its pivot, clockwise on the screen
        Vec2 scale{1.0f, 1.0f};        ///< the size of the upright rect against that of the box, never negative; (0, 0) where the world flattens the box
        bool flipX = false;            ///< the box is seen mirrored: its left side is on the right of the upright rect, and its pivot with it
        bool flipY = false;
        bool sheared = false;  ///< the turned upright rect only stands in for the box, which is a parallelogram: GetWorld2D() says it

        /// True where the box has no area in the scene: nothing of it is drawn or hit
        [[nodiscard]] bool IsFlat() const {
            return scale.x == 0.0f;
        }

        /// @p pivot, a point of the box from 0 to 1 on each axis, as the same point of the upright rect
        [[nodiscard]] Vec2 PivotInUpright(Vec2 pivot) const {
            return {flipX ? 1.0f - pivot.x : pivot.x, flipY ? 1.0f - pivot.y : pivot.y};
        }
    };

    /// The map from the box space of an unscaled box into the space of @p corner: its top left corner is there without the turn, which is clockwise on the screen about @p pivot, a point of box space
    [[nodiscard]] Affine2D MakeBoxMap(Vec2 corner, float rotationDegrees, Vec2 pivot);

    /**
     * The position, the rotation and the scale of a node in the space of its parent: the nearest ancestor node with a TransformComponent
     * (one without passes through), and the scene when there is none. The position is that of the top left corner of the unturned, unscaled
     * box in the parent's box space. The rotation and the scale act about the pivot of the box, and the nodes below follow both. The size
     * and the pivot of the box are the node's RectComponent. Code outside reads and writes the box through NodeBox.h.
     *
     * A 2D scene looks along +Z with +Y down, and sees the XY projection of the world: a turn about Z is clockwise on the screen for positive
     * degrees. The 2D accessors speak of that view; the rest of the values keeps what it is (a z, a turn off the Z axis, the z scale).
     *
     * The place in the scene is cached. The invariant: below a stale transform every transform is stale, so a read of a clean one walks
     * nothing and a write to a stale one costs nothing. The setters, those of the RectComponent, Initialize(), OnPropertyWritten() and the
     * edits of the tree invalidate it; a write of the fields past all of these (reflection) has to call OnPropertyWritten(). A component
     * without a node, one whose node has no scene and one in a subtree taken out of its scene cache nothing.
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

        /// The top left corner of the unturned, unscaled box, in the parent's box space
        [[nodiscard]] Vec3 GetPosition() const {
            return {_x, _y, _z};
        }

        void SetPosition(const Vec3& position) {
            // The same value again keeps the cache, here and in the other setters: a frame that rewrites what stands recomputes nothing
            if (position != GetPosition()) {
                _x = position.x;
                _y = position.y;
                _z = position.z;
                InvalidateWorld();
            }
        }

        [[nodiscard]] Vec2 GetPosition2D() const {
            return {_x, _y};
        }

        /// Keeps the z
        void SetPosition2D(Vec2 position) {
            SetPosition({position.x, position.y, _z});
        }

        /// The turn against the parent, as it is stored: one from a file or a client need not be of unit length
        [[nodiscard]] const Quat& GetRotation() const {
            return _rotation;
        }

        void SetRotation(const Quat& rotation) {
            if (rotation != _rotation) {
                _rotation = rotation;
                InvalidateWorld();
            }
        }

        /**
         * @brief The turn against the parent as 2D sees it, in degrees: what SetRotationDegrees() took
         *
         * For a rotation written another way, the heading of the turned X axis in the XY plane, in (-180, 180].
         */
        [[nodiscard]] float GetRotationDegrees() const {
            if (_rotation != _degreesOf) {
                ReadDegrees();
            }
            return _degrees;
        }

        /// A turn about Z, clockwise on a 2D screen for positive @p degrees; replaces the whole rotation
        void SetRotationDegrees(float degrees) {
            if (IsAboutZ() && degrees == GetRotationDegrees()) {
                return;
            }
            const float half = degrees * kHalfRadiansPerDegree;
            _rotation = {0.0f, 0.0f, std::sin(half), std::cos(half)};
            // Kept beside the quaternion made of it: the degrees read back exactly, and a node that spins pays no atan2
            _degrees = degrees;
            _degreesOf = _rotation;
            InvalidateWorld();
        }

        /// The scale against the parent, about the pivot of the box; negative mirrors
        [[nodiscard]] Vec3 GetScale() const {
            return {_scaleX, _scaleY, _scaleZ};
        }

        void SetScale(const Vec3& scale) {
            if (scale != GetScale()) {
                _scaleX = scale.x;
                _scaleY = scale.y;
                _scaleZ = scale.z;
                InvalidateWorld();
            }
        }

        [[nodiscard]] Vec2 GetScale2D() const {
            return {_scaleX, _scaleY};
        }

        /// Keeps the z scale
        void SetScale2D(Vec2 scale) {
            SetScale({scale.x, scale.y, _scaleZ});
        }

        /// Where the box stands in scene space. @p loose is the box of a component no node holds yet (a node only loaded), which cannot find it itself
        [[nodiscard]] TransformPlacement GetWorldPlacement(const RectComponent* loose = nullptr) const {
            if (_worldStale) {
                ResolveWorld(loose);
            }
            return _world;
        }

        /// The map from the box space of the node (the top left corner of its unturned, unscaled box is (0, 0) there) to scene space as 2D sees it; @p loose as for GetWorldPlacement()
        [[nodiscard]] Affine2D GetWorld2D(const RectComponent* loose = nullptr) const;

        /// The map from the box space of the node to scene space, made when first asked for
        [[nodiscard]] Mat4 GetWorldMatrix() const;

        /// Marks the cached place of this node, and of those below it, stale
        void InvalidateWorld();

    private:
        static constexpr float kHalfRadiansPerDegree = std::numbers::pi_v<float> / 360.0f;

        [[nodiscard]] bool IsAboutZ() const {
            return _rotation.x == 0.0f && _rotation.y == 0.0f;
        }

        /// The degrees of a rotation that was not written as degrees
        void ReadDegrees() const;

        /// Composes the place from the parents, the nearest first resolved, and keeps it where every later change reaches it
        void ResolveWorld(const RectComponent* loose) const;

        /// Writes _world and the flags of the chain; @p parent is resolved here, @p rect is the node's own
        void ComposeWorld(const TransformComponent* parent, const RectComponent* rect) const;

        /// The 2D map of a world just resolved, with @p rect as the node's box
        const Affine2D& MapOfWorld(const RectComponent* rect) const;

        /// The matrix of a world just resolved; @p parent and @p rect as for ComposeWorld()
        const Mat4& MatrixOfWorld(const TransformComponent* parent, const RectComponent* rect) const;

        BE_REFLECT_FIELD float _x = 0.0f;
        BE_REFLECT_FIELD float _y = 0.0f;
        BE_REFLECT_FIELD float _z = 0.0f;
        BE_REFLECT_FIELD Quat _rotation;
        BE_REFLECT_FIELD float _scaleX = 1.0f;
        BE_REFLECT_FIELD float _scaleY = 1.0f;
        BE_REFLECT_FIELD float _scaleZ = 1.0f;
        mutable Quat _degreesOf;  ///< the rotation _degrees belongs to; any other has them read anew
        mutable float _degrees = 0.0f;
        mutable bool _worldStale = true;
        mutable bool _mapStale = true;     ///< of _worldMap, which an unscaled planar chain makes on demand
        mutable bool _matrixStale = true;  ///< of _worldMatrix
        mutable bool _planar = true;       ///< no turn off the Z axis here or above: the 2D maps compose on their own
        mutable bool _rigid = true;        ///< planar, with no scale here or above: the turns sum
        mutable TransformPlacement _world;
        mutable Affine2D _worldMap;
        mutable UniquePtr<Mat4> _worldMatrix;  ///< apart from the component: most nodes are never asked for it
    };

}  // namespace BECore
