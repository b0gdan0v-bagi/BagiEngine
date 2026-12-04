#include "TransformComponent.h"

#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Generated/TransformComponent.gen.hpp>

namespace BECore {

    // The reason is at the fields
    static_assert(sizeof(TransformComponent) <= 184);

    namespace {

        constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;
        constexpr float kRadiansToDegrees = 180.0f / std::numbers::pi_v<float>;
        constexpr float kQuarterTurnDegrees = 90.0f;
        constexpr float kHalfTurnDegrees = 180.0f;
        constexpr float kShearNoise = 1e-5f;  // what composing turns and scales leaves of a right angle; far under a pixel of any box

        /// The transform of the nearest node above @p node that has one, or null
        const TransformComponent* FindParentTransform(const SceneNode& node) {
            for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
                if (const TransformComponent* const transform = above->FindTransform()) {
                    return transform;
                }
            }
            return nullptr;
        }

        const TransformComponent* FindParentOf(const TransformComponent& transform) {
            const SceneNode* const node = transform.TryGetNode();
            return node != nullptr ? FindParentTransform(*node) : nullptr;
        }

        const RectComponent* FindRectOf(const TransformComponent& transform) {
            const SceneNode* const node = transform.TryGetNode();
            return node != nullptr ? node->FindRect() : nullptr;
        }

        /// The size of the box of @p rect: none without one
        Vec2 SizeOfBox(const RectComponent* rect) {
            return rect != nullptr ? rect->GetSize() : Vec2{};
        }

        /// The pivot of the turn and the scale in box space: the corner without a rect
        Vec2 PivotInBox(const RectComponent* rect) {
            if (rect == nullptr) {
                return {};
            }
            const Vec2 size = rect->GetSize();
            const Vec2 pivot = rect->GetPivot();
            return {pivot.x * size.x, pivot.y * size.y};
        }

        /// The top left corner of the upright rect of @p place, whose scale and flips are set, around @p center, where the scene has the pivot
        Vec2 UprightCorner(const TransformPlacement& place, Vec2 center, const RectComponent* rect) {
            const Vec2 size = SizeOfBox(rect);
            const Vec2 pivot = PivotInBox(rect);
            return {center.x - (place.flipX ? size.x - pivot.x : pivot.x) * place.scale.x, center.y - (place.flipY ? size.y - pivot.y : pivot.y) * place.scale.y};
        }

        /// A scaled box with nothing above it but a move, whose unscaled corner is at @p corner: its own values say the place, with nothing to take apart
        TransformPlacement PlaceScaled(Vec2 corner, float degrees, Vec2 scale, const RectComponent* rect) {
            const Vec2 center = corner + PivotInBox(rect);
            if (scale.x == 0.0f || scale.y == 0.0f) {
                return {center, 0.0f, {}};
            }
            TransformPlacement place{{}, degrees, {std::abs(scale.x), std::abs(scale.y)}, scale.x < 0.0f, scale.y < 0.0f};
            place.corner = UprightCorner(place, center, rect);
            return place;
        }

        /// The place a box has under @p map, taken apart
        TransformPlacement PlaceOfMap(const Affine2D& map, const RectComponent* rect) {
            const Vec2 center = map.TransformPoint(PivotInBox(rect));
            const Optional<Affine2D::Parts> parts = map.Decompose();
            if (!parts) {
                return {center, 0.0f, {}};
            }
            TransformPlacement place{{}, parts->radians * kRadiansToDegrees, {parts->scale.x, std::abs(parts->scale.y)}};
            if (parts->scale.y < 0.0f) {
                // Of the two ways to say a mirror the one with the smaller turn: a box mirrored left to right is not one upside down and turned round
                if (std::abs(place.rotationDegrees) > kQuarterTurnDegrees) {
                    place.flipX = true;
                    place.rotationDegrees -= std::copysign(kHalfTurnDegrees, place.rotationDegrees);
                } else {
                    place.flipY = true;
                }
            }
            place.corner = UprightCorner(place, center, rect);
            place.sheared = std::abs(parts->shear) > kShearNoise;
            return place;
        }

    }  // namespace

    Affine2D MakeBoxMap(Vec2 corner, float rotationDegrees, Vec2 pivot) {
        const Affine2D moved = Affine2D::Translation(corner);
        // Nearly every box has no turn: its map stays exact and costs no sine
        if (rotationDegrees == 0.0f) {
            return moved;
        }
        return Affine2D::RotationAbout(corner + pivot, rotationDegrees * kDegreesToRadians) * moved;
    }

    void TransformComponent::ReadDegrees() const {
        // The heading of the turned X axis, for a turn about Z the turn itself; neither side depends on the length of the quaternion
        const double x = _rotation.x;
        const double y = _rotation.y;
        const double z = _rotation.z;
        const double w = _rotation.w;
        const auto degrees = static_cast<float>(std::atan2(2.0 * (x * y + z * w), w * w + x * x - y * y - z * z) * (static_cast<double>(kHalfTurnDegrees) / std::numbers::pi));
        KeepDegrees(degrees <= -kHalfTurnDegrees ? kHalfTurnDegrees : degrees);
    }

    Affine2D TransformComponent::GetWorld2D(const RectComponent* loose) const {
        static_cast<void>(GetWorldPlacement(loose));
        const RectComponent* const own = FindRectOf(*this);
        return MapOfWorld(own != nullptr ? own : loose);
    }

    Mat4 TransformComponent::GetWorldMatrix() const {
        static_cast<void>(GetWorldPlacement());
        return MatrixOfWorld(FindParentOf(*this), FindRectOf(*this));
    }

    TransformComponent::WorldMaps& TransformComponent::GetMaps() const {
        if (!_maps) {
            _maps = MakeUnique<WorldMaps>();
        }
        return *_maps;
    }

    Affine2D TransformComponent::MapOfWorld(const RectComponent* rect) const {
        const TransformPlacement place = PlaceOfWorld();
        if (_rigid && place.rotationDegrees == 0.0f) {
            return Affine2D::Translation(place.corner);
        }
        if (_mapStale) {
            const Vec2 pivot = PivotInBox(rect);
            // A scaled chain is composed with its map, but for a scaled node with a move at most above
            GetMaps().map = _rigid ? MakeBoxMap(place.corner, place.rotationDegrees, pivot) : MakeBoxMap(_above + Vec2{_x, _y}, DegreesOfRotation(), pivot) * Affine2D::ScaleAbout(pivot, GetScale2D());
            _mapStale = false;
        }
        return _maps->map;
    }

    const Mat4& TransformComponent::MatrixOfWorld(const TransformComponent* parent, const RectComponent* rect) const {
        if (_matrixStale) {
            const Vec2 pivot = PivotInBox(rect);
            const Vec3 toPivot{pivot.x, pivot.y, 0.0f};
            const Mat4 local = Mat4::Translation(GetPosition() + toPivot) * _rotation.Normalized().ToMat4() * Mat4::Scale(GetScale()) * Mat4::Translation(-toPivot);
            // The parent was resolved by whoever resolved this node
            GetMaps().matrix = parent != nullptr ? parent->MatrixOfWorld(FindParentOf(*parent), FindRectOf(*parent)) * local : local;
            _matrixStale = false;
        }
        return _maps->matrix;
    }

    void TransformComponent::InvalidateWorld() {
        // Below a stale one all is stale already
        if (_worldStale) {
            return;
        }
        _worldStale = true;
        InvalidateBelow();
    }

    void TransformComponent::WalkBelow() {
        _cachedBelow = false;
        if (SceneNode* const node = TryGetNode()) {
            node->InvalidateWorldsBelow();
        }
    }

    void TransformComponent::ResolveWorld(const RectComponent* loose) const {
        const SceneNode* const node = TryGetNode();
        const TransformComponent* const parent = node != nullptr ? FindParentTransform(*node) : nullptr;
        const RectComponent* const rect = node != nullptr ? node->FindRect() : loose;
        ComposeWorld(parent, rect);
        if (rect != nullptr) {
            _world.size = rect->GetSize();
            _world.pivot = _world.PivotInUpright(rect->GetPivot());
        }
        Scene* const scene = TryGetScene();
        // Kept only where every later change reaches it: in a scene, below a transform that is kept itself. A subtree taken out of its scene keeps
        // nothing and does not tell the scene, which it may outlive
        const bool kept = scene != nullptr && (parent != nullptr ? !parent->_worldStale : !node->IsTakenOut());
        _worldStale = !kept;
        if (kept) {
            if (parent != nullptr) {
                parent->_cachedBelow = true;
            }
            scene->WorldResolved({});
        }
    }

    void TransformComponent::ComposeWorld(const TransformComponent* parent, const RectComponent* rect) const {
        CheckDegrees();
        const TransformPlacement above = parent != nullptr ? parent->GetWorldPlacement() : TransformPlacement{};
        const Vec2 local{_x, _y};
        const bool unscaled = _scaleX == 1.0f && _scaleY == 1.0f;
        const bool aboveRigid = parent == nullptr || parent->_rigid;
        _planar = IsAboutZ() && (parent == nullptr || parent->_planar);
        _rigid = _planar && aboveRigid && unscaled;
        _flat = _rigid && above.rotationDegrees == 0.0f;
        _above = above.corner;
        _mapStale = true;
        _matrixStale = true;
        // Above is a move at most, which nearly every node has: the numbers add up
        if (_planar && aboveRigid && above.rotationDegrees == 0.0f) {
            _world = unscaled ? TransformPlacement{} : PlaceScaled(above.corner + local, DegreesOfRotation(), GetScale2D(), rect);
            return;
        }
        const RectComponent* const aboveRect = parent != nullptr ? FindRectOf(*parent) : nullptr;
        const Vec2 pivot = PivotInBox(rect);
        if (_rigid) {
            // The pivot goes where the parent takes it, and the box stands around it whatever its own turn
            _world = {parent->MapOfWorld(aboveRect).TransformPoint(local + pivot) - pivot, above.rotationDegrees + DegreesOfRotation()};
            return;
        }
        if (_planar) {
            GetMaps().map = parent->MapOfWorld(aboveRect) * MakeBoxMap(local, DegreesOfRotation(), pivot) * Affine2D::ScaleAbout(pivot, GetScale2D());
        } else {
            // Seen in 2D: the XY of the matrix, looked at along Z
            const Mat4& world = MatrixOfWorld(parent, rect);
            GetMaps().map = {{world(0, 0), world(1, 0)}, {world(0, 1), world(1, 1)}, {world(0, 3), world(1, 3)}};
        }
        _mapStale = false;
        _world = PlaceOfMap(_maps->map, rect);
    }

}  // namespace BECore
