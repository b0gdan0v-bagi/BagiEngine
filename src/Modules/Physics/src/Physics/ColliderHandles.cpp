#include "ColliderHandles.h"

#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/CapsuleColliderComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <Physics/Internal/ColliderShapeBuilder.h>
#include <Physics/Internal/PhysicsRules.h>
#include <box2d/box2d.h>
#include <cmath>

namespace BECore {

    namespace {

        /// Round the box, corners at the even places
        constexpr Array<ColliderHandleId, kMaxColliderHandles> kBoxHandles{{{-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}}};
        constexpr Array<ColliderHandleId, 4> kRoundHandles{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};

        /**
         * @brief The least half side, radius or half height a drag leaves, in metres
         *
         * Above what Box2D refuses, so the shape stays and its handles with it.
         */
        float MinHalfMetres() {
            return 2.0f * B2_LINEAR_SLOP;
        }

        /// A collider where a world would put it
        struct PlacedCollider {
            ColliderPlacement placement;
            b2Transform pose;  // of its body, in metres

            [[nodiscard]] Vec2 ToScene(b2Vec2 inBody) const {
                const b2Vec2 point = b2MulSV(placement.unitsPerMeter, b2TransformPoint(pose, inBody));
                return {point.x, point.y};
            }

            [[nodiscard]] b2Vec2 ToBody(Vec2 inScene) const {
                return b2InvTransformPoint(pose, {inScene.x / placement.unitsPerMeter, inScene.y / placement.unitsPerMeter});
            }
        };

        Optional<PlacedCollider> Place(const ColliderComponent& collider) {
            const SceneNode& node = collider.GetNode();
            const SceneNode* const bodyNode = FindBodyNode(node);
            const SceneNode& origin = bodyNode != nullptr ? *bodyNode : node;
            const RigidBodyComponent* const body = FindBodyComponent(origin);
            const float unitsPerMeter = FindUnitsPerMeter(node);
            const Optional<PhysicsBodyPlace> placed = PlaceBodyWithoutWorld(origin, body != nullptr && body->GetBodyType() == RigidBodyType::Dynamic, unitsPerMeter);
            if (!placed) {
                return {};
            }
            const Optional<ColliderPlacement> placement = PlaceCollider(origin, placed->above, node, collider.GetOffset(), unitsPerMeter);
            ComponentProblems ignored;  // content_validate and the step tell of them
            if (!placement || placement->IsFlat() || !CheckOffset(collider.GetOffset(), ignored)) {
                return {};
            }
            return PlacedCollider{*placement, placed->pose};
        }

        void AddHandle(ColliderOutline& outline, ColliderHandleId id, Vec2 position) {
            outline.handles.push_back({id, position});
        }

        void OutlineBox(const PlacedCollider& placed, Vec2 size, ColliderOutline& outline) {
            outline.kind = ColliderOutlineKind::Box;
            const b2Vec2 half{0.5f * std::abs(size.x), 0.5f * std::abs(size.y)};
            for (size_t i = 0; i < kBoxHandles.size(); ++i) {
                const ColliderHandleId id = kBoxHandles[i];
                const Vec2 position = placed.ToScene(placed.placement.Map({static_cast<float>(id.x) * half.x, static_cast<float>(id.y) * half.y}));
                AddHandle(outline, id, position);
                if (i % 2 == 0) {
                    outline.corners[i / 2] = position;
                }
            }
        }

        void OutlineCircle(const PlacedCollider& placed, const b2Circle& circle, ColliderOutline& outline) {
            outline.kind = ColliderOutlineKind::Circle;
            outline.center1 = placed.ToScene(circle.center);
            outline.center2 = outline.center1;
            outline.radius = circle.radius * placed.placement.unitsPerMeter;
            for (const ColliderHandleId id : kRoundHandles) {
                const b2Vec2 axis = id.x != 0 ? placed.placement.MapAxisX() : placed.placement.MapAxisY();
                const b2Vec2 reach = b2MulSV(static_cast<float>(id.x + id.y) * circle.radius, b2Normalize(axis));
                AddHandle(outline, id, placed.ToScene(b2Add(circle.center, reach)));
            }
        }

        /// The direction of a capsule along X or Y in its body and the one across it, towards the other axis of the node
        struct CapsuleFrame {
            b2Vec2 along;
            b2Vec2 across;
            float alongStretch;
            float acrossStretch;
        };

        CapsuleFrame FrameOfCapsule(const ColliderPlacement& placement, CapsuleAxis axis) {
            const b2Vec2 along = axis == CapsuleAxis::X ? placement.MapAxisX() : placement.MapAxisY();
            const b2Vec2 side = axis == CapsuleAxis::X ? placement.MapAxisY() : placement.MapAxisX();
            const b2Vec2 direction = b2Normalize(along);
            b2Vec2 across = b2LeftPerp(direction);
            if (b2Dot(across, side) < 0.0f) {
                across = b2Neg(across);
            }
            return {direction, across, b2Length(along), b2Length(side)};
        }

        /// A capsule along X or Y, which where it is short is a circle with the same handles
        void OutlineCapsule(const PlacedCollider& placed, const ColliderGeometry& geometry, CapsuleAxis axis, ColliderOutline& outline) {
            const float unitsPerMeter = placed.placement.unitsPerMeter;
            const bool isCircle = geometry.kind == ColliderShapeKind::Circle;
            const b2Vec2 center1 = isCircle ? geometry.circle.center : geometry.capsule.center1;
            const b2Vec2 center2 = isCircle ? geometry.circle.center : geometry.capsule.center2;
            const float radius = isCircle ? geometry.circle.radius : geometry.capsule.radius;
            outline.kind = isCircle ? ColliderOutlineKind::Circle : ColliderOutlineKind::Capsule;
            outline.center1 = placed.ToScene(center1);
            outline.center2 = placed.ToScene(center2);
            outline.radius = radius * unitsPerMeter;
            const CapsuleFrame frame = FrameOfCapsule(placed.placement, axis);
            const b2Vec2 center = b2Lerp(center1, center2, 0.5f);
            const float toEnd = 0.5f * b2Distance(center1, center2) + radius;
            for (const ColliderHandleId id : kRoundHandles) {
                const int32_t alongSign = axis == CapsuleAxis::X ? id.x : id.y;
                const b2Vec2 reach = alongSign != 0 ? b2MulSV(static_cast<float>(alongSign) * toEnd, frame.along) : b2MulSV(static_cast<float>(id.x + id.y) * radius, frame.across);
                AddHandle(outline, id, placed.ToScene(b2Add(center, reach)));
            }
        }

        float Snap(float length, float step) {
            return step > 0.0f ? std::round(length / step) * step : length;
        }

        /// The least a dimension may be whose half, scaled by @p stretch, is a half side or a radius of the shape
        float MinHalf(const ColliderPlacement& placement, float stretch) {
            return MinHalfMetres() * placement.unitsPerMeter / stretch;
        }

        void DragBox(const PlacedCollider& placed, Vec2 fitted, ColliderHandleId handle, b2Vec2 point, const ColliderDragOptions& options, Vec3& size) {
            const b2Vec2 local = placed.placement.Unmap(point);
            // The box is symmetric about its centre, so a side is twice as far from it as the handle
            const float width = 2.0f * static_cast<float>(handle.x) * local.x;
            const float height = 2.0f * static_cast<float>(handle.y) * local.y;
            const float minWidth = 2.0f * MinHalf(placed.placement, b2Length(placed.placement.MapAxisX()));
            const float minHeight = 2.0f * MinHalf(placed.placement, b2Length(placed.placement.MapAxisY()));
            const Vec2 start{std::abs(fitted.x), std::abs(fitted.y)};
            if (options.keepAspect && handle.x != 0 && handle.y != 0 && start.x > 0.0f && start.y > 0.0f) {
                // The side that grew more leads, and the snap is its length
                const bool byWidth = width / start.x >= height / start.y;
                const float leading = Snap(byWidth ? width : height, options.snapStep);
                const float factor = eastl::max({leading / (byWidth ? start.x : start.y), minWidth / start.x, minHeight / start.y});
                size.x = start.x * factor;
                size.y = start.y * factor;
                return;
            }
            if (handle.x != 0) {
                size.x = eastl::max(Snap(width, options.snapStep), minWidth);
            }
            if (handle.y != 0) {
                size.y = eastl::max(Snap(height, options.snapStep), minHeight);
            }
        }

        /// The radius of a circle about the centre of the collider that goes through @p point
        float DragCircle(const PlacedCollider& placed, b2Vec2 point, const ColliderDragOptions& options) {
            const ColliderPlacement& placement = placed.placement;
            const float stretch = eastl::max(b2Length(placement.MapAxisX()), b2Length(placement.MapAxisY()));
            const float radius = b2Distance(point, placement.Map({0.0f, 0.0f})) * placement.unitsPerMeter / stretch;
            return eastl::max(Snap(radius, options.snapStep), MinHalf(placement, stretch));
        }

        void DragCapsule(const PlacedCollider& placed, CapsuleAxis axis, float fittedHeight, ColliderHandleId handle, b2Vec2 point, const ColliderDragOptions& options,
                         ColliderDimensions& dimensions) {
            const ColliderPlacement& placement = placed.placement;
            const CapsuleFrame frame = FrameOfCapsule(placement, axis);
            const b2Vec2 fromCentre = b2MulSV(placement.unitsPerMeter, b2Sub(point, placement.Map({0.0f, 0.0f})));
            const int32_t alongSign = axis == CapsuleAxis::X ? handle.x : handle.y;
            if (alongSign != 0) {
                const float height = 2.0f * static_cast<float>(alongSign) * b2Dot(fromCentre, frame.along) / frame.alongStretch;
                dimensions.height = eastl::max(Snap(height, options.snapStep), 2.0f * MinHalf(placement, frame.alongStretch));
                return;
            }
            const float reach = static_cast<float>(handle.x + handle.y) * b2Dot(fromCentre, frame.across);
            float stretch = frame.acrossStretch;
            // So short a capsule is a circle, which the larger stretch scales
            if (fittedHeight * stretch <= 2.0f * reach) {
                stretch = eastl::max(frame.alongStretch, frame.acrossStretch);
            }
            dimensions.radius = eastl::max(Snap(reach / stretch, options.snapStep), MinHalf(placement, stretch));
        }

        bool IsRoundHandle(ColliderHandleId handle) {
            return eastl::find(kRoundHandles.begin(), kRoundHandles.end(), handle) != kRoundHandles.end();
        }

    }  // namespace

    Optional<ColliderDimensions> ReadColliderDimensions(const ColliderComponent& collider) {
        if (const auto* const box = collider.Cast<BoxColliderComponent>()) {
            return ColliderDimensions{.size = box->GetSize()};
        }
        if (const auto* const sphere = collider.Cast<SphereColliderComponent>()) {
            return ColliderDimensions{.size = {}, .radius = sphere->GetRadius()};
        }
        if (const auto* const capsule = collider.Cast<CapsuleColliderComponent>()) {
            return ColliderDimensions{.size = {}, .radius = capsule->GetRadius(), .height = capsule->GetHeight()};
        }
        return {};
    }

    void WriteColliderDimensions(ColliderComponent& collider, const ColliderDimensions& dimensions) {
        if (auto* const box = collider.Cast<BoxColliderComponent>()) {
            const Vec3 size = box->GetSize();
            if (size.x != dimensions.size.x || size.y != dimensions.size.y || size.z != dimensions.size.z) {
                box->SetSize(dimensions.size);
            }
        } else if (auto* const sphere = collider.Cast<SphereColliderComponent>()) {
            if (sphere->GetRadius() != dimensions.radius) {
                sphere->SetRadius(dimensions.radius);
            }
        } else if (auto* const capsule = collider.Cast<CapsuleColliderComponent>()) {
            if (capsule->GetRadius() != dimensions.radius) {
                capsule->SetRadius(dimensions.radius);
            }
            if (capsule->GetHeight() != dimensions.height) {
                capsule->SetHeight(dimensions.height);
            }
        }
    }

    Optional<ColliderOutline> OutlineCollider(const ColliderComponent& collider) {
        const auto* const box = collider.Cast<BoxColliderComponent>();
        const auto* const capsule = collider.Cast<CapsuleColliderComponent>();
        if (box == nullptr && capsule == nullptr && collider.Cast<SphereColliderComponent>() == nullptr) {
            return {};
        }
        const Optional<PlacedCollider> placed = Place(collider);
        if (!placed) {
            return {};
        }
        // The step's own builder says whether there is a shape and how large a round one is
        ComponentProblems ignored;
        ColliderShapeBuilder builder(placed->placement, ignored);
        collider.BuildShape(builder);
        const ColliderGeometry& geometry = builder.GetGeometry();
        if (geometry.kind == ColliderShapeKind::None) {
            return {};
        }
        ColliderOutline outline;
        if (box != nullptr) {
            OutlineBox(*placed, BoxColliderComponent::FitSize(box->GetSize(), builder.GetBoxSize()), outline);
        } else if (capsule != nullptr && capsule->GetAxis() != CapsuleAxis::Z) {
            OutlineCapsule(*placed, geometry, capsule->GetAxis(), outline);
        } else {
            OutlineCircle(*placed, geometry.circle, outline);
        }
        return outline;
    }

    Optional<ColliderDimensions> DragColliderHandle(const ColliderComponent& collider, const ColliderDimensions& from, ColliderHandleId handle, Vec2 point, const ColliderDragOptions& options) {
        const auto* const box = collider.Cast<BoxColliderComponent>();
        const auto* const capsule = collider.Cast<CapsuleColliderComponent>();
        const bool known = box != nullptr ? eastl::find(kBoxHandles.begin(), kBoxHandles.end(), handle) != kBoxHandles.end()
                                          : (capsule != nullptr || collider.Cast<SphereColliderComponent>() != nullptr) && IsRoundHandle(handle);
        if (!known || !std::isfinite(point.x) || !std::isfinite(point.y)) {
            return {};
        }
        const Optional<PlacedCollider> placed = Place(collider);
        if (!placed) {
            return {};
        }
        const Vec2 nodeBox{placed->placement.boxSize.x, placed->placement.boxSize.y};
        const b2Vec2 inBody = placed->ToBody(point);
        ColliderDimensions dimensions = from;
        if (box != nullptr) {
            DragBox(*placed, BoxColliderComponent::FitSize(from.size, nodeBox), handle, inBody, options, dimensions.size);
        } else if (capsule != nullptr && capsule->GetAxis() != CapsuleAxis::Z) {
            DragCapsule(*placed, capsule->GetAxis(), CapsuleColliderComponent::FitHeight(from.height, capsule->GetAxis(), nodeBox), handle, inBody, options, dimensions);
        } else {
            dimensions.radius = DragCircle(*placed, inBody, options);
        }
        return dimensions;
    }

}  // namespace BECore
