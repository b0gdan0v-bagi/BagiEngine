#pragma once

#include <BECore/Control/JsonPayload.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    // The answers of `list_types`, `describe_type` and `schema`: the registry as plain data, written by the generated `WriteJson` (`Reflection/CLAUDE.md`, "Schema export").
    // The names start with `TypeSchema` because the registry holds every reflected type of the program by its simple name. A member that does not apply is an `Optional`,
    // so it is absent from the text as the schema document has always left it out.

    /**
     * @brief A value type as `{"kind", ...}`: the members that do not apply to the kind are absent
     *
     * `object` is the class of an `object` or a `pointer`, and the name of the math type (`MathType`) of an `opaque` that is one; `members` are
     * then the names a path reaches its parts by.
     *
     * Reference counted because the type recurses (`element`, `key`, `alternatives`) and a member cannot hold its own type by value; a null pointer writes no key.
     * Every other `TypeSchema` struct holds a type through such a pointer too, which is never null in an answer the builders made.
     * The node is a heap object; its lists are on the scratch arena and its texts are views of the registry (names of the program), so it must die inside the scope of the answer (never cached).
     */
    struct TypeSchemaDesc : RefCounted {
        BE_CLASS(TypeSchemaDesc)

        BE_REFLECT_FIELD Optional<ArenaVector<IntrusivePtr<TypeSchemaDesc>>> alternatives;
        /// Set for a type that a file holds as one attribute text, never as an element (`TypeDesc::attributeText`)
        BE_REFLECT_FIELD Optional<bool> attributeText;
        BE_REFLECT_FIELD Optional<uint64_t> capacity;
        /// Set for a `node` or `component` link whose pointee is `const`
        BE_REFLECT_FIELD Optional<bool> constPointee;
        BE_REFLECT_FIELD IntrusivePtr<TypeSchemaDesc> element;
        /// The attributes a flat type writes on its owner's element (`TypeDesc::flatMembers`); absent for every other type
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> flatMembers;
        BE_REFLECT_FIELD IntrusivePtr<TypeSchemaDesc> key;
        BE_REFLECT_FIELD TextView kind;
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> members;
        BE_REFLECT_FIELD Optional<TextView> object;
        /// A `string` that names another object (`ObjectRef.h`): what it names, `node`, `component` or `asset`; `object` is then the class of a component or an asset
        BE_REFLECT_FIELD Optional<TextView> reference;
        BE_REFLECT_FIELD Optional<bool> resizable;
        /// Of a reference only: whether a load leaves it unchecked
        BE_REFLECT_FIELD Optional<bool> soft;
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> values;
    };

    /// The attributes a field sets; every member is absent when it is not set, so a field with none writes `{}`
    struct TypeSchemaAttributes {
        BE_CLASS(TypeSchemaAttributes)

        BE_REFLECT_FIELD Optional<bool> hidden;
        /// `[min, max]`
        BE_REFLECT_FIELD Optional<ArenaVector<double>> range;
        BE_REFLECT_FIELD Optional<bool> readonly;
        BE_REFLECT_FIELD Optional<bool> required;
        BE_REFLECT_FIELD Optional<double> step;
        BE_REFLECT_FIELD Optional<TextView> tooltip;
    };

    struct TypeSchemaField {
        BE_CLASS(TypeSchemaField)

        BE_REFLECT_FIELD TypeSchemaAttributes attributes;
        /// The editor's field help (`describe_type` only, and only when a lookup is set); absent for a field with none
        BE_REFLECT_FIELD Optional<TextView> help;
        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD IntrusivePtr<TypeSchemaDesc> type;
    };

    /// A field of `allFields` of `describe_type`: the field with the type that declares it
    struct TypeSchemaOwnedField : TypeSchemaField {
        BE_CLASS(TypeSchemaOwnedField)

        BE_REFLECT_FIELD TextView owner;
    };

    struct TypeSchemaParam {
        BE_CLASS(TypeSchemaParam)

        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD IntrusivePtr<TypeSchemaDesc> type;
    };

    /// `isConst`, not `const`: `const` is a keyword and cannot name a member
    struct TypeSchemaMethod {
        BE_CLASS(TypeSchemaMethod)

        BE_REFLECT_FIELD bool callable = false;
        BE_REFLECT_FIELD bool isConst = false;
        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD ArenaVector<TypeSchemaParam> params;
        BE_REFLECT_FIELD IntrusivePtr<TypeSchemaDesc> result;
    };

    /// The members a described type and the `schema` entry of a type share; `parent` is absent for a type with none
    struct TypeSchemaHead {
        BE_CLASS(TypeSchemaHead)

        BE_REFLECT_FIELD bool abstract = false;
        BE_REFLECT_FIELD bool creatable = false;
        BE_REFLECT_FIELD TextView icon;
        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD Optional<TextView> parent;
        BE_REFLECT_FIELD TextView purpose;
    };

    /// A row of `MakeListTypesAnswer`: `fields` and `methods` are the numbers of the type's own
    struct [[deprecated("use TypeSchemaRow")]] TypeSchemaListed : TypeSchemaHead {
        BE_CLASS(TypeSchemaListed)

        BE_REFLECT_FIELD uint64_t fields = 0;
        BE_REFLECT_FIELD uint64_t methods = 0;
    };

    /// A type as `schema` lists it: its own fields and methods, in declaration order
    struct TypeSchemaEntry : TypeSchemaHead {
        BE_CLASS(TypeSchemaEntry)

        BE_REFLECT_FIELD Optional<TextView> factoryBase;
        BE_REFLECT_FIELD ArenaVector<TypeSchemaField> fields;
        BE_REFLECT_FIELD ArenaVector<TypeSchemaMethod> methods;
    };

    /**
     * @brief An event member of a type (`BE_EVENT_FIELD`) a client can subscribe to by `root` and `path`, with the type that declares it
     *
     * `emit` is whether `emit_event` accepts it (the payload opted in and a client can make one), `interns` whether reading the payload's fields
     * needs a root that allows interning. `payload` is absent, and `interns` false, when the payload type is not registered.
     */
    struct TypeSchemaObjectEvent {
        BE_CLASS(TypeSchemaObjectEvent)

        BE_REFLECT_FIELD bool emit = false;
        BE_REFLECT_FIELD bool interns = false;
        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD TextView owner;
        BE_REFLECT_FIELD Optional<TextView> payload;
    };

    /// The full description of `DescribeTypeSchema`: the entry plus the chain's event members and fields, the bases (nearest first) and the direct derived types
    struct [[deprecated("use TypeSchemaBrief")]] TypeSchemaDescribed : TypeSchemaEntry {
        BE_CLASS(TypeSchemaDescribed)

        BE_REFLECT_FIELD ArenaVector<TypeSchemaObjectEvent> allEvents;
        BE_REFLECT_FIELD ArenaVector<TypeSchemaOwnedField> allFields;
        BE_REFLECT_FIELD ArenaVector<TextView> bases;
        BE_REFLECT_FIELD ArenaVector<TextView> derived;
    };

    /// A factory base with its derived types; `elementName` is absent for a base no reflected field holds
    struct TypeSchemaFactory {
        BE_CLASS(TypeSchemaFactory)

        BE_REFLECT_FIELD TextView base;
        BE_REFLECT_FIELD ArenaVector<TextView> derived;
        BE_REFLECT_FIELD Optional<TextView> elementName;
    };

    /// An event the control API can subscribe to by name: `emit` is whether `emit_event` accepts it, `interns` whether reading its fields needs a root that allows interning
    struct TypeSchemaEvent {
        BE_CLASS(TypeSchemaEvent)

        BE_REFLECT_FIELD bool emit = false;
        BE_REFLECT_FIELD bool interns = false;
        BE_REFLECT_FIELD TextView name;
    };

    /// A root of the control service; `type` is the type of the object it resolves to now, absent when it resolves to none
    struct TypeSchemaRoot {
        BE_CLASS(TypeSchemaRoot)

        BE_REFLECT_FIELD ArenaString name;  // a copy: the builder's list of names is a local of its own
        BE_REFLECT_FIELD Optional<TextView> type;
    };

    /// A row of the rows tier of `list_types`: the name, and only the members that were asked for (`fields` of the call, or the `query`'s `match` and `field`)
    struct TypeSchemaRow {
        BE_CLASS(TypeSchemaRow)

        BE_REFLECT_FIELD Optional<bool> abstract;
        BE_REFLECT_FIELD Optional<bool> creatable;
        /// The field a `query` was found by, for a match of `field` or `help`
        BE_REFLECT_FIELD Optional<TextView> field;
        /// The number of the type's own fields
        BE_REFLECT_FIELD Optional<uint64_t> fields;
        BE_REFLECT_FIELD Optional<TextView> icon;
        /// Where a `query` was found: `name`, `field` or `help`
        BE_REFLECT_FIELD Optional<TextView> match;
        /// The number of the type's own methods
        BE_REFLECT_FIELD Optional<uint64_t> methods;
        BE_REFLECT_FIELD TextView name;
        BE_REFLECT_FIELD Optional<TextView> parent;
        BE_REFLECT_FIELD Optional<TextView> purpose;
    };

    /// A factory base of the summary tier of `list_types`: `count` is what `list_types {base}` lists
    struct ListTypesGroup {
        BE_CLASS(ListTypesGroup)

        BE_REFLECT_FIELD TextView base;
        BE_REFLECT_FIELD uint64_t count = 0;
    };

    /// `list_types` with no `base` and no `query`: the groups, not a list of types; `hint` says how to read on
    struct ListTypesSummaryAnswer {
        BE_CLASS(ListTypesSummaryAnswer)

        BE_REFLECT_FIELD ArenaVector<ListTypesGroup> groups;
        BE_REFLECT_FIELD TextView hint;
        BE_REFLECT_FIELD uint64_t total = 0;
    };

    /// `list_types` with a `base` or a `query`: `total` is the number that match, `truncated` is set when `types` holds fewer, and `hint` then says how to narrow
    struct ListTypesRowsAnswer {
        BE_CLASS(ListTypesRowsAnswer)

        BE_REFLECT_FIELD Optional<TextView> hint;
        BE_REFLECT_FIELD uint64_t total = 0;
        BE_REFLECT_FIELD Optional<bool> truncated;
        BE_REFLECT_FIELD ArenaVector<TypeSchemaRow> types;
    };

    /**
     * @brief The minimal `describe_type`: the head, the bases, every field of the chain and the number of derived types
     *
     * The members the schema entry and `describe_type` carry besides these are extras of the call, each absent unless asked for. A field of `allFields`
     * says by its `owner` whether it is the type's own.
     */
    struct TypeSchemaBrief : TypeSchemaHead {
        BE_CLASS(TypeSchemaBrief)

        BE_REFLECT_FIELD Optional<ArenaVector<TypeSchemaObjectEvent>> allEvents;
        BE_REFLECT_FIELD ArenaVector<TypeSchemaOwnedField> allFields;
        BE_REFLECT_FIELD ArenaVector<TextView> bases;
        /// The direct derived types by name, an extra; `derivedCount` is always there
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> derived;
        BE_REFLECT_FIELD uint64_t derivedCount = 0;
        /// An extra: the entry of a new object as `scene_put` takes it (MakeSceneEntryExample()); absent for a type that has none
        BE_REFLECT_FIELD Optional<JsonPayload> example;
        BE_REFLECT_FIELD Optional<TextView> factoryBase;
        /// The type's own methods
        BE_REFLECT_FIELD Optional<ArenaVector<TypeSchemaMethod>> methods;
    };

    /// The answer of `MakeListTypesAnswer`
    struct [[deprecated("use ListTypesRowsAnswer")]] ListTypesAnswer {
        BE_CLASS(ListTypesAnswer)

        BE_REFLECT_FIELD ArenaVector<TypeSchemaListed> types;
    };

    /// `schema`: `events` are the dispatchable events by name (`subscribe_event`, `emit_event`)
    struct SchemaAnswer {
        BE_CLASS(SchemaAnswer)

        BE_REFLECT_FIELD ArenaVector<TypeSchemaEvent> events;
        BE_REFLECT_FIELD ArenaVector<TypeSchemaFactory> factories;
        BE_REFLECT_FIELD ArenaVector<TypeSchemaRoot> roots;
        BE_REFLECT_FIELD ArenaVector<TypeSchemaEntry> types;
        BE_REFLECT_FIELD int32_t version = 0;
    };

}  // namespace BECore
