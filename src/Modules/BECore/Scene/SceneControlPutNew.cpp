#include "SceneControlPutNew.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/ComponentEditState.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlPutRules.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kTypeKey = "type";
        constexpr StringView kEnabledKey = "enabled";
        constexpr StringView kElementsKey = "elements";
        /// The UI components of the first element of a canvas, as a property path
        constexpr StringView kFirstPartsPath = "elements[0].components";
        /// The members of a node entry that the fields of a subclass do not come from
        constexpr Array<StringView, 6> kCommonNodeMembers = {"name", "layer", kTypeKey, kNodeSourceAttribute, kComponentsElementName, kChildrenElementName};

        std::expected<void, ControlError> CheckElementEntry(JsonView entry, StringView path);

        /// A load of a canvas drops a disabled entry of an element list without a word, and may make an element of one that is no object
        std::expected<void, ControlError> RequireKept(JsonView entry, StringView path) {
            if (!entry.IsObject()) {
                return std::unexpected(MakeSnapshotError(path, "an entry of this list is an object"));
            }
            if (const Optional<JsonView> enabled = entry.Find(kEnabledKey); enabled && enabled->AsBool() == false) {
                return std::unexpected(MakeSnapshotError(Format("{}.{}", path, kEnabledKey), "a load drops a disabled entry of this list: leave the entry out instead"));
            }
            return {};
        }

        /// @p types takes the class of the UI component, which no other of the element may have
        std::expected<void, ControlError> CheckPartEntry(JsonView entry, StringView path, HashSet<String>& types) {
            if (const auto kept = RequireKept(entry, path); !kept) {
                return kept;
            }
            String type;
            if (const Optional<JsonView> member = entry.Find(kTypeKey); !member || !member->ReadText(type)) {
                return std::unexpected(MakeSnapshotError(path, "a UI component entry is an object with its 'type'"));
            }
            if (!types.insert(type).second) {
                return std::unexpected(MakeControlError(SceneControlErrors::kComponentExists, Format("{}: an element holds one UI component of each class", path)));
            }
            return {};
        }

        std::expected<void, ControlError> CheckPartEntries(JsonView entries, StringView path) {
            if (!entries.IsArray()) {
                return {};
            }
            HashSet<String> types;
            size_t index = 0;
            for (const JsonView entry : entries.Items()) {
                if (const auto checked = CheckPartEntry(entry, Format("{}[{}]", path, index++), types); !checked) {
                    return checked;
                }
            }
            return {};
        }

        std::expected<void, ControlError> CheckElementEntry(JsonView entry, StringView path) {
            if (const auto kept = RequireKept(entry, path); !kept) {
                return kept;
            }
            if (const Optional<JsonView> parts = entry.Find(kComponentsElementName)) {
                if (const auto checked = CheckPartEntries(*parts, Format("{}.{}", path, kComponentsElementName)); !checked) {
                    return checked;
                }
            }
            if (const Optional<JsonView> children = entry.Find(kChildrenElementName)) {
                return CheckElementEntries(*children, Format("{}.{}", path, kChildrenElementName));
            }
            return {};
        }

        /// The fields @p loaded holds otherwise than @p fresh, a new object of its class, are writes of a client; @p component is @p loaded when it is a component
        std::expected<void, ControlError> RequireWritableValues(const TypedRef& fresh, const TypedRef& loaded, const IComponent* component, StringView path) {
            ReflectedFieldLayouts layouts{&ComponentEditState::IsTreeField};
            ReflectedEditState defaults;
            defaults.Capture(fresh, layouts);
            for (const ReflectedFieldChange& change : defaults.Diff(loaded)) {
                // The one hidden field a client writes
                if (component != nullptr && change.field->name == IComponent::kEnabledFieldName) {
                    continue;
                }
                if (const auto writable = RequireWritable(*change.field, fresh, loaded, path); !writable) {
                    return writable;
                }
            }
            return {};
        }

        template <typename T>
        std::expected<void, ControlError> RequireWritableObject(T& loaded, const IComponent* component, StringView path) {
            const StringView type = loaded.GetTypeMeta().typeName;
            const auto fresh = AbstractFactory<T>::GetInstance().Create(type);
            if (!fresh) {
                return std::unexpected(MakeSnapshotError(path, Format("a '{}' cannot be made from data", type)));
            }
            return RequireWritableValues(TypedRef::Of(*fresh), TypedRef::Of(loaded), component, path);
        }

        std::expected<void, ControlError> RequireWritableElement(UIElement& element, const String& path) {
            if (const auto writable = RequireWritableObject(element, nullptr, path); !writable) {
                return writable;
            }
            for (size_t i = 0; i < element.components.size(); ++i) {
                if (element.components[i]) {
                    if (const auto writable = RequireWritableObject(*element.components[i], nullptr, Format("{}.{}[{}]", StringView(path), kComponentsElementName, i)); !writable) {
                        return writable;
                    }
                }
            }
            for (size_t i = 0; i < element.children.size(); ++i) {
                if (element.children[i]) {
                    if (const auto writable = RequireWritableElement(*element.children[i], Format("{}.{}[{}]", StringView(path), kChildrenElementName, i)); !writable) {
                        return writable;
                    }
                }
            }
            return {};
        }

        template <typename T>
        String SavedJson(const T& object) {
            String text;
            JsonWriter writer(text);
            JsonStreamSerializer serializer(writer);
            object.Serialize(serializer);
            serializer.Finish();
            return text;
        }

        /// Whether @p object comes back from @p document, the XML the edit history keeps what it removes in
        template <typename T>
        bool IsReadBack(const T& object, const pugi::xml_document& document) {
            XmlDeserializer reader;
            const auto again = AbstractFactory<T>::GetInstance().Create(object.GetTypeMeta().typeName);
            if (!again || !reader.LoadFromString(XmlFieldDiff::CompactText(document.document_element()))) {
                return false;
            }
            again->Deserialize(reader);
            return !reader.HasErrors() && SavedJson(*again) == SavedJson(object);
        }

        /// A reader of a client's entry that faults whatever it cannot take as it stands
        void SetUpStrictReader(JsonDeserializer& reader, PoolNameMode names) {
            reader.SetDiagnostics(DiagnosticsMode::Error);
            reader.SetPoolNameMode(names);
            reader.SetDegreeTurns(true);
            reader.SetRefusesNul(true);
        }

        std::expected<void, ControlError> RequireCleanLoad(const JsonDeserializer& reader, StringView path) {
            const Vector<DeserializeError>& errors = reader.GetErrors();
            if (errors.empty() && !reader.HasRefusedName()) {
                return {};
            }
            return std::unexpected(MakeLoadError(path, errors, reader.HasRefusedName()));
        }

        std::unexpected<ControlError> NotHeld(StringView path) {
            return std::unexpected(MakeSnapshotError(path, "the edit history cannot hold a value of this entry"));
        }

    }  // namespace

    std::expected<void, ControlError> CheckElementEntries(JsonView entries, StringView path) {
        if (!entries.IsArray()) {
            return {};
        }
        size_t index = 0;
        for (const JsonView entry : entries.Items()) {
            if (const auto checked = CheckElementEntry(entry, Format("{}[{}]", path, index++)); !checked) {
                return checked;
            }
        }
        return {};
    }

    std::expected<void, ControlError> CheckSingleElementEntry(JsonView entry, bool isPart, StringView path) {
        if (!isPart) {
            return CheckElementEntry(entry, path);
        }
        HashSet<String> types;
        return CheckPartEntry(entry, path, types);
    }

    std::expected<void, ControlError> CheckNewElement(JsonView entry, bool isPart, StringView path, PoolNameMode names) {
        // A canvas of its own takes the element as the one in the scene is to, and gives the history's XML something to hold it in
        const IntrusivePtr<UICanvasComponent> canvas = New<UICanvasComponent>();
        const TypedRef object = TypedRef::Of(*canvas);
        if (isPart && !InsertListElement(object, kElementsKey, {}, UIElement::GetStaticTypeName())) {
            return std::unexpected(MakeSnapshotError(path, "no element can be made to hold the UI component"));
        }
        JsonDeserializer reader;
        SetUpStrictReader(reader, names);
        reader.Load(entry);
        const auto inserted = InsertLoadedListElement(object, isPart ? kFirstPartsPath : kElementsKey, {}, reader);
        reader.FinishLoad();
        if (const auto clean = RequireCleanLoad(reader, path); !clean) {
            return clean;
        }
        if (!inserted) {
            return std::unexpected(MakeSnapshotError(path, inserted.error().message));
        }
        UIElement& element = *canvas->_elements.front();
        const auto writable = isPart ? RequireWritableObject(*element.components.front(), nullptr, path) : RequireWritableElement(element, String(path.data(), path.size()));
        if (!writable) {
            return writable;
        }
        pugi::xml_document document;
        AppendComponentElement(document, *canvas, NodeWriteOptions{.keepUnsavedFields = true});
        if (!IsReadBack<IComponent>(*canvas, document)) {
            return NotHeld(path);
        }
        return {};
    }

    std::expected<IntrusivePtr<IComponent>, ControlError> LoadNewComponent(const ClassMeta& meta, JsonView given, StringView path, PoolNameMode names) {
        IntrusivePtr<IComponent> component = AbstractFactory<IComponent>::GetInstance().Create(meta);
        if (!component) {
            return std::unexpected(MakeSnapshotError(path, Format("a component '{}' cannot be made from data", meta.typeName)));
        }
        UICanvasComponent* const canvas = component->Cast<UICanvasComponent>();
        const String elementsPath = Format("{}.{}", path, kElementsKey);
        if (const Optional<JsonView> elements = given.Find(kElementsKey); canvas != nullptr && elements) {
            if (const auto checked = CheckElementEntries(*elements, elementsPath); !checked) {
                return std::unexpected(checked.error());
            }
        }
        JsonDeserializer reader;
        SetUpStrictReader(reader, names);
        reader.Load(given);
        reader.NoteKnownKey(kTypeKey);
        component->Deserialize(reader);
        reader.FinishLoad();
        if (const auto clean = RequireCleanLoad(reader, path); !clean) {
            return std::unexpected(clean.error());
        }
        if (const auto writable = RequireWritableObject(*component, component.Get(), path); !writable) {
            return std::unexpected(writable.error());
        }
        // A new component starts switched on
        if (const auto allowed = RequireMayDisableInPut(*component, true, component->IsEnabled(), path); !allowed) {
            return std::unexpected(allowed.error());
        }
        if (canvas != nullptr) {
            for (size_t i = 0; i < canvas->_elements.size(); ++i) {
                if (canvas->_elements[i]) {
                    if (const auto writable = RequireWritableElement(*canvas->_elements[i], Format("{}[{}]", StringView(elementsPath), i)); !writable) {
                        return std::unexpected(writable.error());
                    }
                }
            }
        }
        pugi::xml_document document;
        AppendComponentElement(document, *component, NodeWriteOptions{.keepUnsavedFields = true});
        if (!IsReadBack(*component, document)) {
            return NotHeld(path);
        }
        return component;
    }

    std::expected<IntrusivePtr<SceneNode>, ControlError> LoadNewNode(const ClassMeta& meta, JsonView given, StringView path, PoolNameMode names) {
        IntrusivePtr<SceneNode> node = AbstractFactory<SceneNode>::GetInstance().Create(meta);
        if (!node) {
            return std::unexpected(MakeSnapshotError(path, Format("a node '{}' cannot be made from data", meta.typeName)));
        }
        String own;
        JsonWriter writer(own);
        writer.BeginObject();
        for (const JsonMember& member : given.Members()) {
            String key;
            member.key.ReadText(key);
            if (eastl::find(kCommonNodeMembers.begin(), kCommonNodeMembers.end(), StringView(key)) == kCommonNodeMembers.end()) {
                writer.Key(key);
                WriteJson(writer, member.value);
            }
        }
        writer.EndObject();
        JsonDeserializer reader;
        SetUpStrictReader(reader, names);
        reader.Load(StringView(own));
        node->Deserialize(reader);
        reader.FinishLoad();
        if (const auto clean = RequireCleanLoad(reader, path); !clean) {
            return std::unexpected(clean.error());
        }
        if (const auto writable = RequireWritableObject(*node, nullptr, path); !writable) {
            return std::unexpected(writable.error());
        }
        pugi::xml_document document;
        AppendNodeElement(document, *node, NodeWriteOptions{.keepUnsavedFields = true});
        if (!IsReadBack(*node, document)) {
            return NotHeld(path);
        }
        return node;
    }

}  // namespace BECore
