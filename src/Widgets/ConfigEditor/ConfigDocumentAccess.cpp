#include "ConfigDocumentAccess.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/ContentReferences.h>
#include <BECore/Widgets/ContentSnapshot.h>
#include <EASTL/algorithm.h>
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
        findings.AddUnchecked("a config of a running program is checked for its references alone: it has no round trip and no cook here, `<exe> --cook` cooks it");
        return {};
    }

}  // namespace BECore
