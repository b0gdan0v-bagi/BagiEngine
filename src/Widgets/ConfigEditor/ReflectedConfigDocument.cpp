#include "ReflectedConfigDocument.h"

#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Resource/AssetParts.h>
#include <BECore/Values/ValueLinkScope.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Widgets/ConfigEditor/ConfigDeclarations.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/Viewport/ViewportWidget.h>

namespace BECore {

    namespace {

        constexpr const char* kTypeAttribute = "type";
        constexpr const char* kEnabledAttribute = "enabled";
        constexpr StringView kEnabledField = "enabled";

        /// The types whose destructor changes the running program (the pause, the editor flags of the scene, the safe area). By
        /// name: a use of their reflected names would link the widgets, and their registration, into every program that links this file
        constexpr Array<StringView, 3> kTypesThatChangeTheProgram{"EditorLayoutWidget", "SceneEditorWidget", "ViewportWidget"};
        static_assert(sizeof(EditorLayoutWidget) > 0 && sizeof(SceneEditorWidget) > 0 && sizeof(ViewportWidget) > 0, "a renamed widget is renamed in kTypesThatChangeTheProgram too");

        bool HoldsPointer(const TypeInfo& type, Vector<const TypeInfo*>& seen);

        /// Whether a value of @p desc holds a pointer at any depth, or an object of a type the registry cannot look into
        bool HoldsPointer(const TypeDesc& desc, Vector<const TypeInfo*>& seen) {
            if (desc.kind == TypeKind::Pointer) {
                return true;
            }
            if (desc.kind == TypeKind::Object) {
                const TypeInfo* type = TypeRegistry::GetInstance().Find(desc.ObjectHash());
                return type == nullptr || HoldsPointer(*type, seen);
            }
            if ((desc.element != nullptr && HoldsPointer(*desc.element, seen)) || (desc.key != nullptr && HoldsPointer(*desc.key, seen))) {
                return true;
            }
            return eastl::any_of(desc.alternatives.begin(), desc.alternatives.end(), [&seen](const TypeDesc* alternative) { return HoldsPointer(*alternative, seen); });
        }

        bool HoldsPointer(const TypeInfo& type, Vector<const TypeInfo*>& seen) {
            // A recursive type is looked into once
            if (eastl::find(seen.begin(), seen.end(), &type) != seen.end()) {
                return false;
            }
            seen.push_back(&type);
            const Vector<FieldRef> fields = TypeRegistry::GetInstance().AllFields(type);
            return eastl::any_of(fields.begin(), fields.end(), [&seen](const FieldRef& field) { return HoldsPointer(*field.field->type, seen); });
        }

        bool CanBeEdited(const TypeInfo& type) {
            if (type.serialize == nullptr || type.deserialize == nullptr || type.acceptVisitor == nullptr) {
                return false;
            }
            Vector<const TypeInfo*> seen;
            return eastl::find(kTypesThatChangeTheProgram.begin(), kTypesThatChangeTheProgram.end(), type.Name()) == kTypesThatChangeTheProgram.end() && !HoldsPointer(type, seen);
        }

        /// A list the reflected load fills by making an object per element
        bool IsFactoryList(const FieldDesc& field) {
            return !field.factoryElementName.empty() && field.type->kind == TypeKind::List && field.type->resizable && field.type->element->kind == TypeKind::Pointer;
        }

        /// Whether the loader makes an element of a list of @p base as @p type by its name
        bool IsMadeByName(const TypeInfo& type, const TypeInfo& base) {
            return type.factoryBase == base.Hash() && type.create != nullptr && TypeRegistry::GetInstance().IsDerivedFrom(type, base);
        }

        Vector<const TypeInfo*> EditableTypes(const TypeInfo& base) {
            Vector<const TypeInfo*> types = TypeRegistry::GetInstance().Derived(base, true);
            types.push_back(&base);
            types.erase(eastl::remove_if(types.begin(), types.end(), [&base](const TypeInfo* type) { return !IsMadeByName(*type, base) || !CanBeEdited(*type); }), types.end());
            eastl::sort(types.begin(), types.end(), [](const TypeInfo* a, const TypeInfo* b) { return a->Name() < b->Name(); });
            return types;
        }

        /// Why no element of a list of @p base can be made as @p name
        String RefusalOf(StringView name, const TypeInfo& base) {
            if (name.empty()) {
                return String("the element has no 'type'");
            }
            const TypeInfo* type = TypeRegistry::GetInstance().Find(name);
            if (type != nullptr && IsMadeByName(*type, base)) {
                return Format("the type '{}' cannot be edited as an object", name);
            }
            return Format("unknown type '{}'", name);
        }

        UniquePtr<XmlSerializer> Written(const ReflectedConfigDocument::Object& object) {
            auto text = MakeUnique<XmlSerializer>();
            object.type->serialize(object.object.Get(), *text);
            return text;
        }

        bool DiffersFromLoad(const ReflectedConfigDocument::Object& object) {
            const UniquePtr<XmlSerializer> current = Written(object);
            return XmlFieldDiff::CompactText(current->GetRootNode()) != XmlFieldDiff::CompactText(object.base->GetRootNode());
        }

        TypedRef RefOf(const ReflectedConfigDocument::Object& object) {
            return TypedRef{object.object.Get(), object.type};
        }

        bool IsChanged(const ReflectedConfigDocument::Element& element) {
            return element.type != element.writtenType || (!element.hasEnabledField && element.enabled != element.writtenEnabled) || DiffersFromLoad(element);
        }

        /// Reads @p target's object from @p source as the cook reads a config, and `enabled` of it when asked; the first error is the reason
        std::expected<void, String> Load(ReflectedConfigDocument::Object& target, pugi::xml_node source, bool* enabled = nullptr) {
            XmlDeserializer reader;
            reader.SetStrictValues(true);
            if (reader.LoadFromXmlNode(XmlNode{source})) {
                if (enabled != nullptr) {
                    reader.ReadAttribute(kEnabledAttribute, *enabled);
                }
                target.type->deserialize(target.object.Get(), reader);
                reader.FinishLoad();
            }
            if (reader.HasErrors()) {
                const DeserializeError& error = reader.GetErrors().front();
                return std::unexpected(error.path.empty() ? error.errorMessage : Format("{}: {}", error.path, error.errorMessage));
            }
            target.base = Written(target);
            return {};
        }

        /// The root's own fields: read without the elements of @p lists, which the reflected load would initialize
        std::expected<void, String> LoadRoot(ReflectedConfigDocument::Object& root, const Vector<ReflectedConfigDocument::List>& lists) {
            pugi::xml_document copy;
            pugi::xml_node fields = copy.append_copy(root.node);
            for (const ReflectedConfigDocument::List& list : lists) {
                const String name(list.name);
                while (fields.remove_child(name.c_str())) {
                }
            }
            return Load(root, fields);
        }

        void SetAttribute(pugi::xml_node node, const char* name, StringView value) {
            pugi::xml_attribute attribute = node.attribute(name);
            if (!attribute) {
                attribute = node.append_attribute(name);
            }
            attribute.set_value(value.data(), value.size());
        }

        void Patch(ReflectedConfigDocument::Object& object) {
            UniquePtr<XmlSerializer> current = Written(object);
            XmlFieldDiff::PatchChangedFields(current->GetRootNode(), object.base->GetRootNode(), object.node);
            object.base = std::move(current);
        }

        /// Brings @p node, a copy of the node of @p object, to what `Apply` would leave there; the object and its node stay
        void PatchCopy(const ReflectedConfigDocument::Object& object, pugi::xml_node node) {
            const UniquePtr<XmlSerializer> current = Written(object);
            XmlFieldDiff::PatchChangedFields(current->GetRootNode(), object.base->GetRootNode(), node);
        }

        bool HasElement(pugi::xml_node list) {
            return static_cast<bool>(list.find_child([](pugi::xml_node child) { return child.type() == pugi::node_element; }));
        }

        /// Patches the root, and gives the elements of a list the file spells by hand (`EditableConfig`) their name where the patch wrote them as `item`. A list that
        /// had elements keeps the name of the first, as `XmlFieldDiff` does for every list; this is for one that was empty or absent
        void PatchRoot(ReflectedConfigDocument::Object& object, const Vector<EditableListElement>& listElements) {
            Vector<bool> hadElements;
            for (const EditableListElement& list : listElements) {
                hadElements.push_back(HasElement(object.node.child(String(list.field).c_str())));
            }
            Patch(object);
            for (size_t i = 0; i < listElements.size(); ++i) {
                if (hadElements[i]) {
                    continue;
                }
                const String element(listElements[i].element);
                for (pugi::xml_node child : object.node.child(String(listElements[i].field).c_str()).children(kGenericElementName.data())) {
                    child.set_name(element.c_str());
                }
            }
        }

    }  // namespace

    std::expected<ReflectedConfigDocument::Element, String> ReflectedConfigDocument::LoadElement(pugi::xml_node node, const TypeInfo& type) {
        Element element;
        element.node = node;
        element.type = &type;
        element.writtenType = &type;
        element.object = TypeRegistry::GetInstance().Create(type);
        const Vector<FieldRef> fields = TypeRegistry::GetInstance().AllFields(type);
        element.hasEnabledField = eastl::any_of(fields.begin(), fields.end(), [](const FieldRef& field) { return field.field->name == kEnabledField; });
        if (const auto loaded = Load(element, node, &element.enabled); !loaded) {
            return std::unexpected(loaded.error());
        }
        element.writtenEnabled = element.enabled;
        return element;
    }

    std::expected<ReflectedConfigDocument::Element, String> ReflectedConfigDocument::LoadElementOrEmpty(const List& list, pugi::xml_node node, const TypeInfo& type) {
        if (node) {
            return LoadElement(node, type);
        }
        // What an empty node of the type loads as is what a save measures the element against
        pugi::xml_document empty;
        const String elementName(list.elementName);
        pugi::xml_node made = empty.append_child(elementName.c_str());
        SetAttribute(made, kTypeAttribute, type.Name());
        std::expected<Element, String> element = LoadElement(made, type);
        if (element) {
            element->node = {};
            element->writtenType = nullptr;
        }
        return element;
    }

    std::expected<ReflectedConfigDocument, String> ReflectedConfigDocument::Open(StringView stem, pugi::xml_node root, const ContentCookRegistry& registry, const ContentRootRegistry& roots,
                                                                                 const EditableConfigRegistry& editable) {
        StringView rootTypeName;
        MakeRootFunction* makeRoot = nullptr;
        const EditableConfigEntry* editableEntry = nullptr;
        StringView scopeName = stem;
        bool found = false;
        if (const ContentCooker* cooker = registry.Find(stem)) {
            found = true;
            rootTypeName = cooker->rootType;
            makeRoot = cooker->makeRoot;
        } else if (const Optional<ContentDocumentRef> document = roots.FindDocument(stem)) {
            const ContentRootFolder& folder = document->root->types[document->typeIndex];
            found = true;
            rootTypeName = folder.cooker.rootType;
            makeRoot = folder.cooker.makeRoot;
            scopeName = folder.cooker.stem;
            // The object is the one element of the part, not the document element
            const StringView part = PartName(document->root->part);
            if (root) {
                const pugi::xml_node object = root.child(String(part).c_str()).child(String(rootTypeName).c_str());
                if (!object) {
                    return std::unexpected(Format("no <{}> object", part));
                }
                root = object;
            }
        } else {
            // A config no cooker claims: by its stem, else by the name of its document element
            editableEntry = editable.FindByStem(stem);
            if (editableEntry == nullptr && root) {
                editableEntry = editable.FindByRootElement(root.name());
            }
            if (editableEntry != nullptr) {
                found = true;
                rootTypeName = editableEntry->rootType;
                makeRoot = editableEntry->makeRoot;
            }
        }
        if (!found) {
            return std::unexpected(String("no reflected type is registered for this config"));
        }
        if (makeRoot == nullptr) {
            return std::unexpected(String("its reader is written by hand"));
        }
        const TypeRegistry& types = TypeRegistry::GetInstance();
        const TypeInfo* rootType = types.Find(rootTypeName);
        if (rootType == nullptr || rootType->serialize == nullptr || rootType->deserialize == nullptr || rootType->acceptVisitor == nullptr) {
            return std::unexpected(Format("the type '{}' is not reflected in this program", rootTypeName));
        }
        if (!root) {
            return std::unexpected(String("the config has no XML document"));
        }

        ReflectedConfigDocument document;
        document._stem = String(scopeName);
        document._makeRoot = makeRoot;
        if (editableEntry != nullptr) {
            document._listElements = editableEntry->listElements;
        }

        bool hasOwnFields = false;
        for (const FieldRef& ref : types.AllFields(*rootType)) {
            const FieldDesc& field = *ref.field;
            if (IsFactoryList(field)) {
                const TypeInfo* base = types.Find(field.type->element->ObjectHash());
                if (base == nullptr) {
                    return std::unexpected(Format("the base type of the list '{}' is not reflected", field.name));
                }
                document._lists.push_back(List{field.name, field.factoryElementName, base, EditableTypes(*base), {}, root, {}});
                continue;
            }
            Vector<const TypeInfo*> seen;
            if (HoldsPointer(*field.type, seen)) {
                return std::unexpected(Format("the field '{}' holds objects behind pointers", field.name));
            }
            hasOwnFields = true;
        }

        // The root first: the `<context>` its elements' values read is a field of it
        const ValueLinkScope scope(scopeName);
        if (hasOwnFields) {
            Object& object = document._root.emplace(Object{root, rootType, makeRoot(), nullptr, {}});
            if (const auto loaded = LoadRoot(object, document._lists); !loaded) {
                return std::unexpected(loaded.error());
            }
        }

        for (List& list : document._lists) {
            const String listName(list.name);
            const String elementName(list.elementName);
            const pugi::xml_node container = root.child(listName.c_str());
            for (pugi::xml_node node = container.child(elementName.c_str()); node; node = node.next_sibling(elementName.c_str())) {
                const StringView typeName = node.attribute(kTypeAttribute).value();
                const auto type = eastl::find_if(list.types.begin(), list.types.end(), [typeName](const TypeInfo* candidate) { return candidate->Name() == typeName; });
                if (type == list.types.end()) {
                    return std::unexpected(Format("{}[{}]: {}", list.name, list.elements.size(), RefusalOf(typeName, *list.base)));
                }
                std::expected<Element, String> element = LoadElement(node, **type);
                if (!element) {
                    return std::unexpected(Format("{}[{}] ({}): {}", list.name, list.elements.size(), typeName, element.error()));
                }
                element->id = document._nextId++;
                list.elements.push_back(std::move(*element));
            }
        }
        return document;
    }

    std::expected<void, String> ReflectedConfigDocument::DeclareContext() const {
        if (!_root) {
            return {};
        }
        // Those the object holds, not the DOM's: an edit may have changed them since the DOM was written
        return ConfigDeclarations::Declare(RefOf(*_root));
    }

    std::expected<void, String> ReflectedConfigDocument::CheckValues(const FieldDesc& declaration, const TypedRef& replacement) const {
        if (!_root) {
            return {};
        }
        // One scope and the root first, as in `Open`: the read of the root declares what the values after it read
        const ValueLinkScope scope(_stem);
        // The DOM patched, not the objects written anew: a field that was not edited keeps its spelling in the file, and an `expr` that folded into a constant still names
        // its formula there
        pugi::xml_document saved;
        const pugi::xml_node rootNode = saved.append_copy(_root->node);
        PatchCopy(*_root, rootNode);
        ConfigDeclarations::WriteInto(RefOf(*_root), rootNode, &declaration, replacement);
        Object root{rootNode, _root->type, _makeRoot(), nullptr, {}};
        if (auto loaded = LoadRoot(root, _lists); !loaded) {
            return loaded;
        }
        for (const List& list : _lists) {
            const String elementName(list.elementName);
            for (size_t i = 0; i < list.elements.size(); ++i) {
                const Element& element = list.elements[i];
                pugi::xml_document copy;
                const pugi::xml_node node = element.node ? copy.append_copy(element.node) : copy.append_child(elementName.c_str());
                SetAttribute(node, kTypeAttribute, element.type->Name());
                PatchCopy(element, node);
                Object read{node, element.type, TypeRegistry::GetInstance().Create(*element.type), nullptr, {}};
                if (const auto loaded = Load(read, node); !loaded) {
                    return std::unexpected(Format("{}[{}] ({}): {}", list.name, i, element.type->Name(), loaded.error()));
                }
            }
        }
        return {};
    }

    void ReflectedConfigDocument::SetHistory(CommandHistory* history) {
        _history = history;
        if (_history == nullptr) {
            return;
        }
        if (_root) {
            Capture(*_root);
        }
        for (List& list : _lists) {
            for (Element& element : list.elements) {
                Capture(element);
            }
        }
    }

    void ReflectedConfigDocument::Capture(Object& object) {
        object.captured.Capture(RefOf(object), _layouts);
    }

    String ReflectedConfigDocument::NameOf(const ConfigObjectAddress& address) const {
        return address.list ? Format("{}[{}]", _lists[*address.list].name, address.element) : String("the root");
    }

    void ReflectedConfigDocument::RecordFields(Object& object, const ConfigObjectAddress& address, EditStep& step) {
        Vector<ReflectedFieldChange> changes = object.captured.Diff(RefOf(object));
        if (changes.empty()) {
            return;
        }
        Capture(object);
        // Both are of the last object found, and stand only while it is the only one
        step.label = changes.size() == 1 ? Format("Edit {} of {}", changes.front().field->name, NameOf(address)) : Format("Edit {}", NameOf(address));
        step.mergeTarget = address.list ? Format("{}:{}", *address.list, address.element) : String("root");
        step.commands.push_back(MakeUnique<ConfigFieldsCommand>(address, *object.type, eastl::move(changes)));
    }

    void ReflectedConfigDocument::RecordFields() {
        if (_history == nullptr) {
            return;
        }
        EditStep step;
        if (_root) {
            RecordFields(*_root, ConfigObjectAddress{}, step);
        }
        for (size_t list = 0; list < _lists.size(); ++list) {
            for (size_t i = 0; i < _lists[list].elements.size(); ++i) {
                RecordFields(_lists[list].elements[i], ConfigObjectAddress{list, i}, step);
            }
        }
        if (step.commands.empty()) {
            return;
        }
        if (step.commands.size() > 1) {
            step.label = Format("Edit {} objects", step.commands.size());
            step.mergeTarget.clear();
        }
        _history->Push(eastl::move(step));
    }

    void ReflectedConfigDocument::SetEnabled(size_t list, size_t element, bool enabled) {
        // What was edited ahead of this is a step of its own
        RecordFields();
        Element& changed = _lists[list].elements[element];
        if (_history != nullptr && !changed.hasEnabledField && changed.enabled != enabled) {
            const ConfigObjectAddress address{list, element};
            EditStep step{Format("{} {}", enabled ? "Enable" : "Disable", NameOf(address)), {}, {}};
            step.commands.push_back(MakeUnique<ConfigEnabledCommand>(address, *changed.type, enabled));
            _history->Push(eastl::move(step));
        }
        changed.enabled = enabled;
        UpdateDirty();
    }

    std::expected<void, String> ReflectedConfigDocument::ChangeType(size_t list, size_t element, const TypeInfo& type) {
        List& owner = _lists[list];
        Element& old = owner.elements[element];
        if (old.type == &type) {
            return {};
        }
        if (eastl::find(owner.types.begin(), owner.types.end(), &type) == owner.types.end()) {
            return std::unexpected(RefusalOf(type.Name(), *owner.base));
        }
        const ValueLinkScope scope(_stem);
        if (auto declared = DeclareContext(); !declared) {
            return declared;
        }
        std::expected<Element, String> next = LoadElementOrEmpty(owner, old.node, type);
        if (!next) {
            return std::unexpected(next.error());
        }
        next->id = old.id;
        next->writtenType = old.writtenType;
        if (!old.hasEnabledField) {
            next->enabled = old.enabled;
        }
        if (_history != nullptr) {
            // An edit of the old object that nobody noted is a step ahead of this one, whose `Before` then holds it
            RecordFields();
            Capture(*next);
            const ConfigObjectAddress address{list, element};
            EditStep step{Format("Make {} a {}", NameOf(address), type.Name()), {}, {}};
            step.commands.push_back(
                MakeUnique<ConfigTypeCommand>(address, ConfigElementState{old.type, old.enabled, old.captured.Texts()}, ConfigElementState{next->type, next->enabled, next->captured.Texts()}));
            _history->Push(eastl::move(step));
        }
        old = std::move(*next);
        UpdateDirty();
        return {};
    }

    pugi::xml_node ReflectedConfigDocument::MakeNode(List& list, size_t at) {
        const String listName(list.name);
        const String elementName(list.elementName);
        pugi::xml_node container = list.host.child(listName.c_str());
        if (!container) {
            container = list.host.append_child(listName.c_str());
        }
        // Next to the nearest element that has a node, so the others keep their places
        for (size_t before = at; before-- > 0;) {
            if (list.elements[before].node) {
                return container.insert_child_after(elementName.c_str(), list.elements[before].node);
            }
        }
        for (size_t after = at + 1; after < list.elements.size(); ++after) {
            if (list.elements[after].node) {
                return container.insert_child_before(elementName.c_str(), list.elements[after].node);
            }
        }
        return container.append_child(elementName.c_str());
    }

    ReflectedConfigDocument::Element* ReflectedConfigDocument::FindElement(const ConfigObjectAddress& address, const TypeInfo& type) {
        if (!address.list || *address.list >= _lists.size() || address.element >= _lists[*address.list].elements.size()) {
            return nullptr;
        }
        Element& element = _lists[*address.list].elements[address.element];
        return element.type == &type ? &element : nullptr;
    }

    bool ReflectedConfigDocument::ApplyFields(const ConfigFieldsCommand& command, EditSide side) {
        Object* object = nullptr;
        if (command.GetAddress().list) {
            object = FindElement(command.GetAddress(), command.GetType());
        } else if (_root && _root->type == &command.GetType()) {
            object = &*_root;
        }
        if (object == nullptr) {
            return false;
        }
        bool applied = true;
        for (const ReflectedFieldChange& change : command.GetChanges()) {
            // A scope of its own for each field: a `<context>` declares into it, and a `from` still finds the declaration around it
            const ValueLinkScope scope(_stem);
            if (!LoadReflectedField(RefOf(*object), *change.field, side == EditSide::Before ? change.before : change.after)) {
                applied = false;
            }
        }
        Capture(*object);
        return applied;
    }

    bool ReflectedConfigDocument::ApplyEnabled(const ConfigEnabledCommand& command, EditSide side) {
        Element* const element = FindElement(command.GetAddress(), command.GetType());
        if (element == nullptr) {
            return false;
        }
        element->enabled = command.IsEnabled(side);
        return true;
    }

    bool ReflectedConfigDocument::ApplyType(const ConfigTypeCommand& command, EditSide side) {
        const ConfigElementState& wanted = command.GetState(side);
        const ConfigElementState& held = command.GetState(side == EditSide::Before ? EditSide::After : EditSide::Before);
        Element* const element = FindElement(command.GetAddress(), *held.type);
        if (element == nullptr) {
            return false;
        }
        // Read from the DOM as it is now, which a save may have changed: `Apply` writes what differs from that
        std::expected<Element, String> next = LoadElementOrEmpty(_lists[*command.GetAddress().list], element->node, *wanted.type);
        if (!next) {
            LOG_WARNING("[ReflectedConfigDocument] {} cannot become {}: {}", NameOf(command.GetAddress()), wanted.type->Name(), next.error());
            return false;
        }
        for (const ReflectedFieldText& field : wanted.fields) {
            const ValueLinkScope scope(_stem);
            if (!LoadReflectedField(RefOf(*next), *field.field, field.text)) {
                return false;
            }
        }
        next->id = element->id;
        next->writtenType = element->writtenType;
        next->enabled = wanted.enabled;
        Capture(*next);
        *element = std::move(*next);
        return true;
    }

    bool ReflectedConfigDocument::ApplyEdit(const ConfigEditCommand& command, EditSide side) {
        const ValueLinkScope scope(_stem);
        if (const auto declared = DeclareContext(); !declared) {
            LOG_WARNING("[ReflectedConfigDocument] The declarations of '{}' cannot be declared: {}", _stem, declared.error());
            return false;
        }
        bool applied = false;
        switch (command.GetKind()) {
            case ConfigEditKind::Fields:
                applied = ApplyFields(static_cast<const ConfigFieldsCommand&>(command), side);
                break;
            case ConfigEditKind::Enabled:
                applied = ApplyEnabled(static_cast<const ConfigEnabledCommand&>(command), side);
                break;
            case ConfigEditKind::Type:
                applied = ApplyType(static_cast<const ConfigTypeCommand&>(command), side);
                break;
            case ConfigEditKind::List:
                applied = ApplyList(static_cast<const ConfigListCommand&>(command), side);
                break;
            case ConfigEditKind::Text:  // of a config edited as text, which no object stands for
                break;
        }
        UpdateDirty();
        return applied;
    }

    OwnedObject ReflectedConfigDocument::MakeLike(const Object& object) const {
        return _root && &*_root == &object ? _makeRoot() : TypeRegistry::GetInstance().Create(*object.type);
    }

    bool ReflectedConfigDocument::LoadField(const Object& object, const FieldDesc& field, const String& text) {
        const ValueLinkScope scope(_stem);
        if (const auto declared = DeclareContext(); !declared) {
            LOG_WARNING("[ReflectedConfigDocument] The declarations of '{}' cannot be declared: {}", _stem, declared.error());
            return false;
        }
        // A scope of its own: a `<context>` that is the field declares into it
        const ValueLinkScope fieldScope(_stem);
        return LoadReflectedField(RefOf(object), field, text);
    }

    std::expected<void, String> ReflectedConfigDocument::ReadField(const TypedRef& object, const FieldRef& field, IDeserializer& data) const {
        const ValueLinkScope scope(_stem);
        if (auto declared = DeclareContext(); !declared) {
            return declared;
        }
        // A scope of its own, as in `LoadField`
        const ValueLinkScope fieldScope(_stem);
        // `FieldDesc::load` takes the part of the object that declares the field
        field.field->load(static_cast<char*>(object.object) + field.offset - field.field->offset, data);
        data.FinishLoad();
        return {};
    }

    std::expected<ReflectedConfigDocument::Element, String> ReflectedConfigDocument::MakeElement(const List& list, const TypeInfo& type, IDeserializer* data) {
        const ValueLinkScope scope(_stem);
        if (auto declared = DeclareContext(); !declared) {
            return std::unexpected(declared.error());
        }
        std::expected<Element, String> element = LoadElementOrEmpty(list, {}, type);
        if (!element) {
            return element;
        }
        if (data != nullptr) {
            StringView named;
            data->ReadAttributeView(kTypeAttribute, named);
            if (!element->hasEnabledField) {
                data->ReadAttribute(kEnabledAttribute, element->enabled);
            }
            type.deserialize(element->object.Get(), *data);
            data->FinishLoad();
            if (data->HasErrors()) {
                const DeserializeError& error = data->GetErrors().front();
                return std::unexpected(error.path.empty() ? error.errorMessage : Format("{}: {}", error.path, error.errorMessage));
            }
        }
        return element;
    }

    void ReflectedConfigDocument::EraseElement(size_t list, size_t at) {
        List& owner = _lists[list];
        if (owner.elements[at].node) {
            owner.detached.push_back({owner.elements[at].node, owner.elements[at].id});
        }
        owner.elements.erase(owner.elements.begin() + at);
    }

    bool ReflectedConfigDocument::RestoreElement(size_t list, size_t at, uint32_t id, const ConfigElementState& state) {
        List& owner = _lists[list];
        if (at > owner.elements.size() || eastl::find(owner.types.begin(), owner.types.end(), state.type) == owner.types.end()) {
            return false;
        }
        std::expected<Element, String> element = std::unexpected(String());
        // The node of the element is still in the DOM when no save went between: read from it, as a change of type does, so the comments and attributes stay
        const auto taken = eastl::find_if(owner.detached.begin(), owner.detached.end(), [id](const Detached& held) { return held.id == id; });
        const ValueLinkScope scope(_stem);
        if (taken != owner.detached.end()) {
            element = LoadElement(taken->node, *state.type);
            if (element) {
                const StringView written = taken->node.attribute(kTypeAttribute).value();
                const auto named = eastl::find_if(owner.types.begin(), owner.types.end(), [written](const TypeInfo* candidate) { return candidate->Name() == written; });
                element->writtenType = named != owner.types.end() ? *named : nullptr;
            }
        }
        const bool reusesNode = element.has_value();
        if (!element) {
            element = MakeElement(owner, *state.type, nullptr);
        }
        if (!element) {
            LOG_WARNING("[ReflectedConfigDocument] {}[{}] cannot be made again: {}", owner.name, at, element.error());
            return false;
        }
        for (const ReflectedFieldText& field : state.fields) {
            if (!LoadReflectedField(RefOf(*element), *field.field, field.text)) {
                return false;
            }
        }
        element->id = id;
        element->enabled = state.enabled;
        Capture(*element);
        owner.elements.insert(owner.elements.begin() + at, std::move(*element));
        if (reusesNode) {
            owner.detached.erase(taken);
        }
        return true;
    }

    std::expected<void, String> ReflectedConfigDocument::InsertElement(size_t list, size_t at, const TypeInfo& type, IDeserializer* data) {
        List& owner = _lists[list];
        if (at > owner.elements.size()) {
            return std::unexpected(Format("the list '{}' takes a position up to {}", owner.name, owner.elements.size()));
        }
        if (eastl::find(owner.types.begin(), owner.types.end(), &type) == owner.types.end()) {
            return std::unexpected(RefusalOf(type.Name(), *owner.base));
        }
        std::expected<Element, String> element = MakeElement(owner, type, data);
        if (!element) {
            return std::unexpected(element.error());
        }
        // What was edited ahead of this is a step of its own
        RecordFields();
        element->id = _nextId++;
        const uint32_t id = element->id;
        Capture(*element);
        ConfigElementState state{element->type, element->enabled, element->captured.Texts()};
        owner.elements.insert(owner.elements.begin() + at, std::move(*element));
        if (_history != nullptr) {
            const ConfigObjectAddress address{list, at};
            EditStep step{Format("Add {} to {}", type.Name(), owner.name), {}, {}};
            step.commands.push_back(MakeUnique<ConfigListCommand>(address, id, std::move(state), true));
            _history->Push(eastl::move(step));
        }
        UpdateDirty();
        return {};
    }

    void ReflectedConfigDocument::RemoveElement(size_t list, size_t at) {
        List& owner = _lists[list];
        if (at >= owner.elements.size()) {
            return;
        }
        RecordFields();
        if (_history != nullptr) {
            const Element& element = owner.elements[at];
            const ConfigObjectAddress address{list, at};
            EditStep step{Format("Remove {}", NameOf(address)), {}, {}};
            step.commands.push_back(MakeUnique<ConfigListCommand>(address, element.id, ConfigElementState{element.type, element.enabled, element.captured.Texts()}, false));
            _history->Push(eastl::move(step));
        }
        EraseElement(list, at);
        UpdateDirty();
    }

    bool ReflectedConfigDocument::ApplyList(const ConfigListCommand& command, EditSide side) {
        const ConfigObjectAddress& address = command.GetAddress();
        if (!address.list || *address.list >= _lists.size()) {
            return false;
        }
        if (command.Holds(side)) {
            return RestoreElement(*address.list, address.element, command.GetElementId(), command.GetElement());
        }
        if (FindElement(address, *command.GetElement().type) == nullptr) {
            return false;
        }
        EraseElement(*address.list, address.element);
        return true;
    }

    void ReflectedConfigDocument::NoteChange() {
        RecordFields();
        UpdateDirty();
    }

    void ReflectedConfigDocument::UpdateDirty() {
        _dirty = (_root && DiffersFromLoad(*_root)) || eastl::any_of(_lists.begin(), _lists.end(), [](const List& list) {
                     // A taken-out element's node is still in the DOM until Save, so a list with one differs; a new element differs through IsChanged (it was never written)
                     return !list.detached.empty() || eastl::any_of(list.elements.begin(), list.elements.end(), &IsChanged);
                 });
    }

    void ReflectedConfigDocument::Apply() {
        if (_root) {
            PatchRoot(*_root, _listElements);
        }
        for (List& list : _lists) {
            for (const Detached& taken : list.detached) {
                taken.node.parent().remove_child(taken.node);
            }
            list.detached.clear();
            for (size_t i = 0; i < list.elements.size(); ++i) {
                Element& element = list.elements[i];
                if (!element.node) {
                    element.node = MakeNode(list, i);
                }
                if (element.type != element.writtenType) {
                    SetAttribute(element.node, kTypeAttribute, element.type->Name());
                    element.writtenType = element.type;
                }
                if (!element.hasEnabledField && element.enabled != element.writtenEnabled) {
                    SetAttribute(element.node, kEnabledAttribute, element.enabled ? "true" : "false");
                    element.writtenEnabled = element.enabled;
                }
                Patch(element);
            }
        }
        _dirty = false;
    }

}  // namespace BECore
