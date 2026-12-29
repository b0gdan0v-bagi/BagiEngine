#pragma once

#include <BECore/Types/Types.h>
#include <cstddef>
#include <pugixml.hpp>

namespace BECore {

    /// The @p index-th (from 0) child of @p list named @p element, a null-terminated name; null when there are not that many
    [[nodiscard]] inline pugi::xml_node NthElement(pugi::xml_node list, StringView element, size_t index) {
        for (pugi::xml_node child = list.child(element.data()); child; child = child.next_sibling(element.data())) {
            if (index-- == 0) {
                return child;
            }
        }
        return {};
    }

    /// Whether the attribute @p name has the same text in both; one that is left out reads as an empty one
    [[nodiscard]] inline bool SameAttribute(pugi::xml_node left, pugi::xml_node right, const char* name) {
        return StringView{left.attribute(name).value()} == right.attribute(name).value();
    }

    /// The first child of @p node that is an element, past comments and text; null when there is none
    [[nodiscard]] inline pugi::xml_node FirstElementChild(pugi::xml_node node) {
        return node.find_child([](pugi::xml_node child) { return child.type() == pugi::node_element; });
    }

}  // namespace BECore
