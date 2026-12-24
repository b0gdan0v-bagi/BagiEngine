#pragma once

#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <expected>

namespace BECore {

    class IComponent;

    /// What the path of a `scene_set` ends at: one leaf, a value a UI file writes as one text, or a `Quat` given as a turn in degrees
    CORE_ENUM(SceneSetShape, uint8_t, Leaf, Length, Color, Corners, Turn)

    /// The leaves one `scene_set` writes
    struct SceneSetPlan {
        struct Leaf {
            String path;
            PropertyValue value;
        };

        /// The most leaves one value is made of: the channels of a colour, the corners of a box, the members of a quaternion
        static constexpr size_t kMaxLeaves = 4;

        /// The path of the request, with `style` or `box` where a canvas element has the member there
        String path;
        SceneSetShape shape = SceneSetShape::Leaf;
        FixedVector<Leaf, kMaxLeaves> leaves;
    };

    /**
     * @brief What a `scene_set` of @p value at @p path of @p component writes. Changes and interns nothing
     *
     * A path that ends at a length, a colour or the corners of a box takes it whole, as the text a UI file holds (`UIValueText.h`); a length and the corners
     * also take a number. A path that ends at a `Quat` takes a turn in degrees (`Control/DegreeTurn.h`). Refused (`type_mismatch`) is only a value such a path
     * cannot take; anything else is left for the write of the leaf to refuse.
     */
    [[nodiscard]] std::expected<SceneSetPlan, PropertyError> PlanSceneSet(IComponent& component, StringView path, const PropertyValue& value);

    /// What the field at the path of @p plan holds now: the leaf, or the text of a whole value (of a turn the three angles)
    [[nodiscard]] std::expected<PropertyValue, PropertyError> ReadSceneSet(IComponent& component, const SceneSetPlan& plan);

}  // namespace BECore
