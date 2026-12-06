#pragma once

#include <BECore/Math/Quat.h>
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
    };

    /// The turn @p rotation shows in 2D: the heading of the turned X axis in the XY plane; none where that axis points along Z
    [[nodiscard]] b2Rot PhysicsHeading(const Quat& rotation);

    /// The size of the box of @p node, zero without a RectComponent
    [[nodiscard]] b2Vec2 PhysicsBoxSize(const SceneNode& node);

    /// The pivot of the box of @p node as a point of its box space, the corner without a RectComponent
    [[nodiscard]] b2Vec2 PhysicsBoxPivot(const SceneNode& node);

    /// The map from the box space of the parent of @p node into the scene; empty when a scale above @p node is not even and positive
    [[nodiscard]] Optional<PhysicsFrame> ComposeAbove(const SceneNode& node);

    /// Where the pivot of the box of @p node is in the scene, and its heading; @p above is ComposeAbove(node)
    [[nodiscard]] b2Transform ComposePose(const PhysicsFrame& above, const SceneNode& node, const TransformComponent& transform);

    /// Moves @p transform, that of @p node, so that the pivot of the box is at @p pivot in the scene; the z stays
    void WritePivot(const PhysicsFrame& above, b2Vec2 pivot, const SceneNode& node, TransformComponent& transform);

    /// Turns @p transform so that its node has the heading @p heading in the scene; the rotation becomes one about Z
    void WriteHeading(const PhysicsFrame& above, b2Rot heading, TransformComponent& transform);

}  // namespace BECore
