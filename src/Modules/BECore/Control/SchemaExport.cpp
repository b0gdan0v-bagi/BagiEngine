#include "SchemaExport.h"

#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/JsonPayload.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/Reflection/MathTypes.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        /// The texts of a schema answer are the registry's own (names of the program, literals), which outlive the answer
        TextView ToText(StringView view) {
            return TextView(view);
        }

        TypeSchemaAttributes MakeAttributes(const FieldAttributes& attributes) {
            TypeSchemaAttributes result;
            if (attributes.hasRange) {
                result.range = ArenaVector<double>{attributes.rangeMin, attributes.rangeMax};
            }
            if (attributes.step != 0.0) {
                result.step = attributes.step;
            }
            if (!attributes.tooltip.empty()) {
                result.tooltip = ToText(attributes.tooltip);
            }
            if (attributes.readOnly) {
                result.readonly = true;
            }
            if (attributes.hidden) {
                result.hidden = true;
            }
            if (attributes.required) {
                result.required = true;
            }
            return result;
        }

        /// The name a reference's target has in a schema; `None` is no reference and has none
        TextView ReferenceTargetName(ReferenceTarget target) {
            switch (target) {
                case ReferenceTarget::Node:
                    return TextView("node");
                case ReferenceTarget::Component:
                    return TextView("component");
                case ReferenceTarget::Asset:
                    return TextView("asset");
                case ReferenceTarget::None:
                    break;
            }
            return TextView();
        }

        /// A type the reflection could not read is `unknown`, the descriptor a default `TypeDesc` is
        IntrusivePtr<TypeSchemaDesc> MakeTypeOrUnknown(const TypeDesc* desc) {
            return MakeTypeSchemaDesc(desc != nullptr ? *desc : TypeDesc{});
        }

        TypeSchemaField MakeField(const FieldDesc& field) {
            TypeSchemaField result;
            result.name = ToText(field.name);
            result.type = MakeTypeOrUnknown(field.type);
            result.attributes = MakeAttributes(field.attributes);
            return result;
        }

        TypeSchemaMethod MakeMethod(const MethodDesc& method) {
            TypeSchemaMethod result;
            result.name = ToText(method.name);
            result.isConst = method.isConst;
            result.callable = method.callable;
            result.params.reserve(method.params.size());
            for (const ParamDesc& param : method.params) {
                TypeSchemaParam& entry = result.params.emplace_back();
                entry.name = ToText(param.name);
                entry.type = MakeTypeOrUnknown(param.type);
            }
            result.result = MakeTypeOrUnknown(method.result);
            return result;
        }

        bool IsCreatable(const TypeInfo& info) {
            return info.create != nullptr;
        }

        /// The members the type entry and the `list_types` row share
        void FillHead(TypeSchemaHead& head, const TypeInfo& info, const TypeRegistry& registry) {
            head.name = ToText(info.Name());
            const TypeInfo* parent = registry.Parent(info);
            if (parent != nullptr) {
                head.parent = ToText(parent->Name());
            }
            head.abstract = info.isAbstract;
            head.creatable = IsCreatable(info);
            head.purpose = ToText(PurposeName(info.meta.purpose));
            head.icon = ToText(info.meta.icon);
        }

        template <typename TInfoList>
        ArenaVector<const TypeInfo*> SortedByName(const TInfoList& infos) {
            ArenaVector<const TypeInfo*> sorted(infos.begin(), infos.end());
            eastl::sort(sorted.begin(), sorted.end(), [](const TypeInfo* a, const TypeInfo* b) { return a->Name() < b->Name(); });
            return sorted;
        }

        template <typename TInfoList>
        ArenaVector<TextView> NamesOf(const TInfoList& infos) {
            ArenaVector<TextView> names;
            names.reserve(infos.size());
            for (const TypeInfo* info : infos) {
                names.push_back(ToText(info->Name()));
            }
            return names;
        }

        /// The types the registry holds that have an event channel, by name; the list is counted first so the arena holds one block
        ArenaVector<TypeSchemaEvent> MakeEvents(const ArenaVector<const TypeInfo*>& sorted, const TypeRegistry& registry) {
            const auto isEvent = [](const TypeInfo* info) { return info->events != nullptr; };
            ArenaVector<TypeSchemaEvent> events;
            events.reserve(static_cast<size_t>(eastl::count_if(sorted.begin(), sorted.end(), isEvent)));
            for (const TypeInfo* info : sorted) {
                if (!isEvent(info)) {
                    continue;
                }
                TypeSchemaEvent& entry = events.emplace_back();
                entry.name = ToText(info->Name());
                entry.emit = info->events->clientEmit && info->events->emitFrom != nullptr;
                entry.interns = TypeInterns(*info, registry);
            }
            return events;
        }

        ArenaVector<TypeSchemaFactory> MakeFactories(const TypeRegistry& registry) {
            ArenaVector<TypeSchemaFactory> factories;
            factories.reserve(registry.FactoryBases().size());
            for (const TypeInfo* base : registry.FactoryBases()) {
                const auto isMember = [&base](const TypeInfo* info) { return info->factoryBase == base->Hash(); };
                // Counted first: a doubling vector leaves every old block in the arena until the scope of the answer ends
                ArenaVector<const TypeInfo*> members;
                members.reserve(static_cast<size_t>(eastl::count_if(registry.All().begin(), registry.All().end(), isMember)));
                for (const TypeInfo* info : registry.All()) {
                    if (isMember(info)) {
                        members.push_back(info);
                    }
                }
                TypeSchemaFactory& entry = factories.emplace_back();
                entry.base = ToText(base->Name());
                const StringView elementName = registry.FactoryElementName(*base);
                if (!elementName.empty()) {
                    entry.elementName = ToText(elementName);
                }
                entry.derived = NamesOf(SortedByName(members));
            }
            return factories;
        }

        ArenaVector<TypeSchemaRoot> MakeRoots(const ControlRoots& roots) {
            const Vector<String> names = roots.Names();
            ArenaVector<TypeSchemaRoot> result;
            result.reserve(names.size());
            for (const String& name : names) {
                TypeSchemaRoot& entry = result.emplace_back();
                entry.name = ToArenaString(name);
                const TypedRef object = roots.Resolve(name);
                if (object) {
                    entry.type = ToText(object.type->Name());
                }
            }
            return result;
        }

        void FillFactoryBase(Optional<TextView>& target, const TypeInfo& info, const TypeRegistry& registry) {
            if (info.factoryBase != 0) {
                const TypeInfo* base = registry.Find(info.factoryBase);
                if (base != nullptr) {
                    target = ToText(base->Name());
                }
            }
        }

        void FillEntry(TypeSchemaEntry& entry, const TypeInfo& info, const TypeRegistry& registry) {
            FillHead(entry, info, registry);
            FillFactoryBase(entry.factoryBase, info, registry);
            entry.fields.reserve(info.fields.size());
            for (const FieldDesc& field : info.fields) {
                entry.fields.push_back(MakeField(field));
            }
            entry.methods.reserve(info.methods.size());
            for (const MethodDesc& method : info.methods) {
                entry.methods.push_back(MakeMethod(method));
            }
        }

        /// The help of a field of @p info, asked with the described class for the fields of its parents too: the lookup walks up from it, so a class's own entry wins as in the editor
        void AddHelp(TypeSchemaField& field, const TypeInfo& info, const FieldHelpLookup& help) {
            if (!help) {
                return;
            }
            if (const StringView text = help(info.Name(), field.name.View()); !text.empty()) {
                field.help = TextView(text);
            }
        }

        ArenaVector<TypeSchemaObjectEvent> MakeAllEvents(const TypeInfo& info, const TypeRegistry& registry) {
            const Vector<EventFieldRef> allEvents = registry.AllEvents(info);
            ArenaVector<TypeSchemaObjectEvent> events;
            events.reserve(allEvents.size());
            for (const EventFieldRef& ref : allEvents) {
                TypeSchemaObjectEvent& entry = events.emplace_back();
                entry.name = ToText(ref.event->name);
                entry.owner = ToText(ref.owner->Name());
                entry.emit = ref.event->clientEmit && ref.event->emitFrom != nullptr;
                if (const TypeInfo* payload = registry.Find(ref.event->payload); payload != nullptr) {
                    entry.payload = ToText(payload->Name());
                    entry.interns = TypeInterns(*payload, registry);
                }
            }
            return events;
        }

        /// The fields of the chain, each with its owner; @p help adds the help texts it has
        ArenaVector<TypeSchemaOwnedField> MakeAllFields(const TypeInfo& info, const TypeRegistry& registry, const FieldHelpLookup& help) {
            const Vector<FieldRef> allFields = registry.AllFields(info);
            ArenaVector<TypeSchemaOwnedField> fields;
            fields.reserve(allFields.size());
            for (const FieldRef& ref : allFields) {
                TypeSchemaOwnedField& entry = fields.emplace_back();
                static_cast<TypeSchemaField&>(entry) = MakeField(*ref.field);
                AddHelp(entry, info, help);
                entry.owner = ToText(ref.owner->Name());
            }
            return fields;
        }

        ArenaVector<TypeSchemaMethod> MakeOwnMethods(const TypeInfo& info) {
            ArenaVector<TypeSchemaMethod> methods;
            methods.reserve(info.methods.size());
            for (const MethodDesc& method : info.methods) {
                methods.push_back(MakeMethod(method));
            }
            return methods;
        }

        ArenaVector<TextView> MakeBases(const TypeInfo& info, const TypeRegistry& registry) {
            const Vector<const TypeInfo*> bases = registry.Bases(info);
            ArenaVector<TextView> names;
            names.reserve(bases.size());
            for (const TypeInfo* base : bases) {
                names.push_back(ToText(base->Name()));
            }
            return names;
        }

        /// Where a `list_types` query was found in a type, in the order of preference: the order of the rows
        CORE_ENUM(QueryMatch, uint8_t, Name, Field, Help)

        struct QueryHit {
            const TypeInfo* info = nullptr;
            QueryMatch match = QueryMatch::Name;
            /// The own field that matched, for `Field` and `Help`
            const FieldDesc* field = nullptr;
        };

        Optional<QueryHit> FindQuery(const TypeInfo& info, StringView query, const FieldHelpLookup& help) {
            if (AsciiText::ContainsIgnoreCase(info.Name(), query)) {
                return QueryHit{&info, QueryMatch::Name, nullptr};
            }
            for (const FieldDesc& field : info.fields) {
                if (AsciiText::ContainsIgnoreCase(field.name, query)) {
                    return QueryHit{&info, QueryMatch::Field, &field};
                }
            }
            if (help) {
                for (const FieldDesc& field : info.fields) {
                    if (AsciiText::ContainsIgnoreCase(help(info.Name(), field.name), query)) {
                        return QueryHit{&info, QueryMatch::Help, &field};
                    }
                }
            }
            return std::nullopt;
        }

        TextView MatchName(QueryMatch match) {
            switch (match) {
                case QueryMatch::Name:
                    return TextView("name");
                case QueryMatch::Field:
                    return TextView("field");
                case QueryMatch::Help:
                    return TextView("help");
            }
            return TextView("name");
        }

        void FillRow(TypeSchemaRow& row, const TypeInfo& info, const TypeRegistry& registry, const ListTypesColumns& columns) {
            row.name = ToText(info.Name());
            if (columns.parent) {
                if (const TypeInfo* parent = registry.Parent(info); parent != nullptr) {
                    row.parent = ToText(parent->Name());
                }
            }
            if (columns.purpose) {
                row.purpose = ToText(PurposeName(info.meta.purpose));
            }
            if (columns.icon) {
                row.icon = ToText(info.meta.icon);
            }
            if (columns.abstract) {
                row.abstract = info.isAbstract;
            }
            if (columns.creatable) {
                row.creatable = IsCreatable(info);
            }
            if (columns.fields) {
                row.fields = static_cast<uint64_t>(info.fields.size());
            }
            if (columns.methods) {
                row.methods = static_cast<uint64_t>(info.methods.size());
            }
        }

        constexpr StringView kSummaryHint = "Read on with list_types(base=<group>) for the types of a group, or list_types(query=<text>) for the types whose name, field or help holds the text";
        constexpr StringView kTruncatedHint = "More types match than rows are shown: narrow it with query, a more derived base, or raise limit (at most 200)";
        constexpr StringView kEmptyHint = "No type matches: try another query or base; list_types with no argument lists the groups";

    }  // namespace

    IntrusivePtr<TypeSchemaDesc> MakeTypeSchemaDesc(const TypeDesc& desc) {
        IntrusivePtr<TypeSchemaDesc> result = New<TypeSchemaDesc>();
        result->kind = ToText(TypeKindName(desc.kind));
        if (desc.kind == TypeKind::Opaque && desc.opaqueHash == DescribeType<JsonPayload>().opaqueHash) {
            result->kind = TextView("any");  // a foreign JSON value: no kind of its own in TypeKind, which the layout hash and the `Values/` switches would all have to learn
        }
        switch (desc.kind) {
            case TypeKind::String:
                if (desc.referenceTarget != ReferenceTarget::None) {
                    result->reference = ReferenceTargetName(desc.referenceTarget);
                    result->soft = desc.softReference;
                    if (!desc.ObjectName().empty()) {
                        result->object = ToText(desc.ObjectName());
                    }
                }
                break;
            case TypeKind::Object:
            case TypeKind::Pointer:
            case TypeKind::Component:
                if (!desc.ObjectName().empty()) {
                    result->object = ToText(desc.ObjectName());
                }
                break;
            case TypeKind::Enum: {
                ArenaVector<TextView> values;
                values.reserve(desc.names.size());
                for (const StringView name : desc.names) {
                    values.push_back(ToText(name));
                }
                result->values = std::move(values);
                break;
            }
            case TypeKind::Opaque:
                if (const Optional<StringView> math = SchemaMathNameOf(desc)) {
                    result->object = ToText(*math);
                }
                if (const Optional<MathType> math = MathTypeOf(desc)) {
                    const Span<const StringView> names = MathMemberNames(*math);
                    ArenaVector<TextView> members;
                    members.reserve(names.size());
                    for (const StringView name : names) {
                        members.push_back(ToText(name));
                    }
                    result->members = std::move(members);
                }
                break;
            case TypeKind::List:
            case TypeKind::Map:
                result->resizable = desc.resizable;
                break;
            case TypeKind::Variant: {
                ArenaVector<IntrusivePtr<TypeSchemaDesc>> alternatives;
                alternatives.reserve(desc.alternatives.size());
                for (const TypeDesc* alternative : desc.alternatives) {
                    alternatives.push_back(MakeTypeSchemaDesc(*alternative));
                }
                result->alternatives = std::move(alternatives);
                break;
            }
            default:
                break;
        }
        if (desc.nodeId) {
            result->object = TextView("NodeId");  // a `uint64` that a script holds as a node
        }
        if (desc.constPointee) {
            result->constPointee = true;
        }
        if (desc.attributeText) {
            result->attributeText = true;
        }
        if (!desc.flatMembers.empty()) {
            ArenaVector<TextView> names;
            names.reserve(desc.flatMembers.size());
            for (const StringView name : desc.flatMembers) {
                names.push_back(ToText(name));
            }
            result->flatMembers = std::move(names);
        }
        if (desc.element != nullptr) {
            result->element = MakeTypeSchemaDesc(*desc.element);
        }
        if (desc.key != nullptr) {
            result->key = MakeTypeSchemaDesc(*desc.key);
        }
        if (desc.capacity != 0) {
            result->capacity = static_cast<uint64_t>(desc.capacity);
        }
        return result;
    }

    TypeSchemaEntry MakeTypeSchemaEntry(const TypeInfo& info, const TypeRegistry& registry) {
        TypeSchemaEntry entry;
        FillEntry(entry, info, registry);
        return entry;
    }

    TypeSchemaDescribed DescribeTypeSchema(const TypeInfo& info, const TypeRegistry& registry, const FieldHelpLookup& help) {
        TypeSchemaDescribed described;
        FillEntry(described, info, registry);
        for (TypeSchemaField& field : described.fields) {
            AddHelp(field, info, help);
        }
        described.bases = MakeBases(info, registry);
        described.derived = NamesOf(registry.Derived(info, false));
        described.allEvents = MakeAllEvents(info, registry);
        described.allFields = MakeAllFields(info, registry, help);
        return described;
    }

    TypeSchemaBrief DescribeTypeBrief(const TypeInfo& info, const TypeRegistry& registry, const DescribeTypeSections& sections, const FieldHelpLookup& help) {
        TypeSchemaBrief brief;
        FillHead(brief, info, registry);
        FillFactoryBase(brief.factoryBase, info, registry);
        brief.bases = MakeBases(info, registry);
        const FieldHelpLookup noHelp{};
        brief.allFields = MakeAllFields(info, registry, sections.help ? help : noHelp);
        const Vector<const TypeInfo*>& derived = registry.Derived(info, false);
        brief.derivedCount = static_cast<uint64_t>(derived.size());
        if (sections.derived) {
            brief.derived = NamesOf(derived);
        }
        if (sections.methods) {
            brief.methods = MakeOwnMethods(info);
        }
        if (sections.allEvents) {
            brief.allEvents = MakeAllEvents(info, registry);
        }
        return brief;
    }

    ListTypesAnswer MakeListTypesAnswer(const TypeRegistry& registry, const ListTypesFilter& filter) {
        const Vector<const TypeInfo*>& source = filter.base != nullptr ? registry.Derived(*filter.base, filter.recursive) : registry.All();

        ListTypesAnswer answer;
        const ArenaVector<const TypeInfo*> sorted = SortedByName(source);
        answer.types.reserve(sorted.size());
        for (const TypeInfo* info : sorted) {
            if (filter.creatableOnly && !IsCreatable(*info)) {
                continue;
            }
            TypeSchemaListed& row = answer.types.emplace_back();
            FillHead(row, *info, registry);
            row.fields = static_cast<uint64_t>(info->fields.size());
            row.methods = static_cast<uint64_t>(info->methods.size());
        }
        return answer;
    }

    ListTypesSummaryAnswer MakeListTypesSummary(const TypeRegistry& registry, const ListTypesFilter& filter) {
        const auto countOf = [&filter](const Vector<const TypeInfo*>& infos) {
            uint64_t count = 0;
            for (const TypeInfo* info : infos) {
                count += (!filter.creatableOnly || IsCreatable(*info)) ? 1 : 0;
            }
            return count;
        };
        ListTypesSummaryAnswer answer;
        answer.total = countOf(registry.All());
        answer.hint = TextView(kSummaryHint);
        answer.groups.reserve(registry.FactoryBases().size());
        for (const TypeInfo* base : registry.FactoryBases()) {
            const uint64_t count = countOf(registry.Derived(*base, true));
            if (count == 0) {
                continue;
            }
            ListTypesGroup& group = answer.groups.emplace_back();
            group.base = ToText(base->Name());
            group.count = count;
        }
        return answer;
    }

    ListTypesRowsAnswer MakeListTypesRows(const TypeRegistry& registry, const ListTypesFilter& filter, StringView query, size_t limit, const ListTypesColumns& columns, const FieldHelpLookup& help) {
        const Vector<const TypeInfo*>& source = filter.base != nullptr ? registry.Derived(*filter.base, filter.recursive) : registry.All();
        ArenaVector<QueryHit> hits;
        hits.reserve(source.size());
        for (const TypeInfo* info : source) {
            if (filter.creatableOnly && !IsCreatable(*info)) {
                continue;
            }
            if (query.empty()) {
                hits.push_back(QueryHit{info, QueryMatch::Name, nullptr});
            } else if (const Optional<QueryHit> hit = FindQuery(*info, query, help)) {
                hits.push_back(*hit);
            }
        }
        // Names are unique, so the order is total and no stable sort is needed
        eastl::sort(hits.begin(), hits.end(), [](const QueryHit& a, const QueryHit& b) { return a.match != b.match ? a.match < b.match : a.info->Name() < b.info->Name(); });

        ListTypesRowsAnswer answer;
        answer.total = static_cast<uint64_t>(hits.size());
        const size_t shown = eastl::min(limit, hits.size());
        answer.types.reserve(shown);
        for (size_t i = 0; i < shown; ++i) {
            const QueryHit& hit = hits[i];
            TypeSchemaRow& row = answer.types.emplace_back();
            FillRow(row, *hit.info, registry, columns);
            if (!query.empty()) {
                row.match = MatchName(hit.match);
                if (hit.field != nullptr) {
                    row.field = ToText(hit.field->name);
                }
            }
        }
        if (shown < hits.size()) {
            answer.truncated = true;
            answer.hint = TextView(kTruncatedHint);
        } else if (hits.empty()) {
            answer.hint = TextView(kEmptyHint);
        }
        return answer;
    }

    SchemaAnswer MakeSchemaAnswer(const TypeRegistry& registry, const ControlRoots& roots) {
        SchemaAnswer answer;
        answer.version = kSchemaVersion;
        const ArenaVector<const TypeInfo*> sorted = SortedByName(registry.All());
        answer.types.reserve(sorted.size());
        for (const TypeInfo* info : sorted) {
            answer.types.push_back(MakeTypeSchemaEntry(*info, registry));
        }
        answer.events = MakeEvents(sorted, registry);
        answer.factories = MakeFactories(registry);
        answer.roots = MakeRoots(roots);
        return answer;
    }

}  // namespace BECore
