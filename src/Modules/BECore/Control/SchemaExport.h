#pragma once

#include <BECore/Control/FieldHelpLookup.h>
#include <BECore/Control/SchemaAnswers.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ControlRoots;
    class TypeRegistry;

    /// Which types `MakeListTypesSummary` and `MakeListTypesRows` list
    struct ListTypesFilter {
        /// Only the types derived from this one (the type itself is not listed); null for every type
        const TypeInfo* base = nullptr;
        /// With @c base: the whole subtree, not only the direct children
        bool recursive = true;
        /// Only the types a client can make by name (not abstract, registered in a factory)
        bool creatableOnly = false;
    };

    /// The optional members of a row of `MakeListTypesRows`; `name` is always there (`match` and `field` follow the query)
    struct ListTypesColumns {
        bool parent = false;
        bool purpose = false;
        bool icon = false;
        bool abstract = false;
        bool creatable = false;
        /// The number of own fields
        bool fields = false;
        /// The number of own methods
        bool methods = false;
    };

    /// The extras of `DescribeTypeBrief`
    struct DescribeTypeSections {
        bool methods = false;
        bool allEvents = false;
        bool derived = false;
        /// `help` of the fields of `allFields` that the lookup has a text for
        bool help = false;
    };

    // The reflection registry as the answer structs of `SchemaAnswers.h`. `list_types` is answered by `MakeListTypesSummary` and `MakeListTypesRows`, `describe_type` by
    // `DescribeTypeBrief`, `schema` (which `tools/schema` turns into XSD) by `MakeSchemaAnswer`.
    //
    // Pure over a registry, so a test builds its own and no control service is needed. Every list is sorted by name (fields and
    // parameters keep their declaration order), so the same registry gives the same text whatever order its types were registered in.
    // The answers are reflected structs, so the generated writer writes them (`isConst`; a root type has no `parent`).
    // Their texts and lists are on the thread's scratch arena: the caller owns a `ScratchScope` that outlives the answer (the handlers have one).
    // A hash is never written: a JSON number above 2^53 is not safe in a client. The shapes are in Reflection/CLAUDE.md, "Schema export".

    /// The value type @p desc; a member that does not apply to the kind is absent
    [[nodiscard]] IntrusivePtr<TypeSchemaDesc> MakeTypeSchemaDesc(const TypeDesc& desc);

    /// The type as the `schema` lists it: name, parent, flags, own fields and methods
    [[nodiscard]] TypeSchemaEntry MakeTypeSchemaEntry(const TypeInfo& info, const TypeRegistry& registry);

    /// The full description: the entry of @p info plus `bases` (nearest first), `derived` (direct, by name), `allFields` and `allEvents` (the chain's, each with its `owner`;
    /// the events are the members a client reaches by `root` and `path`, in the order of `TypeRegistry::AllEvents`, `[]` for a type with none). `schema` entries do not list them.
    /// With a @p help lookup every field of `fields` and `allFields` that it has a text for carries `help` (a view of the lookup's text: it must outlive the answer)
    [[deprecated("use DescribeTypeBrief")]] [[nodiscard]] TypeSchemaDescribed DescribeTypeSchema(const TypeInfo& info, const TypeRegistry& registry, const FieldHelpLookup& help = {});

    /// Every type of @p filter, one row per type, `fields` and `methods` the number of own fields and methods
    [[deprecated("use MakeListTypesRows")]] [[nodiscard]] ListTypesAnswer MakeListTypesAnswer(const TypeRegistry& registry, const ListTypesFilter& filter);

    /// `list_types` with no `base` and no `query`: one group per factory base of the registry, `count` the types of its whole subtree and `total` the types of the registry.
    /// Only `filter.creatableOnly` applies to it; a group with no type left is left out
    [[nodiscard]] ListTypesSummaryAnswer MakeListTypesSummary(const TypeRegistry& registry, const ListTypesFilter& filter);

    /// `list_types` with a `base` or a `query`: the types of @p filter (a type's name, or with a non-empty @p query where it is found), at most @p limit rows with the members of @p columns.
    /// @p query is an ASCII case-insensitive substring of the name, of the name of an own field and, with a @p help lookup, of the help text of an own field; the rows are sorted by where
    /// it was found (name, field, help) and then by name. Without a query they are sorted by name
    [[nodiscard]] ListTypesRowsAnswer MakeListTypesRows(const TypeRegistry& registry, const ListTypesFilter& filter, StringView query, size_t limit, const ListTypesColumns& columns,
                                                        const FieldHelpLookup& help = {});

    /// `describe_type`: the minimal answer of @p info plus the extras of @p sections. `help` needs @p help (a view of its text, which must outlive the answer)
    [[nodiscard]] TypeSchemaBrief DescribeTypeBrief(const TypeInfo& info, const TypeRegistry& registry, const DescribeTypeSections& sections, const FieldHelpLookup& help = {});

    /// `schema`: `version`, `types`, `events` (the dispatchable ones: `emit` is whether a client may emit it, `interns` whether it needs a root that allows interning), `factories` and `roots`; a root
    /// with no object has no `type`
    [[nodiscard]] SchemaAnswer MakeSchemaAnswer(const TypeRegistry& registry, const ControlRoots& roots);

    /// Version of the schema document; change it when a reader of the old shape would be wrong
    inline constexpr int kSchemaVersion = 1;

}  // namespace BECore
