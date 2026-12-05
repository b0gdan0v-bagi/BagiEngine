#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <pugixml.hpp>

namespace BECore {

    class IComponent;
    struct TypeDesc;

    /// What the fields of a component are compared with
    CORE_ENUM(ComponentBaselineKind, uint8_t, Default, Prefab)

    /// A top-level field of a component that differs from its baseline
    struct ComponentFieldDifference {
        /// The serialized name of the field
        StringView field;
        /// What the baseline has, as one line of text
        StringView baselineText;
        /// False for a `readonly` field and for one that cannot be loaded: `Reset` refuses it
        bool resettable = true;
        ComponentBaselineKind baseline = ComponentBaselineKind::Default;
    };

    /// What the inspector compares the fields of a component with, and gives them back from
    class ComponentBaseline {
    public:
        /// The fields of @p component that differ; the span and its texts are valid until the next call of this object
        virtual Span<const ComponentFieldDifference> Compare(IComponent& component) = 0;

        /// Gives the field of this serialized name the value of the baseline, at once or when its owner gets to it. False, with nothing to come, for a field it refuses
        virtual bool Reset(IComponent& component, StringView field) = 0;

    protected:
        ~ComponentBaseline() = default;
    };

    /// What the `save` of the field @p name, of the type @p type, wrote under @p root, as one line short enough for a tooltip
    [[nodiscard]] String DescribeSavedValue(const TypeDesc& type, StringView name, pugi::xml_node root);

}  // namespace BECore
