#include "ConfigDocumentAccess.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Scene/SceneControlPutRules.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/ContentReferences.h>
#include <BECore/Widgets/ContentSnapshot.h>
#include <EASTL/algorithm.h>
#include <Widgets/ConfigEditor/ConfigDeclarations.h>
#include <Widgets/ConfigEditor/ConfigDocumentSession.h>

namespace BECore {

    namespace {

        constexpr StringView kTypeKey = "type";
        constexpr StringView kEnabledKey = "enabled";

        /// What a path names in a document
        struct ConfigTarget {
            /// The list the path starts in, or null for the root's own object
            const ReflectedConfigDocument::List* list = nullptr;
            size_t listIndex = 0;
            /// The element of the list; empty when the path names the list as a whole
            Optional<size_t> element;
            /// The root's own object or the element's; null for the list as a whole
            const ReflectedConfigDocument::Object* object = nullptr;
            /// What the path says inside the object; empty for the object itself
            PropertyPath inner;

            [[nodiscard]] TypedRef Ref() const {
                return TypedRef{object->object.Get(), object->type};
            }

            /// A leaf of the element that the document answers itself
            [[nodiscard]] bool Names(StringView key) const {
                return element && inner.segments.size() == 1 && inner.segments.front().kind == PathSegmentKind::Field && StringView(inner.segments.front().text) == key;
            }

            [[nodiscard]] const ReflectedConfigDocument::Element& Element() const {
                return list->elements[*element];
            }
        };

        std::unexpected<ControlError> Refuse(PropertyErrorCode code, String message) {
            return std::unexpected(MakePropertyControlError({code, std::move(message)}));
        }

        /// The error of an access inside the object of @p target, which names only the path inside it
        std::unexpected<ControlError> RefuseInner(const ConfigTarget& target, const PropertyError& error) {
            if (!target.element) {
                return std::unexpected(MakePropertyControlError(error));
            }
            return Refuse(error.code, Format("{}[{}]: {}", target.list->name, *target.element, error.message));
        }

        std::expected<ReflectedConfigDocument*, ControlError> RequireDocument(ConfigDocumentSession& session) {
            ReflectedConfigDocument* const document = session.GetDocument();
            if (document == nullptr) {
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, session.GetTextModeNote()));
            }
            return document;
        }

        std::expected<ConfigTarget, ControlError> Resolve(const ReflectedConfigDocument& document, StringView path) {
            std::expected<PropertyPath, PathError> parsed = ParsePropertyPath(path);
            if (!parsed) {
                return Refuse(parsed.error().code, parsed.error().message);
            }
            const Vector<PathSegment>& segments = parsed->segments;
            const StringView first(segments.front().text);

            ConfigTarget target;
            const Vector<ReflectedConfigDocument::List>& lists = document.GetLists();
            const auto list = eastl::find_if(lists.begin(), lists.end(), [first](const ReflectedConfigDocument::List& candidate) { return candidate.name == first; });
            if (list == lists.end()) {
                target.object = document.GetRoot();
                if (target.object == nullptr) {
                    return Refuse(PropertyErrorCode::not_found, "the config holds only lists, and the path starts with none of them");
                }
                target.inner = std::move(*parsed);
                return target;
            }
            target.list = &*list;
            target.listIndex = static_cast<size_t>(list - lists.begin());
            if (segments.size() == 1) {
                return target;
            }
            const PathSegment& index = segments[1];
            if (index.kind != PathSegmentKind::Index || index.index >= list->elements.size()) {
                return Refuse(PropertyErrorCode::not_found, Format("the list '{}' takes an index below {}", list->name, list->elements.size()));
            }
            target.element = index.index;
            target.object = &list->elements[index.index];
            target.inner.segments.assign(segments.begin() + 2, segments.end());
            return target;
        }

        /// The declaration field the path names whole, if it names one
        Optional<FieldRef> DeclarationOf(const ConfigTarget& target) {
            if (target.object == nullptr || target.inner.segments.size() != 1 || target.inner.segments.front().kind != PathSegmentKind::Field) {
                return std::nullopt;
            }
            const StringView name(target.inner.segments.front().text);
            for (const FieldRef& field : TypeRegistry::GetInstance().AllFields(*target.object->type)) {
                if (field.field->name == name && ConfigDeclarations::IsDeclaration(*field.field)) {
                    return field;
                }
            }
            return std::nullopt;
        }

        std::expected<PropertyValue, ControlError> ReadTarget(const ConfigTarget& target) {
            if (target.object == nullptr || target.inner.segments.empty()) {
                return Refuse(PropertyErrorCode::not_a_value, "the path names a list or an element, not a value");
            }
            if (target.Names(kTypeKey)) {
                return PropertyValue(std::in_place_type<String>, String(target.Element().type->Name()));
            }
            if (target.Names(kEnabledKey) && !target.Element().hasEnabledField) {
                return PropertyValue(std::in_place_type<bool>, target.Element().enabled);
            }
            std::expected<PropertyValue, PropertyError> value = GetProperty(target.Ref(), target.inner);
            if (!value) {
                return RefuseInner(target, value.error());
            }
            return std::move(*value);
        }

        /// The members of an element, into the object that is open
        void WriteElementMembers(const ReflectedConfigDocument::Element& element, ISerializer& serializer) {
            serializer.WriteAttribute(kTypeKey, element.type->Name());
            // A type that reflects `enabled` writes it with its fields
            if (!element.hasEnabledField) {
                serializer.WriteAttribute(kEnabledKey, element.enabled);
            }
            element.type->serialize(element.object.Get(), serializer);
        }

        void WriteElement(const ReflectedConfigDocument::Element& element, JsonWriter& writer) {
            JsonStreamSerializer serializer(writer);
            WriteElementMembers(element, serializer);
            serializer.Finish();
        }

        void WriteDocument(const ReflectedConfigDocument& document, JsonWriter& writer) {
            JsonStreamSerializer serializer(writer);
            // Ahead of the root's object, whose own lists are empty: of a member written twice the first stays
            for (const ReflectedConfigDocument::List& list : document.GetLists()) {
                size_t count = list.elements.size();
                if (serializer.BeginArray(list.name, list.elementName, count)) {
                    for (const ReflectedConfigDocument::Element& element : list.elements) {
                        if (serializer.BeginArrayElement()) {
                            WriteElementMembers(element, serializer);
                            serializer.EndArrayElement();
                        }
                    }
                    serializer.EndArray();
                }
            }
            if (const ReflectedConfigDocument::Object* root = document.GetRoot()) {
                // Ahead of the root's own fields for the same reason: a declaration is read and put as an object, not in the form a file holds it
                const TypedRef ref{root->object.Get(), root->type};
                for (const FieldRef& field : TypeRegistry::GetInstance().AllFields(*root->type)) {
                    if (ConfigDeclarations::IsDeclaration(*field.field) && serializer.BeginObject(field.field->name)) {
                        ConfigDeclarations::ForEach(ref, field, [&serializer](StringView name, StringView text) { serializer.WriteAttribute(name, text); });
                        serializer.EndObject();
                    }
                }
                root->type->serialize(root->object.Get(), serializer);
            }
            serializer.Finish();
        }

        /// A value that is more than a leaf and lies inside the object of @p target
        std::expected<void, ControlError> WriteInnerSnapshot(const ConfigTarget& target, StringView path, JsonWriter& writer) {
            String text;
            JsonWriter whole(text);
            if (target.element) {
                WriteElement(target.Element(), whole);
            } else {
                JsonStreamSerializer serializer(whole);
                target.object->type->serialize(target.object->object.Get(), serializer);
                serializer.Finish();
            }
            return WriteSnapshotPart(text, *target.object->type, target.inner, path, writer);
        }

        std::unexpected<ControlError> RefuseParams(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, std::move(message)));
        }

        /// The path of a list inside the object of @p target, as `InsertListElement` takes it
        String InnerPathOf(const ConfigTarget& target) {
            return FormatPropertyPath(target.inner.segments, target.inner.segments.size());
        }

        /// What `FieldDesc::save` and `load` of @p field take: the part of @p object that declares the field
        void* OwnerOf(const TypedRef& object, const FieldRef& field) {
            return static_cast<char*>(object.object) + field.offset - field.field->offset;
        }

        std::expected<FieldRef, ControlError> FindField(const ConfigTarget& target, StringView name) {
            for (const FieldRef& candidate : TypeRegistry::GetInstance().AllFields(*target.object->type)) {
                if (candidate.field->name == name && candidate.field->save != nullptr && candidate.field->load != nullptr) {
                    return candidate;
                }
            }
            return RefuseInner(target, {PropertyErrorCode::not_found, Format("no field '{}'", name)});
        }

        /// What names the object in a refusal: the element, or the config for the root's own object
        String LabelOf(const ConfigTarget& target) {
            return target.element ? Format("{}[{}]", target.list->name, *target.element) : String("the config");
        }

        /// Whether the path of an object names a list inside it, and not the element or the root itself
        std::expected<void, ControlError> RequireInnerList(const ConfigTarget& target) {
            if (target.inner.segments.empty()) {
                return Refuse(PropertyErrorCode::not_a_list, "the path names an element, not a list");
            }
            return {};
        }

        /// Records what a write of the object changed as one step that joins no other
        void NoteWritten(ReflectedConfigDocument& document, CommandHistory& history) {
            history.Seal();
            document.NoteChange();
            history.Seal();
        }

        /// Replaces the field the path names, whole, by @p value: read into a new object first, so a value that is refused changes nothing
        std::expected<bool, ControlError> PutField(ReflectedConfigDocument& document, const ConfigTarget& target, CommandHistory& history, JsonView value) {
            if (target.inner.segments.size() != 1 || target.inner.segments.front().kind != PathSegmentKind::Field) {
                return RefuseInner(target,
                                   {PropertyErrorCode::type_mismatch, "an object or a list is put at a field of the config or of an element: put that field whole, or write the leaves below it"});
            }
            const StringView name(target.inner.segments.front().text);
            if (target.Names(kTypeKey) || (target.Names(kEnabledKey) && !target.Element().hasEnabledField)) {
                return RefuseInner(target, {PropertyErrorCode::type_mismatch, Format("'{}' takes a single value", name)});
            }
            const std::expected<FieldRef, ControlError> field = FindField(target, name);
            if (!field) {
                return std::unexpected(field.error());
            }
            OwnedObject made = document.MakeLike(*target.object);
            if (!made) {
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("{} cannot be put: its type cannot be made again", LabelOf(target))));
            }
            const TypedRef fresh{made.Get(), target.object->type};

            if (ConfigDeclarations::IsDeclaration(*field->field)) {
                std::expected<void, String> read = ConfigDeclarations::Read(fresh, *field, value);
                if (read) {
                    read = ConfigDeclarations::Check(target.Ref(), *field, fresh);
                }
                if (!read) {
                    return RefuseParams(Format("{}.{}: {}", LabelOf(target), name, read.error()));
                }
            } else {
                const String wrapped = Format(R"({{"{}":{}}})", name, value.Raw());
                JsonDeserializer reader;
                reader.SetDiagnostics(DiagnosticsMode::Error);
                reader.Load(StringView(wrapped));
                field->field->load(OwnerOf(fresh, *field), reader);
                reader.FinishLoad();
                if (reader.HasErrors()) {
                    const DeserializeError& first = reader.GetErrors().front();
                    return RefuseParams(Format("{}.{}: the value does not read: {}: {}", LabelOf(target), name, first.path, first.errorMessage));
                }
            }
            if (const auto writable = RequireWritable(*field->field, target.Ref(), fresh, LabelOf(target)); !writable) {
                return std::unexpected(writable.error());
            }
            const String wanted = SaveReflectedField(fresh, *field);
            if (wanted == SaveReflectedField(target.Ref(), *field)) {
                return false;
            }
            const uint64_t version = history.Version();
            history.Seal();
            if (!document.LoadField(*target.object, *field->field, wanted)) {
                return RefuseParams(Format("{}.{}: the value cannot be written", LabelOf(target), name));
            }
            NoteWritten(document, history);
            return history.Version() != version;
        }

        /**
         * An element made of data goes in as a put of the whole list with the element spliced in: the list is read as a file holds it, so a refused element
         * changes nothing and the protection rules are those of a put
         */
        std::expected<ListEditResult, ControlError> InsertElementOfData(ConfigDocumentSession& session, ReflectedConfigDocument& document, const ConfigTarget& target, StringView path,
                                                                        CommandHistory& history, Optional<size_t> at, JsonView element) {
            String current;
            JsonWriter writer(current);
            if (const auto written = WriteConfigSnapshot(session, path, writer); !written) {
                return std::unexpected(written.error());
            }
            JsonTape held;
            if (!held.Parse(current)) {
                return RefuseParams("the list cannot be read as JSON");
            }
            Vector<StringView> items;
            for (const JsonView item : JsonView(held, 0).Items()) {
                items.push_back(item.Raw());
            }
            if (at && *at > items.size()) {
                return Refuse(PropertyErrorCode::out_of_range, Format("the list takes a position up to {}", items.size()));
            }
            const size_t position = at.value_or(items.size());
            items.insert(items.begin() + position, element.Raw());
            String spliced("[");
            for (size_t i = 0; i < items.size(); ++i) {
                if (i != 0) {
                    spliced += ",";
                }
                spliced.append(items[i].data(), items[i].size());
            }
            spliced += "]";
            JsonTape joined;
            if (!joined.Parse(spliced)) {
                return RefuseParams("the element is no JSON value");
            }
            const std::expected<bool, ControlError> put = PutField(document, target, history, JsonView(joined, 0));
            if (!put) {
                return std::unexpected(put.error());
            }
            return ListEditResult{position, items.size()};
        }

        /// The names of the classes a factory list takes, for a refusal
        String ClassesOf(const ReflectedConfigDocument::List& list) {
            String names;
            for (const TypeInfo* type : list.types) {
                names += names.empty() ? String(type->Name()) : Format(", {}", type->Name());
            }
            return names;
        }

        /// Puts a new element into the factory list the path names; its class is @p type or the `type` of @p element
        std::expected<ListEditResult, ControlError> InsertFactoryElement(ReflectedConfigDocument& document, const ConfigTarget& target, CommandHistory& history, Optional<size_t> at, StringView type,
                                                                         Optional<JsonView> element) {
            const ReflectedConfigDocument::List& list = *target.list;
            String name(type);
            if (element) {
                if (const Optional<JsonView> member = element->Find(kTypeKey)) {
                    if (member->Kind() != JsonKind::String) {
                        return RefuseParams("'type' of the element is the name of a class");
                    }
                    String own;
                    member->ReadText(own);
                    if (!name.empty() && name != own) {
                        return RefuseParams(Format("'type' is '{}' but the 'type' of the value is '{}': give one class", name, own));
                    }
                    name = own;
                }
            }
            if (name.empty()) {
                return Refuse(PropertyErrorCode::type_mismatch, Format("the list '{}' takes elements of several classes: name one in 'type' ({})", list.name, ClassesOf(list)));
            }
            const auto found = eastl::find_if(list.types.begin(), list.types.end(), [&name](const TypeInfo* candidate) { return candidate->Name() == StringView(name); });
            if (found == list.types.end()) {
                return Refuse(PropertyErrorCode::unknown_type, Format("'{}' is no class the list '{}' takes: {}", name, list.name, ClassesOf(list)));
            }
            const size_t size = list.elements.size();
            if (at && *at > size) {
                return Refuse(PropertyErrorCode::out_of_range, Format("the list '{}' takes a position up to {}", list.name, size));
            }
            const size_t position = at.value_or(size);
            JsonDeserializer reader;
            if (element) {
                reader.SetDiagnostics(DiagnosticsMode::Error);
                reader.Load(*element);
            }
            history.Seal();
            if (const auto inserted = document.InsertElement(target.listIndex, position, **found, element ? &reader : nullptr); !inserted) {
                return RefuseParams(Format("{}[{}]: the element does not read: {}", list.name, position, inserted.error()));
            }
            history.Seal();
            return ListEditResult{position, size + 1};
        }

    }  // namespace

    std::expected<PropertyValue, ControlError> ReadConfigValue(ConfigDocumentSession& session, StringView path) {
        const auto document = RequireDocument(session);
        if (!document) {
            return std::unexpected(document.error());
        }
        const auto target = Resolve(**document, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        return ReadTarget(*target);
    }

    bool NamesConfigDeclaration(ConfigDocumentSession& session, StringView path) {
        const auto document = RequireDocument(session);
        if (!document) {
            return false;
        }
        const auto target = Resolve(**document, path);
        return target && DeclarationOf(*target).has_value();
    }

    std::expected<void, ControlError> WriteConfigValue(ConfigDocumentSession& session, StringView path, const PropertyValue& value) {
        const auto document = RequireDocument(session);
        if (!document) {
            return std::unexpected(document.error());
        }
        const auto target = Resolve(**document, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (target->object == nullptr || target->inner.segments.empty()) {
            return Refuse(PropertyErrorCode::not_a_value, "the path names a list or an element, not a value");
        }
        if (target->Names(kTypeKey)) {
            return Refuse(PropertyErrorCode::read_only, "the type of an element is not changed by path");
        }
        // One write is one step: it joins no gesture of an editor, and none joins it
        CommandHistory& history = session.GetHistory();
        if (target->Names(kEnabledKey) && !target->Element().hasEnabledField) {
            const bool* const enabled = std::get_if<bool>(&value);
            if (enabled == nullptr) {
                return Refuse(PropertyErrorCode::type_mismatch, Format("'{}' takes true or false", kEnabledKey));
            }
            history.Seal();
            (*document)->SetEnabled(target->listIndex, *target->element, *enabled);
            history.Seal();
            return {};
        }
        if (const auto written = SetClientProperty(target->Ref(), target->inner, value, /*authoring=*/true); !written) {
            return RefuseInner(*target, written.error());
        }
        history.Seal();
        (*document)->NoteChange();
        history.Seal();
        return {};
    }

    std::expected<bool, ControlError> PutConfigValue(ConfigDocumentSession& session, StringView path, JsonView value) {
        const auto document = RequireDocument(session);
        if (!document) {
            return std::unexpected(document.error());
        }
        const auto target = Resolve(**document, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (target->object == nullptr || target->inner.segments.empty()) {
            return std::unexpected(
                MakeControlError(ControlErrors::kNotEditable, Format("'{}' is a list or an element: put a field of it, or add and remove elements with doc_list_insert and doc_list_remove", path)));
        }
        CommandHistory& history = session.GetHistory();
        if (const Optional<PropertyValue> leaf = ScalarPropertyValue(value)) {
            const uint64_t version = history.Version();
            if (const auto written = WriteConfigValue(session, path, *leaf); !written) {
                return std::unexpected(written.error());
            }
            return history.Version() != version;
        }
        return PutField(**document, *target, history, value);
    }

    std::expected<ListEditResult, ControlError> InsertConfigListElement(ConfigDocumentSession& session, StringView path, Optional<size_t> at, StringView type, Optional<JsonView> element) {
        const auto document = RequireDocument(session);
        if (!document) {
            return std::unexpected(document.error());
        }
        const auto target = Resolve(**document, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        CommandHistory& history = session.GetHistory();
        if (target->object == nullptr) {
            return InsertFactoryElement(**document, *target, history, at, type, element);
        }
        if (element && !type.empty()) {
            return RefuseParams("'type' does not go with 'value' on a list inside an object: 'value' is the whole element as a file holds it, so leave 'type' out");
        }
        if (const auto inner = RequireInnerList(*target); !inner) {
            return std::unexpected(inner.error());
        }
        if (element) {
            return InsertElementOfData(session, **document, *target, path, history, at, *element);
        }
        const std::expected<ListEditResult, PropertyError> inserted = InsertListElement(target->Ref(), InnerPathOf(*target), at, type);
        if (!inserted) {
            return RefuseInner(*target, inserted.error());
        }
        NoteWritten(**document, history);
        return *inserted;
    }

    std::expected<ListEditResult, ControlError> RemoveConfigListElement(ConfigDocumentSession& session, StringView path, size_t at) {
        const auto document = RequireDocument(session);
        if (!document) {
            return std::unexpected(document.error());
        }
        const auto target = Resolve(**document, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        CommandHistory& history = session.GetHistory();
        if (target->object == nullptr) {
            const size_t size = target->list->elements.size();
            if (at >= size) {
                return Refuse(PropertyErrorCode::out_of_range, Format("the list '{}' holds {} elements", target->list->name, size));
            }
            history.Seal();
            (*document)->RemoveElement(target->listIndex, at);
            history.Seal();
            return ListEditResult{at, size - 1};
        }
        if (const auto inner = RequireInnerList(*target); !inner) {
            return std::unexpected(inner.error());
        }
        history.Seal();
        const std::expected<ListEditResult, PropertyError> removed = RemoveListElement(target->Ref(), InnerPathOf(*target), at);
        if (!removed) {
            return RefuseInner(*target, removed.error());
        }
        NoteWritten(**document, history);
        return *removed;
    }

    std::expected<void, ControlError> WriteConfigSnapshot(ConfigDocumentSession& session, StringView path, JsonWriter& writer) {
        const auto document = RequireDocument(session);
        if (!document) {
            return std::unexpected(document.error());
        }
        if (path.empty()) {
            WriteDocument(**document, writer);
            return {};
        }
        const auto target = Resolve(**document, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (target->object == nullptr) {
            writer.BeginArray();
            for (const ReflectedConfigDocument::Element& element : target->list->elements) {
                WriteElement(element, writer);
            }
            writer.EndArray();
            return {};
        }
        if (target->inner.segments.empty()) {
            WriteElement(target->Element(), writer);
            return {};
        }
        if (const Optional<FieldRef> declaration = DeclarationOf(*target)) {
            writer.BeginObject();
            ConfigDeclarations::ForEach(target->Ref(), *declaration, [&writer](StringView name, StringView text) { writer.Member(name, text); });
            writer.EndObject();
            return {};
        }
        const std::expected<PropertyValue, ControlError> leaf = ReadTarget(*target);
        if (leaf) {
            WritePropertyValue(writer, *leaf);
            return {};
        }
        if (leaf.error().code != EnumUtils<PropertyErrorCode>::ToString(PropertyErrorCode::not_a_value)) {
            return std::unexpected(leaf.error());
        }
        return WriteInnerSnapshot(*target, path, writer);
    }

    std::expected<void, ControlError> ValidateConfigSession(ConfigDocumentSession& session, const ContentReferenceSources& references, ContentFindings& findings) {
        const auto document = RequireDocument(session);
        if (!document) {
            return std::unexpected(document.error());
        }
        const auto check = [&references, &findings](const ReflectedConfigDocument::Object& object, StringView prefix) {
            FindBrokenReferences([&object](IPropertyVisitor& visitor) { object.type->acceptVisitor(object.object.Get(), visitor); }, references,
                                 [&findings, prefix](StringView field, StringView message) {
                                     ContentFinding finding;
                                     finding.field = Format("{}{}", prefix, field);
                                     finding.message = String(message);
                                     findings.Add(eastl::move(finding));
                                 });
        };
        if (const ReflectedConfigDocument::Object* const root = (*document)->GetRoot()) {
            check(*root, {});
        }
        for (const ReflectedConfigDocument::List& list : (*document)->GetLists()) {
            for (size_t i = 0; i < list.elements.size(); ++i) {
                const String prefix = Format("{}[{}].", list.name, i);
                check(list.elements[i], StringView(prefix));
            }
        }
        // What a save refuses is an error here too: `doc_save` of this document says the same
        const bool hasCheck = session.HasCheck();
        for (String& reason : session.RunCheck()) {
            ContentFinding finding;
            finding.kind = ContentFindingKind::SaveNote;
            finding.message = eastl::move(reason);
            findings.Add(eastl::move(finding));
        }
        findings.AddUnchecked(hasCheck ? "a config of a running program is checked for its references and by the check of its type: it has no round trip and no cook here, `<exe> --cook` cooks it"
                                       : "a config of a running program is checked for its references alone: it has no round trip and no cook here, `<exe> --cook` cooks it");
        return {};
    }

}  // namespace BECore
