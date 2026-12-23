#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class ConfigDocumentSession;
    class ContentFindings;
    struct ContentReferenceSources;

    /**
     * @brief A config document by property path, for a client of the control API
     *
     * A path whose first name is a factory list of the root addresses an element and then the object of it (`sinks[0].minLevel`); any other path is of the
     * root's own object. An element has two leaves the objects may lack: `type`, the name of its type, which is read only, and `enabled`. The list of a factory takes and gives up elements
     * (`InsertConfigListElement`). A declaration field (`context`, `formulas`; `ConfigDeclarations.h`) is read by `WriteConfigSnapshot` and replaced by
     * `PutConfigValue` as one object, and has no leaf. The codes are those of the by-name methods (`PropertyErrorCode`), and `not_editable` with the note of the session for a config that is edited as
     * text.
     */
    [[nodiscard]] std::expected<PropertyValue, ControlError> ReadConfigValue(ConfigDocumentSession& session, StringView path);

    /// Whether @p path names a declaration field whole, which `WriteConfigSnapshot` answers as an object
    [[nodiscard]] bool NamesConfigDeclaration(ConfigDocumentSession& session, StringView path);

    /**
     * @brief Writes the leaf at @p path as one step of the session's history, which joins no step before or after it
     *
     * The rules are those of `SetClientProperty` while authoring: a config document exists only in the Editor mode. A write of the value held already is
     * no step; a refused write changes nothing.
     */
    [[nodiscard]] std::expected<void, ControlError> WriteConfigValue(ConfigDocumentSession& session, StringView path, const PropertyValue& value);

    /**
     * @brief Replaces what @p path names in the object of the root or of an element by @p value, as one step of the session's history
     *
     * A boolean, a number or a string is a write of a leaf (`WriteConfigValue`). Any other JSON replaces a whole field of the object (`music` with an object, a
     * `Vector` field with an array) in the shape `WriteConfigSnapshot` shows it: read strictly into a new object first and then swapped in, so a refused value
     * changes nothing, and a `readonly` or `hidden` value at any depth refuses as it does in `scene_put`. A field below the first one takes a leaf only
     * (`type_mismatch`), and a list or an element as a whole is `not_editable`. Answers whether anything changed: the value held already is no step.
     */
    [[nodiscard]] std::expected<bool, ControlError> PutConfigValue(ConfigDocumentSession& session, StringView path, JsonView value);

    /**
     * @brief Puts an element into the list that @p path ends at, a factory list of the root or a list inside an object, as one step
     *
     * @p element is the new element as a file holds it, a default element without it; @p type is for a list of classes (`unknown_type` for a class it does not take), and never given with an element,
     * whose own `type` says it. The refusals are those of `InsertListElement`, and those of a put for an element given as data; an element that does not read is `invalid_params`. Both leave no trace.
     */
    [[nodiscard]] std::expected<ListEditResult, ControlError> InsertConfigListElement(ConfigDocumentSession& session, StringView path, Optional<size_t> at, StringView type,
                                                                                      Optional<JsonView> element);

    /// Takes the element at @p at out of the list that @p path ends at, as one step; the refusals are those of `RemoveListElement`, `out_of_range` for a factory list
    [[nodiscard]] std::expected<ListEditResult, ControlError> RemoveConfigListElement(ConfigDocumentSession& session, StringView path, size_t at);

    /**
     * @brief Writes the document, or what @p path names in it, as one JSON value in the shape `JsonDeserializer` reads
     *
     * The whole document (an empty path) is the root's fields as members and each factory list as an array of its elements, every one with `type`, `enabled`
     * and its fields, disabled elements too. A path to more than a leaf follows the fields of objects and the elements of lists; whatever lies deeper in a
     * map, a pair or a variant is `not_a_value` and read with the value around it. Nothing is written on an error.
     */
    [[nodiscard]] std::expected<void, ControlError> WriteConfigSnapshot(ConfigDocumentSession& session, StringView path, JsonWriter& writer);

    /**
     * @brief Adds to @p findings the broken references of the root's object and of every element of its lists, disabled ones too, each at the property
     * path of the field, and one `Unchecked` warning for what a config is not checked for
     *
     * The objects of the document are visited as they are, with the unsaved edits: nothing is read anew, because a new object of a config runs hooks.
     * `not_editable`, with the note of the session, for a config that is edited as text.
     */
    [[nodiscard]] std::expected<void, ControlError> ValidateConfigSession(ConfigDocumentSession& session, const ContentReferenceSources& references, ContentFindings& findings);

}  // namespace BECore
