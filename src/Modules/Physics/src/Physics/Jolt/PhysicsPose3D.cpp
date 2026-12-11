#include "PhysicsPose3D.h"

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Internal/PhysicsRules.h>
#include <cmath>

namespace BECore {

    namespace {

        JPH::Vec3 ToJolt(const Vec3& value) {
            return JPH::Vec3(value.x, value.y, value.z);
        }

        /// The turn @p rotation stands for; a quaternion that has no direction (zero, or not a number) is no turn
        JPH::Quat ToJoltRotation(const Quat& rotation) {
            const float length = std::sqrt(rotation.x * rotation.x + rotation.y * rotation.y + rotation.z * rotation.z + rotation.w * rotation.w);
            if (!(length > 0.0f) || !std::isfinite(length)) {
                return JPH::Quat::sIdentity();
            }
            return JPH::Quat(rotation.x / length, rotation.y / length, rotation.z / length, rotation.w / length);
        }

        /// The map from the space of @p node into that of its parent, applied after @p frame
        bool AppendNode(const SceneNode& node, PhysicsFrame3D& frame) {
            const TransformComponent* const transform = node.FindTransform();
            if (transform == nullptr) {
                return true;
            }
            const Optional<float> scale = FindEvenScale3D(node);
            if (!scale) {
                return false;
            }
            frame.position = frame.Apply(ToJolt(transform->GetPosition()));
            frame.rotation = (frame.rotation * ToJoltRotation(transform->GetRotation())).Normalized();
            frame.scale *= *scale;
            return true;
        }

        /// The nodes from below @p top, which is null for all of them, down to @p node
        bool ComposeChain(const SceneNode* node, const SceneNode* top, PhysicsFrame3D& frame) {
            return node == nullptr || node == top || (ComposeChain(node->GetParent(), top, frame) && AppendNode(*node, frame));
        }

        Optional<PhysicsFrame3D> Compose(const SceneNode* node, const SceneNode* top) {
            PhysicsFrame3D frame;
            if (!ComposeChain(node, top, frame) || !(frame.scale >= PhysicsLimits::kMinScale && frame.scale <= PhysicsLimits::kMaxScale)) {
                return {};
            }
            return frame;
        }

    }  // namespace

    Optional<float> FindEvenScale3D(const SceneNode& node) {
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return 1.0f;
        }
        const Vec3 scale = transform->GetScale();
        if (!(scale.x > 0.0f && scale.x == scale.y && scale.x == scale.z)) {
            return {};
        }
        return scale.x;
    }

    Optional<PhysicsFrame3D> ComposeAbove3D(const SceneNode& node) {
        return Compose(node.GetParent(), nullptr);
    }

    Optional<PhysicsFrame3D> ComposeInto3D(const SceneNode& top, const SceneNode& node) {
        return Compose(&node, &top);
    }

    PhysicsBodyInputs3D ReadBodyInputs3D(const TransformComponent& transform, const PhysicsFrame3D& above) {
        return {transform.GetPosition(), transform.GetRotation(), above};
    }

    BodyPose3D ComposePose3D(const PhysicsBodyInputs3D& inputs) {
        return {inputs.above.Apply(ToJolt(inputs.position)), (inputs.above.rotation * ToJoltRotation(inputs.rotation)).Normalized()};
    }

    void WritePose3D(const PhysicsFrame3D& above, const BodyPose3D& pose, TransformComponent& transform) {
        const JPH::Vec3 position = above.Invert(pose.position);
        const JPH::Quat rotation = (above.rotation.Conjugated() * pose.rotation).Normalized();
        transform.SetPosition({position.GetX(), position.GetY(), position.GetZ()});
        transform.SetRotation({rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()});
    }

    Optional<BodyPose3D> ToBodyPose3D(const PhysicsBodyInputs3D& inputs, float unitsPerMeter) {
        const BodyPose3D pose = ComposePose3D(inputs);
        const JPH::Vec3 position = pose.position / unitsPerMeter;
        // Written so that a number that is not one fails the test
        if (!(std::abs(position.GetX()) <= PhysicsLimits::kMaxMetres && std::abs(position.GetY()) <= PhysicsLimits::kMaxMetres && std::abs(position.GetZ()) <= PhysicsLimits::kMaxMetres)) {
            return {};
        }
        return BodyPose3D{position, pose.rotation};
    }

    Optional<PhysicsBodyPlace3D> PlaceBodyWithoutWorld3D(const SceneNode& node, bool dynamic, float unitsPerMeter) {
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr || (dynamic && FindMovingBodyNodeAbove(node) != nullptr)) {
            return {};
        }
        const Optional<PhysicsFrame3D> above = ComposeAbove3D(node);
        if (!above) {
            return {};
        }
        const Optional<BodyPose3D> pose = ToBodyPose3D(ReadBodyInputs3D(*transform, *above), unitsPerMeter);
        if (!pose) {
            return {};
        }
        return PhysicsBodyPlace3D{*above, *pose};
    }

}  // namespace BECore
