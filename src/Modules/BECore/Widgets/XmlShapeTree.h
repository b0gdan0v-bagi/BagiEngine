#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Widgets/XmlShape.h>
#include <cstdint>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief What a file holds of one element of its shape: the values of the attributes it names and its lists, in the file's order
     *
     * Pure data, no I/O: the model that `XmlShapeDocument` edits and a check reads. An attribute is **canonical text** (a number as its digits, so
     * `05` and `5` are one value), `nullopt` when the file does not set it. Both vectors are sized by the shape, in its order.
     */
    struct XmlShapeElement {
        const XmlShape* shape = nullptr;
        Vector<Optional<String>> attributes;
        Vector<Vector<XmlShapeElement>> lists;

        /// The value of the attribute called @p name; null when it is unset or the shape has none of that name
        [[nodiscard]] const String* FindAttribute(StringView name) const;

        /// The elements of the list called @p name; null when the shape has none of that name
        [[nodiscard]] const Vector<XmlShapeElement>* FindList(StringView name) const;
    };

    /// The root element of a file, which a check reads
    using XmlShapeTree = XmlShapeElement;

    /// The place of the member @p name of the element at @p place, as a message names it; @p place is empty for the root
    [[nodiscard]] String Join(StringView place, StringView name);

    /// An element of @p shape with no attribute set and every list empty
    [[nodiscard]] XmlShapeElement MakeShapeElement(const XmlShape& shape);

    /**
     * @brief Reads what @p root, the document element of a file, holds of @p shape
     *
     * An element or an attribute the shape does not name is not read. A list is the children of its element name, in the file's order, inside the
     * first wrapper when the list has one (a wrapper that is missing is an empty list). A required attribute that is missing and a value out of its
     * range are no refusal here (the check reports them); a number that does not parse as its kind is, because the element could not be paired with
     * the file.
     *
     * @return The reason, with the place (`families[1].faces[0]`), for a number attribute that does not parse
     */
    [[nodiscard]] std::expected<XmlShapeElement, String> ReadShapeTree(pugi::xml_node root, const XmlShape& shape);

    /**
     * @brief Appends to @p parent an element called @p name made of @p element: its attributes in the shape's order, then each list in the shape's order
     * with its wrapper, which an empty list leaves out
     */
    void AppendShapeElement(pugi::xml_node parent, StringView name, const XmlShapeElement& element);

    /// The normal form of @p root: compact XML text of an element called @p rootElement, so that equal data is equal text
    [[nodiscard]] String WriteShapeForm(const XmlShapeElement& root, StringView rootElement);

    /// The tree of a normal form that WriteShapeForm() wrote; the reason when @p form is no such text
    [[nodiscard]] std::expected<XmlShapeElement, String> ParseShapeForm(StringView form, const XmlShape& shape);

    CORE_ENUM(XmlShapeTargetKind, uint8_t, Attribute, List, Element)

    /**
     * @brief What a property path names in a tree: @p E is `XmlShapeElement` for a write and `const XmlShapeElement` for a read
     *
     * `Attribute`: @ref element holds it, @ref member is its index in the shape. `List`: @ref element holds it, @ref member is the list's index.
     * `Element`: @ref element is the element, @ref parent the element that holds its list (null for the root), @ref member that list's index in the
     * parent's shape and @ref index the position in it.
     */
    template <typename E>
    struct XmlShapeTargetOf {
        XmlShapeTargetKind kind = XmlShapeTargetKind::Element;
        E* element = nullptr;
        E* parent = nullptr;
        size_t member = 0;
        size_t index = 0;
    };

    using XmlShapeTarget = XmlShapeTargetOf<XmlShapeElement>;
    using XmlShapeConstTarget = XmlShapeTargetOf<const XmlShapeElement>;

    /**
     * @brief Follows @p path (names and `[i]`, `ParsePropertyPath`) from @p root: an attribute, a list, or an element (`families[0]`); an empty path is the root
     *
     * A wrapper element is no step. Refusals: `invalid_path` (the text, a key `["x"]`, an index where no list is), `not_found` (a name the shape
     * lacks, an index past the end, a step below an attribute), the message naming the path and where it stopped. A path that ends at a list or
     * an element is a valid target; whether a verb takes it (`not_a_value`) is the caller's.
     */
    [[nodiscard]] std::expected<XmlShapeTarget, PropertyError> ResolveShapePath(XmlShapeElement& root, StringView path);
    [[nodiscard]] std::expected<XmlShapeConstTarget, PropertyError> ResolveShapePath(const XmlShapeElement& root, StringView path);

    /// The value of the attribute @p attribute of @p element as a client sees it (text, `int64_t` or `uint64_t`); `nullopt` when unset
    [[nodiscard]] Optional<PropertyValue> GetShapeAttribute(const XmlShapeElement& element, size_t attribute);

    /**
     * @brief Sets the attribute @p attribute of @p element; a refused write changes nothing
     *
     * `read_only` for a read only attribute; `type_mismatch` for a value of another kind (a `Text` takes a `String`, a number a whole number: a
     * `double` is refused even when whole); `out_of_range` for a number outside the range or the kind, and for a text over the limit or with a NUL.
     * @p place names the element in the message.
     */
    [[nodiscard]] std::expected<void, PropertyError> SetShapeAttribute(XmlShapeElement& element, size_t attribute, const PropertyValue& value, StringView place);

    /**
     * @brief Reads the JSON @p json as the value of @p attribute (a text, or a whole number of the attribute's kind)
     *
     * Only the kind is checked here (`type_mismatch`, a number that does not fit): the range, the limits and `readOnly` are SetShapeAttribute()'s,
     * which takes the result. @p place is where the owner element lies.
     */
    [[nodiscard]] std::expected<PropertyValue, PropertyError> ReadShapeAttributeJson(const XmlShapeAttribute& attribute, JsonView json, StringView place);

    /// The element as JSON: `{"<attribute>": value, ..., "<list>": [ {...} ]}`, attributes then lists in the shape's order; an unset attribute is left out, an empty list is `[]`
    void WriteShapeJson(const XmlShapeElement& element, JsonWriter& writer);

    /// A list of elements as a JSON array
    void WriteShapeListJson(const Vector<XmlShapeElement>& elements, JsonWriter& writer);

    /**
     * @brief Reads the JSON object @p value as an element of @p shape, strict and all or nothing
     *
     * An unknown key (`not_found`), a value of the wrong JSON kind (`type_mismatch`), a number outside its range or its kind, a text over the limit
     * and a list over `kMaxListElements` (`out_of_range`), a required attribute left out (`not_found`): refused with the place, @p place being
     * where @p value lies (`families[1]`, empty for the root). A key left out is an unset attribute or an empty list. A read only attribute is read
     * like any other: whether it may differ from the held one is the document's to check.
     */
    [[nodiscard]] std::expected<XmlShapeElement, PropertyError> ReadShapeJson(JsonView value, const XmlShape& shape, StringView place);

    /// Reads the JSON array @p value as elements of @p shape with the rules of ReadShapeJson(); @p place is where the list lies
    [[nodiscard]] std::expected<Vector<XmlShapeElement>, PropertyError> ReadShapeListJson(JsonView value, const XmlShape& shape, StringView place);

}  // namespace BECore
