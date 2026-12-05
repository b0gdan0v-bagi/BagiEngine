#pragma once

#include <BECore/Types/Types.h>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief The path of a patch element of a node reference: which element of a node or component it changes
     *
     * `step ('.' step)*` with `step := field ('[' (attr '=')? value ']')?`, as in `elements[Plate].children[Title]`. A step
     * without a selector is the only child element `field`; with one it is the first element child of the only child element
     * `field` (the list) whose attribute `attr` (kOverrideKeyAttribute when not written) equals `value`. `field` and `attr`
     * are names (letters, digits, `_`, `-`, no digit or `-` first). `value` is not empty and holds no bracket; a `.` inside
     * the brackets is part of it, and so is a `=` after the one that ends `attr`.
     *
     * Parsed paths view the text they were parsed from, which must outlive them.
     */

    inline constexpr char kOverrideStepSeparator = '.';
    inline constexpr char kOverrideSelectorOpen = '[';
    inline constexpr char kOverrideSelectorClose = ']';
    inline constexpr char kOverrideSelectorAssign = '=';

    /// The attribute a selector asks when it names none
    inline constexpr StringView kOverrideKeyAttribute = "name";

    /// The item of a list whose attribute @p attribute equals @p value
    struct NodeOverrideSelector {
        StringView attribute = kOverrideKeyAttribute;
        StringView value;
    };

    /// One step of a path: a child element, or with a selector an item of the list that element is
    struct NodeOverrideStep {
        StringView field;
        Optional<NodeOverrideSelector> selector;
    };

    using NodeOverridePath = SmallVector<NodeOverrideStep, 4>;

    /// The selector @p text spells, as written between the brackets of a step; why, when it spells none
    std::expected<NodeOverrideSelector, String> ParseNodeOverrideSelector(StringView text);

    /// The steps of the path @p text, at least one; why, when it is no path
    std::expected<NodeOverridePath, String> ParseNodeOverridePath(StringView text);

    /// Appends @p selector as written between the brackets
    void AppendNodeOverrideSelector(String& out, const NodeOverrideSelector& selector);

    /// The text of @p steps, which parses back to them
    String WriteNodeOverridePath(Span<const NodeOverrideStep> steps);

    /// The child element @p name of @p parent; empty when it has none or several
    pugi::xml_node FindOnlyChildElement(pugi::xml_node parent, StringView name);

    /// The first element child of @p list that @p selector names; empty when there is none
    pugi::xml_node FindSelectedElement(pugi::xml_node list, const NodeOverrideSelector& selector);

    /// The element @p steps lead to from @p root (@p root itself for no steps); empty when it is not there
    pugi::xml_node ResolveNodeOverridePath(pugi::xml_node root, Span<const NodeOverrideStep> steps);

}  // namespace BECore
