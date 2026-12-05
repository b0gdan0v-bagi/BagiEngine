#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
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

    /// One node in the documents of a diff of node trees. Each member is a `<node>` element: its own fields, `<components>` of `<component type="..">`
    /// and `<children>` of `<node name="..">`, a list absent or empty when the node has none. A child of `base` or `live` that is an instance of a node
    /// file names it in `sourceRef`
    struct NodeOverrideNodes {
        pugi::xml_node base;    // the normal form of what the file loads as
        pugi::xml_node live;    // the normal form of the node the reference has to give
        pugi::xml_node added;   // `live` inline with defaults left out, its components and children in the same order: what a new component is written as
        pugi::xml_node target;  // the `<node>` of the file, as written there
    };

    /// Appends to @p patch, a `patch-add`, the element a new child node is written as; @p added is that node in NodeOverrideNodes::added
    using NewNodeWriterRef = FunctionRef<void(pugi::xml_node added, pugi::xml_node patch)>;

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

    /**
     * @brief Writes into @p reference, a `<node ref>`, what turns the components and child nodes of @p node.target into those of @p node.live
     *
     * A component of the node itself that changed is a `<component type="..">` override in `<components>`, its fields as AppendNodeOverrideDiff
     * writes them; everything else is a patch element of the node: components and child nodes removed or added, and what changed below a child.
     * The own fields of the node itself are not looked at: a reference states those as attributes. The rules: `CLAUDE.md` of this folder,
     * "Components and child nodes".
     *
     * @param writeNew Writes the child nodes that are new
     * @return why the difference cannot be said with a reference (components or children in another order, items nothing tells apart);
     *         @p reference is then of no use
     */
    std::expected<void, String> AppendNodeTreeDiff(const NodeOverrideNodes& node, NodeOverrideDepth depth, NewNodeWriterRef writeNew, pugi::xml_node reference);

}  // namespace BECore
