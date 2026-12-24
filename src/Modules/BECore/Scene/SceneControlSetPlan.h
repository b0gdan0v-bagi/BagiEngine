#pragma once

#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <expected>

namespace BECore {

    class IComponent;

    /// What the path of a `scene_set` ends at: one leaf, a value a UI file writes as one text, a `Quat` given as a turn in degrees, a reference to a
    /// node or a component, or a three-component vector of floats or of doubles
    CORE_ENUM(SceneSetShape, uint8_t, Leaf, Length, Color, Corners, Turn, Reference, Vector3, Vector3d)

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
        /// Of a `Reference` alone
        PropertyReference reference;
        FixedVector<Leaf, kMaxLeaves> leaves;
    };

    /// What `scene_get` answers for a path: one value, or a math value by its members
    struct SceneReadValue {
        struct Member {
            StringView name;
            PropertyValue value;
        };

        PropertyValue value;
        /// The parts of a vector, a quaternion or a rect; empty when `value` is the answer
        FixedVector<Member, SceneSetPlan::kMaxLeaves> members;
    };

    /**
     * @brief What a `scene_get` of @p path of @p component reads. Changes and interns nothing
     *
     * A leaf, the text of a whole value that `scene_set` takes, or the members of a math value. A list, a map and any other struct stay `not_a_value`,
     * and so does a math value behind a pointer or an optional, or in a struct that is itself an element.
     */
    [[nodiscard]] std::expected<SceneReadValue, PropertyError> ReadSceneValue(IComponent& component, StringView path);

    /**
     * @brief What a `scene_set` of @p value at @p path of @p component writes. Changes and interns nothing
     *
     * A path that ends at a length, a colour or the corners of a box takes it whole, as the text a UI file holds (`UIValueText.h`); a length and the corners
     * also take a number. A path that ends at a `Quat` takes a turn in degrees (`Control/DegreeTurn.h`), one that ends at a three-component vector a text
     * "x,y,z". Refused (`type_mismatch`) is only a value such a path cannot take; anything else is left for the write of the leaf to refuse.
     *
     * The leaf of a `Reference` holds the value as given: the caller makes the reference text of it, which takes the scene. A reference that cannot be
     * written is refused here (`read_only`, `hidden`), before an id is given for it.
     */
    [[nodiscard]] std::expected<SceneSetPlan, PropertyError> PlanSceneSet(IComponent& component, StringView path, const PropertyValue& value);

    /// What the field at the path of @p plan holds now: the leaf, or the text of a whole value (of a turn the three angles, of a vector its members)
    [[nodiscard]] std::expected<PropertyValue, PropertyError> ReadSceneSet(IComponent& component, const SceneSetPlan& plan);

}  // namespace BECore
