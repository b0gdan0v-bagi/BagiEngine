#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class IComponent;
    class TransformComponent;

    /// One number of a view the inspector shows in place of the stored fields of a component, read and written through its accessors
    struct InspectorNumber {
        /// The serialized name of the field it writes: the key of its touch mark, its default mark and its help
        StringView field;
        float (*get)(const IComponent& component);
        void (*set)(IComponent& component, float value);
    };

    /// True for a transform that its 2D view says whole: no depth, no depth scale and no turn off the Z axis
    [[nodiscard]] bool IsPlanarTransform(const TransformComponent& transform);

    /**
     * @brief The numbers the inspector shows for @p component; empty for one it draws field by field
     *
     * A planar TransformComponent: the position, the turn in degrees and the scale as 2D sees them. A RectComponent: its size and pivot. A class
     * derived from either is drawn field by field, since a view would leave its own fields out.
     */
    [[nodiscard]] Span<const InspectorNumber> InspectorNumbersOf(const IComponent& component);

}  // namespace BECore
