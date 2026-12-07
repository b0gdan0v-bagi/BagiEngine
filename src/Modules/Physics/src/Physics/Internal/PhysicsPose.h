#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <box2d/math_functions.h>

/**
 * @file PhysicsPose.h
 * @brief Where the boxes of nodes stand, composed from the local values of the transforms with Box2D's math, in scene units
 *
 * Every number that reaches Box2D or comes back goes through here, never through TransformComponent's world cache, so it has the same bits on
 * every platform (`Physics/CLAUDE.md`, "Determinism").
 */

namespace BECore {

    class SceneNode;
    class TransformComponent;

    /// A map of the plane that turns, scales evenly and moves: v -> position + scale * (rotation v)
    struct PhysicsFrame {
        b2Vec2 position{0.0f, 0.0f};
        b2Rot rotation = b2Rot_identity;
        float scale = 1.0f;

        [[nodiscard]] b2Vec2 Apply(b2Vec2 point) const {
            return b2Add(position, b2MulSV(scale, b2RotateVector(rotation, point)));
        }

        [[nodiscard]] b2Vec2 Invert(b2Vec2 point) const {
            const b2Vec2 turned = b2InvRotateVector(rotation, b2Sub(point, position));
            return {turned.x / scale, turned.y / scale};
        }

        [[nodiscard]] bool operator==(const PhysicsFrame& other) const {
            return position.x == other.position.x && position.y == other.position.y && rotation.c == other.rotation.c && rotation.s == other.rotation.s && scale == other.scale;
        }
    };

    /// What the place of a body is made of: its own values and the map above it. Compared from step to step, so a write from outside shows
    struct PhysicsBodyInputs {
        b2Vec2 position{0.0f, 0.0f};  // of the transform of the node
        Quat rotation;
        b2Vec2 pivot{0.0f, 0.0f};  // PhysicsBoxPivot() of the node
        PhysicsFrame above;        // ComposeAbove() of the node

        /// True when the transform or the box of the node are those of @p other, whatever is above
        [[nodiscard]] bool IsOwnSame(const PhysicsBodyInputs& other) const {
            return position.x == other.position.x && position.y == other.position.y && rotation == other.rotation && pivot.x == other.pivot.x && pivot.y == other.pivot.y;
        }

        [[nodiscard]] bool operator==(const PhysicsBodyInputs& other) const {
            return IsOwnSame(other) && above == other.above;
        }
    };

    /// The turn @p rotation shows in 2D: the heading of the turned X axis in the XY plane; none where that axis points along Z
    [[nodiscard]] b2Rot PhysicsHeading(const Quat& rotation);

    /// The size of the box of @p node, zero without a RectComponent
    [[nodiscard]] b2Vec2 PhysicsBoxSize(const SceneNode& node);

    /// The pivot of the box of @p node as a point of its box space, the corner without a RectComponent
    [[nodiscard]] b2Vec2 PhysicsBoxPivot(const SceneNode& node);

    /// The map from the box space of the parent of @p node into the scene; empty when a scale above @p node is not even and positive, or too far from 1
    [[nodiscard]] Optional<PhysicsFrame> ComposeAbove(const SceneNode& node);

    /// The map from the box space of the parent of @p node into that of @p top, a node above it; empty as ComposeAbove()
    [[nodiscard]] Optional<PhysicsFrame> ComposeBetween(const SceneNode& top, const SceneNode& node);

    [[nodiscard]] PhysicsBodyInputs ReadBodyInputs(const SceneNode& node, const TransformComponent& transform, const PhysicsFrame& above);

    /// Where the pivot of the box is in the scene, and its heading
    [[nodiscard]] b2Transform ComposePose(const PhysicsBodyInputs& inputs);

    /// Moves @p transform so that the pivot of its box, @p inputs.pivot, is at @p pivot in the scene; the z stays
    void WritePivot(const PhysicsBodyInputs& inputs, b2Vec2 pivot, TransformComponent& transform);

    /// Turns @p transform so that its node has the heading @p heading in the scene; the rotation becomes one about Z
    void WriteHeading(const PhysicsFrame& above, b2Rot heading, TransformComponent& transform);

}  // namespace BECore
