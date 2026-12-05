#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    struct TypeInfo;

    /// How far a diff goes into the fields: `Deep` down to single fields and list items, `WholeFields` writes each differing field complete
    CORE_ENUM(NodeOverrideDepth, uint8_t, Deep, WholeFields)

    /// One object in the three documents a diff compares: each member is the element that holds the object's fields
    struct NodeOverrideTrees {
        pugi::xml_node base;    // the normal form (what XmlSerializer writes) of what the file loads as
        pugi::xml_node live;    // the normal form of the object the override has to give
        pugi::xml_node target;  // the element of the file the override is applied to, as written there
    };

    /**
     * @brief Writes into @p out the override that turns what @p trees.target loads as into @p trees.live: attributes, whole
     * fields and patch elements (NodeOverridePatch.h) whose paths start at that element
     *
     * Only what differs between `base` and `live` is written, and nothing when they are equal. With `Deep` a list whose items
     * have a key is changed item by item, and an object held by value or pointer, as reflection says of @p type, field by field;
     * a path only leads through elements `target` has, else the field is written whole one level up. The rules: `CLAUDE.md` of
     * this folder, "The diff".
     *
     * Nothing is checked against a load: the caller applies the override and reads the result.
     *
     * @param type The class of the object; null: no field of it is walked into
     * @param out An element without these fields, typically a `<component>` of a reference; the patch elements go after the fields
     * @return why not, for a differing field that is written both as an attribute and as an element; @p out is then of no use
     */
    std::expected<void, String> AppendNodeOverrideDiff(const NodeOverrideTrees& trees, const TypeInfo* type, NodeOverrideDepth depth, pugi::xml_node out);

}  // namespace BECore
