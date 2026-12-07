#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore {

    /// The map from the space of @p node to the 3D world: that of its transform, else of the nearest node above that has one; the identity without any
    [[nodiscard]] inline Mat4 GetSpatialWorld(const SceneNode& node) {
        for (const SceneNode* at = &node; at != nullptr; at = at->GetParent()) {
            if (const TransformComponent* const transform = at->FindTransform()) {
                return transform->GetWorldMatrix();
            }
        }
        return Mat4::Identity();
    }

    /// Where the unit axis @p axis of a node placed by @p world points; @p axis itself where a scale of zero leaves no direction
    [[nodiscard]] inline Vec3 GetSpatialDirection(const Mat4& world, const Vec3& axis) {
        const Vec3 direction = world.TransformDirection(axis).Normalized();
        return direction.LengthSquared() > 0.0f ? direction : axis;
    }

}  // namespace BECore
