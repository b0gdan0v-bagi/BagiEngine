#pragma once

#include <BECore/Reflection/FieldTypeId.h>
#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IDeserializer;
    class ISerializer;

    /**
     * @brief The value of a leaf field as a client sees it
     *
     * A read gives `bool` for a bool, `int64_t` for a signed integer, `uint64_t` for an unsigned one, `double` for a `float` or a
     * `double`, and `String` for `String`, `FixedString`, `PoolString` and for an enum (its name).
     */
    using PropertyValue = Variant<bool, int64_t, uint64_t, double, String>;

    /// A refused access: the code (the error codes of the control protocol) and a message that names the path and the reason
    struct PropertyError {
        PropertyErrorCode code = PropertyErrorCode::not_found;
        String message;
    };

    /// What a writer may still add to the `PoolString` pool, which never frees; a text that is in it already costs nothing
    struct InternBudget {
        /// The bytes of pool entries left
        size_t bytes = 0;
        /// `Take` refused a text; whoever reports the refusal clears it
        bool refused = false;

        /// Whether @p text may be interned now; a new one is counted, so intern it
        [[nodiscard]] bool Take(StringView text);
    };

    struct SetOptions {
        /**
         * @brief Whether a `PoolString` field may be written
         *
         * Writing one interns the text, and the pool never frees: a client's text must not grow it unchecked, so the default
         * refuses with `interning`. Whoever turns it on owns the limit on the text.
         */
        bool allowInterning = false;
        /// Limits what `allowInterning` lets in: a new text past it is `interning` too. None when null
        InternBudget* internBudget = nullptr;
    };

    /**
     * @brief Reads the leaf at @p path of the object @p root
     *
     * A field is named by its serialized name (`opacity` for `_opacity`), a field of a parent like an own field, a sequence element
     * by `[i]`, a map value by its key (`["text"]`, or `[3]` for an integer key), a pointer, a pair (`first`, `second`) and an
     * object by their members, an `Optional` by its value (`maybe`; an empty one is `not_found`), a `Variant` by `choice.value`
     * (the active alternative). A path ends at a leaf (a number, a text, an enum, a bool): a struct, a list or a map is
     * `not_a_value`. The `not_found` of a member name that lies in a struct further down says where, in a write and a list edit too.
     * A `hidden` field can be read. Never changes @p root, never interns.
     */
    [[nodiscard]] std::expected<PropertyValue, PropertyError> GetProperty(TypedRef root, StringView path);
    [[nodiscard]] std::expected<PropertyValue, PropertyError> GetProperty(TypedRef root, const PropertyPath& path);

    /**
     * @brief Writes the leaf at @p path; a refused write changes nothing
     *
     * Value rules: a bool field takes a `bool`; an integer field takes an `int64_t` or `uint64_t` that fits its type (`out_of_range`
     * otherwise, a `double` is `type_mismatch` even when whole); a `float` or `double` field takes any number kind but never a
     * non-finite one, and a `double` beyond the `float` range is `out_of_range`; a text field takes a `String`, and a `FixedString`
     * that would cut it refuses (`out_of_range`) and keeps its old value; a `PoolString` is `interning` unless
     * `options.allowInterning`; an enum field takes a `String` that is one of its names or an integer index below the count. The
     * `range` attribute of the innermost open field is checked on a numeric write, also for the numeric element of a container
     * field. A const root, a `readonly` field and a `hidden` field anywhere on the path refuse (`read_only`, `hidden`). It adds
     * and removes no element of a container and engages no `Optional`.
     */
    [[nodiscard]] std::expected<void, PropertyError> SetProperty(TypedRef root, StringView path, const PropertyValue& value, const SetOptions& options = {});
    [[nodiscard]] std::expected<void, PropertyError> SetProperty(TypedRef root, const PropertyPath& path, const PropertyValue& value, const SetOptions& options = {});

    /**
     * @brief Gives @p access the whole value at @p path, for a type that has an editing rule of its own and is no leaf (`UIColor`)
     *
     * The path is followed as `GetProperty` follows it, and with @p write it is refused as `SetProperty` refuses (a const root, `readonly`, `hidden`). A path that ends at anything but a value
     * of exactly @p type is `not_a_value` for a struct, a list or a map and `type_mismatch` for a leaf. @p access gets the object during the call only and changes it only with @p write; it is
     * not called for a refused access.
     */
    [[nodiscard]] std::expected<void, PropertyError> AccessValue(TypedRef root, StringView path, FieldTypeId type, bool write, FunctionRef<void(void* value)> access);
    /// `AccessValue` of a path parsed ahead: an access that reaches the value parses, formats and allocates nothing of its own
    [[nodiscard]] std::expected<void, PropertyError> AccessValue(TypedRef root, const PropertyPath& path, FieldTypeId type, bool write, FunctionRef<void(void* value)> access);

    /// The reference to a node or to a component that a path ends at
    struct PropertyReference {
        ReferenceTarget target = ReferenceTarget::Node;
        /// The class of the component; empty for a node
        StringView typeName;
    };

    /**
     * @brief The node or component reference @p path ends at, empty for a path that ends at another value. Changes and interns nothing
     *
     * The path is followed and refused as a write of it would be (a const root, `readonly`, `hidden`), so that a caller that changes something else
     * for the write, such as giving a node an id, asks first.
     */
    [[nodiscard]] std::expected<Optional<PropertyReference>, PropertyError> FindWritableReference(TypedRef root, StringView path);

    /// What an edit of a list did: the position the element went in at or came out of, and the elements the list holds after it
    struct ListEditResult {
        size_t at = 0;
        size_t size = 0;
    };

    /**
     * @brief Puts a new element into the sequence at @p path, at position @p at (the end when empty); a refused edit changes nothing
     *
     * The path ends at the list itself: a `Vector`, `SmallVector` or `FixedVector` of values or of intrusive pointers (`not_a_list` for a value, a
     * struct or a map). The element is a default one. @p type is the class of a new object in a list whose element class has a factory, and empty for
     * every other list: given or missing against the kind of the list it is `type_mismatch`, a name the factory does not know `unknown_type`. A
     * position past the end, a fixed array and a full fixed container are `out_of_range`; a const root and a `readonly` or `hidden` field on the path
     * refuse as a write does, and `read_only` also answers a list whose elements only a load can make. Never interns.
     */
    [[nodiscard]] std::expected<ListEditResult, PropertyError> InsertListElement(TypedRef root, StringView path, Optional<size_t> at = {}, StringView type = {});

    /**
     * @brief InsertListElement() of an element made of data: the current scope of @p element holds it, as a load of the list reads one element
     *
     * For a list of objects only. A list of values, a full list and data that makes no object (an `enabled` that is false in a list of a
     * factory) are `type_mismatch`. What the load reports stays in @p element, and an element it made goes in all the same, one of the base
     * class for an unknown `type` where that class can be made. Interns what @p element lets it (IDeserializer::SetPoolNameMode).
     */
    [[nodiscard]] std::expected<ListEditResult, PropertyError> InsertLoadedListElement(TypedRef root, StringView path, Optional<size_t> at, IDeserializer& element);

    /**
     * @brief Takes the element at @p at out of the sequence at @p path; the refusals are those of `InsertListElement`
     * @param removed When given, gets the element ahead of the removal, for `RestoreListElement`; for a list of objects only (`type_mismatch`)
     */
    [[nodiscard]] std::expected<ListEditResult, PropertyError> RemoveListElement(TypedRef root, StringView path, size_t at, ISerializer* removed = nullptr);

    /**
     * @brief Makes the object that `RemoveListElement` wrote again, as a load does, and puts it at @p at of the list of objects at @p path
     *
     * Data that makes no object, and a list that holds no objects, are `type_mismatch`. What the load reports stays in @p saved.
     */
    [[nodiscard]] std::expected<ListEditResult, PropertyError> RestoreListElement(TypedRef root, StringView path, size_t at, IDeserializer& saved);

}  // namespace BECore
