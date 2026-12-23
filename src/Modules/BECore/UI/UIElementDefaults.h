#pragma once

#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief Takes out of @p element, a `<element type="..">` as a save writes it, what a factory-made element of its class already holds
     *
     * A whole field that equals the fresh object's goes (XmlFieldDiff: an attribute, or all child elements of a name, never a member of a nested
     * struct), as does `enabled="true"`; `type` and `name` stay. The same holds, to any depth, for the elements of `children` and the components.
     * An element of a class the factory cannot create keeps all its fields.
     */
    void DropDefaultElementFields(pugi::xml_node element);

    /// The same for a `<component type="..">` of an element
    void DropDefaultComponentFields(pugi::xml_node component);

}  // namespace BECore
