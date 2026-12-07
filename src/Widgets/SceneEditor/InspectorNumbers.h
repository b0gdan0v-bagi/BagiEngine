#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class IComponent;
    class SceneNode;
    class TransformComponent;

    /// One number of a view the inspector shows in place of the stored fields of a component, read and written through its accessors
    struct InspectorNumber {
        /// The serialized name of the field it writes: the key of its touch mark, its default mark and its help
        StringView field;
        float (*get)(const IComponent& component);
        void (*set)(IComponent& component, float value);
        /// What it is called where several numbers stand for one field; empty: the field's name
        StringView label{};

        [[nodiscard]] StringView Label() const {
            return label.empty() ? field : label;
        }
    };

    /// True for a transform that its 2D view says whole: no depth, no depth scale and no turn off the Z axis
    [[nodiscard]] bool IsPlanarTransform(const TransformComponent& transform);

    /// True when a component of @p node is spatial (IComponent::IsSpatial)
    [[nodiscard]] bool HasSpatialComponent(const SceneNode& node);

    /// True for a transform shown in three dimensions: one that is not planar, or one of a node with a spatial component
    [[nodiscard]] bool IsSpatialTransform(const TransformComponent& transform);

    /**
     * @brief The numbers the inspector shows for @p component; empty for one it draws field by field
     *
     * A TransformComponent: the position, the turn in degrees and the scale as 2D sees them, or all three dimensions of each when
     * IsSpatialTransform() or @p keepSpatial. A RectComponent: its size and pivot. A class derived from either is drawn field by field, since a view
     * would leave its own fields out.
     *
     * The three angles of the spatial view are those of Quat::ToEuler, in degrees. Once one is written, they are shown as written for as long as the
     * stored quaternion is the one they made: the quaternion alone cannot say a pitch past 90 degrees, so a drag would jump there.
     */
    [[nodiscard]] Span<const InspectorNumber> InspectorNumbersOf(const IComponent& component, bool keepSpatial = false);

}  // namespace BECore
