#include "PhysicsPose.h"

#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Internal/PhysicsRules.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kDegreesPerRadian = 180.0f / std::numbers::pi_v<float>;

        /// The map from the box space of @p node into that of its parent, applied after @p frame
        bool AppendNode(const SceneNode& node, PhysicsFrame& frame) {
            const TransformComponent* const transform = node.FindTransform();
            if (transform == nullptr) {
                return true;
            }
            const Vec3 scale = transform->GetScale();
            if (!(scale.x > 0.0f && scale.x == scale.y)) {
                return false;
            }
            const b2Vec2 pivot = PhysicsBoxPivot(node);
            const Vec2 position = transform->GetPosition2D();
            const b2Rot heading = PhysicsHeading(transform->GetRotation());
            // The turn and the scale are about the pivot, which only the position moves
            const b2Vec2 corner = b2Sub(b2Add({position.x, position.y}, pivot), b2MulSV(scale.x, b2RotateVector(heading, pivot)));
            frame.position = frame.Apply(corner);
            frame.rotation = b2NormalizeRot(b2MulRot(frame.rotation, heading));
            frame.scale *= scale.x;
            return true;
        }

        /// The nodes from below @p top, which is null for all of them, down to @p node
        bool ComposeChain(const SceneNode* node, const SceneNode* top, PhysicsFrame& frame) {
            return node == nullptr || node == top || (ComposeChain(node->GetParent(), top, frame) && AppendNode(*node, frame));
        }

        Optional<PhysicsFrame> Compose(const SceneNode* node, const SceneNode* top) {
            PhysicsFrame frame;
            if (!ComposeChain(node, top, frame) || !(frame.scale >= PhysicsLimits::kMinScale && frame.scale <= PhysicsLimits::kMaxScale)) {
                return {};
            }
            return frame;
        }

    }  // namespace

    b2Rot PhysicsHeading(const Quat& rotation) {
        // Neither side depends on the length of the quaternion once the axis is normalized
        const float x = rotation.w * rotation.w + rotation.x * rotation.x - rotation.y * rotation.y - rotation.z * rotation.z;
        const float y = 2.0f * (rotation.x * rotation.y + rotation.z * rotation.w);
        const float length = std::sqrt(x * x + y * y);
        if (!(length > 0.0f) || !std::isfinite(length)) {
            return b2Rot_identity;
        }
        return {x / length, y / length};
    }

    b2Vec2 PhysicsBoxSize(const SceneNode& node) {
        const RectComponent* const rect = node.FindRect();
        if (rect == nullptr) {
            return {0.0f, 0.0f};
        }
        const Vec2 size = rect->GetSize();
        return {size.x, size.y};
    }

    b2Vec2 PhysicsBoxPivot(const SceneNode& node) {
        const RectComponent* const rect = node.FindRect();
        if (rect == nullptr) {
            return {0.0f, 0.0f};
        }
        const Vec2 size = rect->GetSize();
        const Vec2 pivot = rect->GetPivot();
        return {pivot.x * size.x, pivot.y * size.y};
    }

    Optional<PhysicsFrame> ComposeAbove(const SceneNode& node) {
        return Compose(node.GetParent(), nullptr);
    }

    Optional<PhysicsFrame> ComposeBetween(const SceneNode& top, const SceneNode& node) {
        return Compose(node.GetParent(), &top);
    }

    PhysicsBodyInputs ReadBodyInputs(const SceneNode& node, const TransformComponent& transform, const PhysicsFrame& above) {
        const Vec2 position = transform.GetPosition2D();
        return {{position.x, position.y}, transform.GetRotation(), PhysicsBoxPivot(node), above};
    }

    b2Transform ComposePose(const PhysicsBodyInputs& inputs) {
        const b2Vec2 pivot = inputs.above.Apply(b2Add(inputs.position, inputs.pivot));
        return {pivot, b2NormalizeRot(b2MulRot(inputs.above.rotation, PhysicsHeading(inputs.rotation)))};
    }

    void WritePivot(const PhysicsBodyInputs& inputs, b2Vec2 pivot, TransformComponent& transform) {
        const b2Vec2 position = b2Sub(inputs.above.Invert(pivot), inputs.pivot);
        transform.SetPosition2D({position.x, position.y});
    }

    void WriteHeading(const PhysicsFrame& above, b2Rot heading, TransformComponent& transform) {
        transform.SetRotationDegrees(b2Rot_GetAngle(b2InvMulRot(above.rotation, heading)) * kDegreesPerRadian);
    }

}  // namespace BECore
