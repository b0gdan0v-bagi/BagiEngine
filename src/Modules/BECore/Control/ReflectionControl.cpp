#include "ReflectionControl.h"

#include <BECore/Control/ControlBuiltinAnswers.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/EventControl.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/SchemaExport.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneEntryExample.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore {

    namespace {

        std::unexpected<ControlError> InvalidParams(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, std::move(message)));
        }

        /// The `root` and the `path` every property method takes
        struct PropertyNames {
            String root;
            String path;
        };

        std::expected<PropertyNames, ControlError> ReadNames(JsonView params) {
            auto root = RequireParamString(params, "root");
            if (!root) {
                return std::unexpected(std::move(root.error()));
            }
            auto path = RequireParamString(params, "path");
            if (!path) {
                return std::unexpected(std::move(path.error()));
            }
            return PropertyNames{std::move(*root), std::move(*path)};
        }

        /// By hand, not a reflected struct: `value` is a `PropertyValue`, written as the bare scalar a client sent, where a reflected variant is `{index, value}`
        void WriteAccess(JsonWriter& writer, StringView root, StringView path, const PropertyValue& value) {
            writer.BeginObject();
            writer.Member("path", path);
            writer.Member("root", root);
            writer.Key("value");
            WritePropertyValue(writer, value);
            writer.EndObject();
        }

        /// Whether @p desc links to no other type, so only its own `interns` can matter. The walk and the fast path of `TypeInterns` both ask it: a new link of `TypeDesc` is added here
        bool IsLeaf(const TypeDesc& desc) {
            // A link names a component and holds none of its fields
            if (desc.kind == TypeKind::Component) {
                return true;
            }
            return desc.element == nullptr && desc.key == nullptr && desc.alternatives.empty() && desc.objectMeta == nullptr;
        }

        /// Whether a type holds a `PoolString` anywhere inside; every object type is entered once, so a type that holds its own kind ends the walk
        class InternWalk {
        public:
            explicit InternWalk(const TypeRegistry& registry) : _registry(registry) {}

            /// Whether the fields of @p info and of its ancestors hold one
            bool ReachesType(const TypeInfo& info) {
                if (!_entered.insert(info.Hash()).second) {
                    return false;
                }
                for (const FieldRef& field : _registry.AllFields(info)) {
                    if (field.field->type != nullptr && Reaches(*field.field->type)) {
                        return true;
                    }
                }
                return false;
            }

            bool Reaches(const TypeDesc& desc) {
                if (desc.interns) {
                    return true;
                }
                if (IsLeaf(desc)) {
                    return false;
                }
                if (desc.element != nullptr && Reaches(*desc.element)) {
                    return true;
                }
                if (desc.key != nullptr && Reaches(*desc.key)) {
                    return true;
                }
                for (const TypeDesc* alternative : desc.alternatives) {
                    if (alternative != nullptr && Reaches(*alternative)) {
                        return true;
                    }
                }
                return desc.objectMeta != nullptr && ReachesObject(desc.ObjectHash());
            }

        private:
            bool ReachesObject(uint64_t hash) {
                const TypeInfo* info = _registry.Find(hash);
                return info != nullptr && ReachesType(*info);
            }

            const TypeRegistry& _registry;
            HashSet<uint64_t> _entered;
        };

        void HandleGetProperty(ControlCall& call, const ControlService& service) {
            const auto names = ReadNames(call.Params());
            if (!names) {
                call.Fail(names.error());
                return;
            }
            const auto target = ResolveRoot(service, names->root);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const auto value = GetProperty(target->object, names->path);
            if (!value) {
                call.Fail(MakePropertyControlError(value.error()));
                return;
            }
            call.Reply([&](JsonWriter& writer) { WriteAccess(writer, names->root, names->path, *value); });
        }

        void HandleSetProperty(ControlCall& call, const ControlService& service) {
            const auto names = ReadNames(call.Params());
            if (!names) {
                call.Fail(names.error());
                return;
            }
            const auto value = ReadPropertyValue(call.Params());
            if (!value) {
                call.Fail(value.error());
                return;
            }
            const auto target = ResolveRoot(service, names->root);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const auto written = SetProperty(target->object, names->path, *value, SetOptions{target->root->allowInterning});
            if (!written) {
                call.Fail(MakePropertyControlError(written.error()));
                return;
            }
            // The answer is what the field holds now, which can differ from the request (an enum written by index reads back by name)
            const auto readBack = GetProperty(target->object, names->path);
            if (!readBack) {
                call.Fail(ControlErrors::kInternalError, Format("The value was written but cannot be read back: {}", readBack.error().message));
                return;
            }
            call.Reply([&](JsonWriter& writer) { WriteAccess(writer, names->root, names->path, *readBack); });
        }

        /// The wire code of a refused call; `CallStatus::unknown_method` is renamed so it is not taken for the control method of that name
        ControlError FromCallError(const CallError& error) {
            const StringView code = error.status == CallStatus::unknown_method ? ReflectionControlErrors::kUnknownFunction : EnumUtils<CallStatus>::ToString(error.status);
            return MakeControlError(code, error.message);
        }

        /// The node of a link argument, by the id `scene_tree` lists: one of any loaded scene that is not on its way out
        SceneNode* FindLiveNode(uint64_t id) {
            const SceneManager* const scenes = CoreManager::FindSceneManager();
            if (scenes == nullptr) {
                return nullptr;
            }
            for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                if (SceneNode* const node = FindNodeByRuntimeId(scene->GetRootNode(), id)) {
                    return node->IsPendingRemoval() ? nullptr : node;
                }
            }
            return nullptr;
        }

        void HandleCallMethod(ControlCall& call, const ControlService& service) {
            const JsonView params = call.Params();
            const auto rootName = RequireParamString(params, "root");
            if (!rootName) {
                call.Fail(rootName.error());
                return;
            }
            const auto method = RequireParamString(params, "method");
            if (!method) {
                call.Fail(method.error());
                return;
            }
            const Optional<JsonView> arguments = FindParam(params, "arguments");
            if (arguments && !arguments->IsObject()) {
                call.Fail(ControlErrors::kInvalidParams, "'arguments' has to be an object");
                return;
            }
            const auto target = ResolveRoot(service, *rootName);
            if (!target) {
                call.Fail(target.error());
                return;
            }

            // Before the arguments are read: a method that takes text for the pool is refused whatever the arguments are
            const TypeRegistry& registry = TypeRegistry::GetInstance();
            const MethodRef found = registry.FindMethod(*target->object.type, *method);
            if (found && found.method->callable && !target->root->allowInterning && MethodInterns(*found.method, registry)) {
                call.Fail(ReflectionControlErrors::kInterning,
                          Format("Method '{}' takes text that would be interned, and the root '{}' does not allow it", found.method->name, ShownClientText(*rootName)));
                return;
            }

            // The request's own nesting limit does not bound what the reader walks (a recursive parameter type): the reader's limit on open scopes does
            JsonDeserializer reader;
            reader.SetNodeResolver(&FindLiveNode);
            reader.Load(arguments ? *arguments : EmptyParamsView());
            String resultText;
            JsonWriter resultWriter(resultText);
            JsonStreamSerializer writer(resultWriter);
            writer.SetWritesLinks(true);
            const auto called = CallMethod(target->object, *method, reader, writer, registry);
            if (!called) {
                call.Fail(FromCallError(called.error()));
                return;
            }
            writer.Finish();

            // The result is the member `result` of the written object, which a method that returns nothing does not write
            JsonTape resultTape;
            if (!resultWriter.IsComplete() || !resultTape.Parse(resultText)) {
                call.Fail(ControlErrors::kInternalError, "The result of the method cannot be written");
                return;
            }
            const Optional<JsonView> result = JsonView(resultTape, 0).Find("result");
            ReflectionMethodAnswer answer;
            answer.method = TextView(*method);
            if (result) {
                answer.result = JsonPayload::Text(result->Raw());
            }
            answer.root = TextView(*rootName);
            call.ReplyObject(answer);
        }

        /// An optional boolean member: @p fallback when absent, an `invalid_params` error when present and not a boolean
        std::expected<bool, ControlError> ReadOptionalBool(JsonView params, StringView key, bool fallback) {
            if (!FindParam(params, key)) {
                return fallback;
            }
            const Optional<bool> flag = GetParamBool(params, key);
            if (!flag.has_value()) {
                return InvalidParams(Format("'{}' has to be a boolean", key));
            }
            return *flag;
        }

        /// The type a client named; the name is looked up as text, never interned
        std::expected<const TypeInfo*, ControlError> FindType(const TypeRegistry& registry, StringView name) {
            const TypeInfo* info = registry.Find(name);
            if (info == nullptr) {
                return std::unexpected(MakeControlError(ReflectionControlErrors::kUnknownType, Format("There is no type '{}'", ShownClientText(name))));
            }
            return info;
        }

        constexpr size_t kDefaultListTypesLimit = 50;
        constexpr int64_t kMaxListTypesLimit = 200;
        constexpr size_t kMaxQueryBytes = 64;

        constexpr Array<StringView, 6> kListTypesMembers = {{"base", "recursive", "creatable", "query", "limit", "fields"}};
        constexpr Array<StringView, 7> kListTypesColumnNames = {{"parent", "purpose", "icon", "abstract", "creatable", "fields", "methods"}};
        constexpr Array<StringView, 2> kDescribeTypeMembers = {{"name", "fields"}};
        constexpr Array<StringView, 5> kDescribeTypeSectionNames = {{"methods", "allEvents", "derived", "help", "example"}};

        template <size_t N>
        String JoinNames(const Array<StringView, N>& names) {
            String joined;
            for (const StringView name : names) {
                if (!joined.empty()) {
                    joined.append(", ");
                }
                joined.append(name.data(), name.size());
            }
            return joined;
        }

        /// A member of @p params that is none of @p allowed is refused with the names the method takes, so a client that misspelled one learns it at once instead of getting the default
        template <size_t N>
        std::expected<void, ControlError> RefuseUnknownMembers(JsonView params, StringView method, const Array<StringView, N>& allowed) {
            for (const JsonMember member : params.Members()) {
                const auto known = [&member](StringView name) { return member.key.TextEquals(name); };
                if (eastl::find_if(allowed.begin(), allowed.end(), known) == allowed.end()) {
                    String key;
                    member.key.ReadText(key);
                    return InvalidParams(Format("'{}' is not an argument of {}; it takes: {}", ShownClientText(key), method, JoinNames(allowed)));
                }
            }
            return {};
        }

        /// The `fields` array: strings that are all in @p allowed, as their positions there; absent and `[]` are no name
        template <size_t N>
        std::expected<Vector<size_t>, ControlError> ReadFieldNames(JsonView params, const Array<StringView, N>& allowed) {
            Vector<size_t> positions;
            const Optional<JsonView> fields = FindParam(params, "fields");
            if (!fields) {
                return positions;
            }
            if (!fields->IsArray()) {
                return InvalidParams(Format("'fields' has to be an array of names: {}", JoinNames(allowed)));
            }
            for (const JsonView item : fields->Items()) {
                String name;
                if (!item.IsString() || !item.ReadText(name)) {
                    return InvalidParams(Format("'fields' has to hold names only: {}", JoinNames(allowed)));
                }
                const auto found = eastl::find_if(allowed.begin(), allowed.end(), [&name](StringView known) { return name == known; });
                if (found == allowed.end()) {
                    return InvalidParams(Format("'{}' is not a name of 'fields'; it takes: {}", ShownClientText(name), JoinNames(allowed)));
                }
                positions.push_back(static_cast<size_t>(found - allowed.begin()));
            }
            return positions;
        }

        /// `query`: absent or `""` is no query, else a string of 1 to `kMaxQueryBytes` bytes
        std::expected<String, ControlError> ReadQuery(JsonView params) {
            if (!FindParam(params, "query")) {
                return String();
            }
            auto query = GetParamString(params, "query");
            if (!query) {
                return InvalidParams("'query' has to be a string");
            }
            if (query->size() > kMaxQueryBytes) {
                return InvalidParams(Format("'query' has to be at most {} bytes", kMaxQueryBytes));
            }
            return std::move(*query);
        }

        std::expected<size_t, ControlError> ReadLimit(JsonView params) {
            if (!FindParam(params, "limit")) {
                return kDefaultListTypesLimit;
            }
            const Optional<int64_t> limit = GetParamInt(params, "limit");
            if (!limit || *limit < 1 || *limit > kMaxListTypesLimit) {
                return InvalidParams(Format("'limit' has to be an integer from 1 to {}", kMaxListTypesLimit));
            }
            return static_cast<size_t>(*limit);
        }

        void HandleListTypes(ControlCall& call, const ControlService& service) {
            const JsonView params = call.Params();
            if (const auto refused = RefuseUnknownMembers(params, "list_types", kListTypesMembers); !refused) {
                call.Fail(refused.error());
                return;
            }
            const TypeRegistry& registry = TypeRegistry::GetInstance();
            ListTypesFilter filter;
            if (FindParam(params, "base")) {
                const auto baseName = RequireParamString(params, "base");
                if (!baseName) {
                    call.Fail(baseName.error());
                    return;
                }
                const auto base = FindType(registry, *baseName);
                if (!base) {
                    call.Fail(base.error());
                    return;
                }
                filter.base = *base;
            }
            const auto recursive = ReadOptionalBool(params, "recursive", filter.recursive);
            if (!recursive) {
                call.Fail(recursive.error());
                return;
            }
            const auto creatable = ReadOptionalBool(params, "creatable", filter.creatableOnly);
            if (!creatable) {
                call.Fail(creatable.error());
                return;
            }
            const auto query = ReadQuery(params);
            if (!query) {
                call.Fail(query.error());
                return;
            }
            const auto limit = ReadLimit(params);
            if (!limit) {
                call.Fail(limit.error());
                return;
            }
            const auto positions = ReadFieldNames(params, kListTypesColumnNames);
            if (!positions) {
                call.Fail(positions.error());
                return;
            }
            filter.recursive = *recursive;
            filter.creatableOnly = *creatable;
            if (filter.base == nullptr && query->empty()) {
                call.ReplyObject(MakeListTypesSummary(registry, filter));
                return;
            }
            ListTypesColumns columns;
            const Array<bool*, kListTypesColumnNames.size()> slots = {{&columns.parent, &columns.purpose, &columns.icon, &columns.abstract, &columns.creatable, &columns.fields, &columns.methods}};
            for (const size_t position : *positions) {
                *slots[position] = true;
            }
            call.ReplyObject(MakeListTypesRows(registry, filter, *query, *limit, columns, service.GetFieldHelp()));
        }

        void HandleDescribeType(ControlCall& call, const ControlService& service) {
            const JsonView params = call.Params();
            if (const auto refused = RefuseUnknownMembers(params, "describe_type", kDescribeTypeMembers); !refused) {
                call.Fail(refused.error());
                return;
            }
            const auto name = RequireParamString(params, "name");
            if (!name) {
                call.Fail(name.error());
                return;
            }
            const auto positions = ReadFieldNames(params, kDescribeTypeSectionNames);
            if (!positions) {
                call.Fail(positions.error());
                return;
            }
            const TypeRegistry& registry = TypeRegistry::GetInstance();
            const auto info = FindType(registry, *name);
            if (!info) {
                call.Fail(info.error());
                return;
            }
            DescribeTypeSections sections;
            bool withExample = false;  // made of the scene's classes, which the registry's schema does not know
            const Array<bool*, kDescribeTypeSectionNames.size()> slots = {{&sections.methods, &sections.allEvents, &sections.derived, &sections.help, &withExample}};
            for (const size_t position : *positions) {
                *slots[position] = true;
            }
            const Optional<String> example = withExample ? MakeSceneEntryExample((*info)->meta.typeName) : Optional<String>{};
            TypeSchemaBrief answer = DescribeTypeBrief(**info, registry, sections, service.GetFieldHelp());
            if (example) {
                answer.example = JsonPayload::Text(*example);
            }
            call.ReplyObject(answer);
        }

        void HandleSchema(ControlCall& call, const ControlService& service) {
            call.ReplyObject(MakeSchemaAnswer(TypeRegistry::GetInstance(), service.Roots()));
        }

    }  // namespace

    std::expected<RootTarget, ControlError> ResolveRoot(const ControlService& service, StringView name) {
        const ControlRoot* root = service.Roots().Find(name);
        if (root == nullptr) {
            return std::unexpected(MakeControlError(ReflectionControlErrors::kUnknownRoot, Format("There is no root '{}'", ShownClientText(name))));
        }
        const TypedRef object = root->resolve ? root->resolve() : TypedRef{};
        if (!object) {
            return std::unexpected(MakeControlError(ReflectionControlErrors::kNoObject, Format("The root '{}' has no object now", ShownClientText(name))));
        }
        return RootTarget{root, object};
    }

    bool MethodInterns(const MethodDesc& method, const TypeRegistry& registry) {
        InternWalk walk(registry);
        for (const ParamDesc& param : method.params) {
            if (param.type != nullptr && walk.Reaches(*param.type)) {
                return true;
            }
        }
        return false;
    }

    bool TypeInterns(const TypeInfo& type, const TypeRegistry& registry) {
        // A type of its own fields that are all plain values answers without the walk, which allocates: a by-name emit of such an event allocates nothing
        if (type.parentHash == 0) {
            bool plain = true;
            for (const FieldDesc& field : type.fields) {
                if (field.type == nullptr) {
                    continue;
                }
                if (field.type->interns) {
                    return true;
                }
                plain = plain && IsLeaf(*field.type);
            }
            if (plain) {
                return false;
            }
        }
        InternWalk walk(registry);
        return walk.ReachesType(type);
    }

    void RegisterReflectionControl(ControlService& service) {
        service.RegisterHandler("get_property", [&service](ControlCall& call) { HandleGetProperty(call, service); });
        service.RegisterHandler("set_property", [&service](ControlCall& call) { HandleSetProperty(call, service); });
        service.RegisterHandler("call_method", [&service](ControlCall& call) { HandleCallMethod(call, service); });
        service.RegisterHandler("list_types", [&service](ControlCall& call) { HandleListTypes(call, service); });
        service.RegisterHandler("describe_type", [&service](ControlCall& call) { HandleDescribeType(call, service); });
        service.RegisterHandler("schema", [&service](ControlCall& call) { HandleSchema(call, service); });
        RegisterEventControl(service);

        const ControlParamInfo root{"root", "string", true, "A named object, as schema lists the roots"};
        const ControlParamInfo path{"path", "string", true, "The property path from the root"};
        service.DescribeMethod("get_property", {"Reads a reflected property of a root by its path", {root, path}, /*quiet=*/true});
        service.DescribeMethod("set_property", {"Writes a reflected property of a root by its path", {root, path, {"value", "any", true, "A boolean, a number or a string"}}});
        service.DescribeMethod(
            "call_method",
            {"Calls a reflected method of a root",
             {root,
              {"method", "string", true, "The name of the method"},
              {"arguments", "object", false, "The arguments by parameter name; a node is its scene_tree id, a component {node, component} (the class may be left out when the parameter names one)"}}});
        service.DescribeMethod("list_types", {"Lists the reflected types: with no base and no query the groups (a factory base and its number of types), else rows",
                                              {{"base", "string", false, "Only the types derived from this one"},
                                               {"recursive", "boolean", false, "With base: the whole subtree (default true), else only the direct children"},
                                               {"creatable", "boolean", false, "Only the types a client can make by name (default false)"},
                                               {"query", "string", false, "Types whose name, a field's name or a field's help holds this text, any case (1 to 64 bytes)"},
                                               {"limit", "integer", false, "Rows to return, 1 to 200 (default 50)"},
                                               {"fields", "array", false, "Extra members of a row: parent, purpose, icon, abstract, creatable, fields, methods"}},
                                              /*quiet=*/true});
        service.DescribeMethod("describe_type", {"A reflected type: its flags, bases and every field with its owner; the extras come with fields",
                                                 {{"name", "string", true, "The name of the type"}, {"fields", "array", false, "Extras to add: methods, allEvents, derived, help"}},
                                                 /*quiet=*/true});
        service.DescribeMethod("schema", {"Every reflected type, the factories and the roots (with the type each holds now), as JSON", {}, /*quiet=*/true});
    }

}  // namespace BECore
