#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>
// clang-format on
#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>

/**
 * @file PhysicsPose3D.h
 * @brief Where the bodies of nodes stand in 3D, composed from the local values of the transforms with Jolt's math, in scene units
 *
 * The twin of `Internal/PhysicsPose.h`. Every number that reaches Jolt or comes back goes through here, never through TransformComponent's world
 * cache, so it has the same bits on every platform (`Physics/CLAUDE.md`, "Determinism"). The origin of a body is the position of its node: a
 * RectComponent does not move it.
 */

namespace BECore {

    class SceneNode;
    class TransformComponent;

    [[nodiscard]] inline JPH::Vec3 ToJolt(const Vec3& value) {
        return JPH::Vec3(value.x, value.y, value.z);
    }

    [[nodiscard]] inline Vec3 ToVec3(const JPH::Vec3& value) {
        return {value.GetX(), value.GetY(), value.GetZ()};
    }

    /// The turn @p rotation stands for; a quaternion that has no direction (zero, or not a number) is no turn
    [[nodiscard]] JPH::Quat ToJoltRotation(const Quat& rotation);

    /// A map of space that turns, scales evenly and moves: v -> position + scale * (rotation v)
    struct PhysicsFrame3D {
        JPH::Vec3 position = JPH::Vec3::sZero();
        JPH::Quat rotation = JPH::Quat::sIdentity();
        float scale = 1.0f;

        [[nodiscard]] JPH::Vec3 Apply(const JPH::Vec3& point) const {
            return position + rotation * point * scale;
        }

        [[nodiscard]] JPH::Vec3 Invert(const JPH::Vec3& point) const {
            return rotation.InverseRotate(point - position) / scale;
        }

        [[nodiscard]] bool operator==(const PhysicsFrame3D& other) const {
            return position == other.position && rotation == other.rotation && scale == other.scale;
        }
    };

    /// What the place of a body is made of: its own values and the map above it. Compared from step to step, so a write from outside shows
    struct PhysicsBodyInputs3D {
        Vec3 position;  // of the transform of the node
        Quat rotation;
        PhysicsFrame3D above;  // ComposeAbove3D() of the node

        /// True when the transform of the node is that of @p other, whatever is above
        [[nodiscard]] bool IsOwnSame(const PhysicsBodyInputs3D& other) const {
            return position == other.position && rotation == other.rotation;
        }

        [[nodiscard]] bool operator==(const PhysicsBodyInputs3D& other) const {
            return IsOwnSame(other) && above == other.above;
        }
    };

    /// A place and a turn; the unit is that of the function that gives it
    struct BodyPose3D {
        JPH::Vec3 position = JPH::Vec3::sZero();
        JPH::Quat rotation = JPH::Quat::sIdentity();
    };

    /// Where a world would stand a body
    struct PhysicsBodyPlace3D {
        PhysicsFrame3D above;  // ComposeAbove3D() of its node
        BodyPose3D pose;       // in metres
    };

    /// The map from the space of the parent of @p node into the scene; empty when a scale above @p node is not even and positive, or the product
    /// of them is outside `PhysicsLimits::kMinScale` to `kMaxScale`
    [[nodiscard]] Optional<PhysicsFrame3D> ComposeAbove3D(const SceneNode& node);

    /// The scale of the transform of @p node, 1 without a transform; empty when it is not even (x = y = z) and positive
    [[nodiscard]] Optional<float> FindEvenScale3D(const SceneNode& node);

    /// The map from the space of @p node into that of @p top, which is @p node or a node above it, without the transform of @p top itself: the
    /// transforms of @p node and of those between are in; empty as ComposeAbove3D()
    [[nodiscard]] Optional<PhysicsFrame3D> ComposeInto3D(const SceneNode& top, const SceneNode& node);

    [[nodiscard]] PhysicsBodyInputs3D ReadBodyInputs3D(const TransformComponent& transform, const PhysicsFrame3D& above);

    /// Where the node of @p inputs stands in the scene, in scene units; a rotation that is no turn (zero or not a number) is the identity
    [[nodiscard]] BodyPose3D ComposePose3D(const PhysicsBodyInputs3D& inputs);

    /// Moves and turns @p transform so that its node stands at @p pose, in scene units, in the scene: the whole rotation is written
    void WritePose3D(const PhysicsFrame3D& above, const BodyPose3D& pose, TransformComponent& transform);

    /// Moves @p transform so that its node stands at @p position, in scene units, in the scene; the rotation stays as it is
    void WritePosition3D(const PhysicsFrame3D& above, const JPH::Vec3& position, TransformComponent& transform);

    /// Where a body of @p inputs stands, in metres; empty when that is farther than Jolt takes, or is not a number
    [[nodiscard]] Optional<BodyPose3D> ToBodyPose3D(const PhysicsBodyInputs3D& inputs, float unitsPerMeter);

    /**
     * @brief Where a world would stand a body of @p node, @p dynamic or not, read from the components alone; empty where it would make none
     * (the refusals of PhysicsBodyRefusal). Neither the body component nor its being enabled is asked for
     */
    [[nodiscard]] Optional<PhysicsBodyPlace3D> PlaceBodyWithoutWorld3D(const SceneNode& node, bool dynamic, float unitsPerMeter);

}  // namespace BECore
