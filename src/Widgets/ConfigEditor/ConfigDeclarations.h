#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>
#include <pugixml.hpp>

/**
 * @brief The declarations of a document, its `<context>` and `<formulas>`, for the editor's edits
 *
 * A declaration has no members a property path reaches, so a client reads and puts one whole, as an object of name to text: a level to its type, a formula to its
 * expression.
 */
namespace BECore::ConfigDeclarations {

    [[nodiscard]] bool IsDeclaration(const FieldDesc& field);

    /// The entries of the declaration @p field of @p object, in their order
    void ForEach(const TypedRef& object, const FieldRef& field, FunctionRef<void(StringView name, StringView text)> emit);

    /// Replaces the declaration @p field of @p object by @p value; the error says what does not read, and the field is then as it was
    [[nodiscard]] std::expected<void, String> Read(const TypedRef& object, const FieldRef& field, JsonView value);

    /**
     * @brief Whether the formulas would check against the context, as a read of the file does, once @p field of @p object is that of @p replacement
     *
     * An edit that fails this would give a file that no longer opens. It covers the formulas against the context alone; whether the document's values are still read under
     * them is for the document to say (`ReflectedConfigDocument::CheckValues`).
     */
    [[nodiscard]] std::expected<void, String> Check(const TypedRef& object, const FieldRef& field, const TypedRef& replacement);

    /// Gives the innermost `ValueLinkScope` what @p object declares. An empty context or set is not declared: a save writes nothing for it, so a read declares nothing
    [[nodiscard]] std::expected<void, String> Declare(const TypedRef& object);

    /// Replaces the declaration elements of @p node, the element of @p object, by what the object holds; the field @p replaced, when given, by what @p replacement holds in it
    void WriteInto(const TypedRef& object, pugi::xml_node node, const FieldDesc* replaced = nullptr, const TypedRef& replacement = {});

}  // namespace BECore::ConfigDeclarations
