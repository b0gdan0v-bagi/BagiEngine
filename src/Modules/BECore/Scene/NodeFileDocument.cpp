#include "NodeFileDocument.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Edit/SceneEditCommands.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlPutNew.h>
#include <BECore/Scene/SceneControlPutRules.h>
#include <BECore/Scene/SceneElementPatch.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/Widgets/ContentSnapshot.h>
#include <BECore/Widgets/EditorDocumentRows.h>

namespace BECore {

    namespace {

        constexpr StringView kTypeKey = "type";
        constexpr StringView kNameKey = "name";
        constexpr StringView kLayerKey = "layer";

        constexpr const char* kRewrittenNote = "the node was rewritten whole: its element in the file cannot be edited to load as the document does";

        /// The normal form of @p node, the node of a node file whose chain is @p chain: the instances below it as `<node ref>`, in @p lost those it cannot keep so
        String FormOf(const SceneNode& node, NodeFileLoaderRef loader, NodeFileChain chain, Vector<LostNodeLink>& lost) {
            pugi::xml_document document;
            AppendInlineNodeElement(document, node, loader, chain, lost);
            return XmlFieldDiff::CompactText(document.document_element());
        }

        std::unexpected<ControlError> NotEditable(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, std::move(message)));
        }

        std::unexpected<ControlError> NodeListsNotEditable() {
            return NotEditable("without a 'component' the lists of a node file are the node's `components` and `children`: the path of another list needs the 'component' it is in");
        }

        /// A refusal of a read of the client's value is `invalid_params`, as it is for the other documents
        ControlError AsInvalidParams(ControlError error) {
            if (error.code == SceneControlErrors::kBadSnapshot) {
                error.code = String(ControlErrors::kInvalidParams);
            }
            return error;
        }

        std::expected<PropertyPath, ControlError> ParsePath(StringView text) {
            std::expected<PropertyPath, PathError> path = ParsePropertyPath(text);
            if (!path) {
                return RefuseProperty(path.error().code, path.error().message);
            }
            return std::move(*path);
        }

        /// Whether the UI components of @p element hold one of the class @p typeName: an element holds one of each
        bool HoldsPart(const UIElement& element, StringView typeName) {
            return eastl::any_of(element.components.begin(), element.components.end(), [&](const IntrusivePtr<UIComponent>& part) { return part && part->GetTypeMeta().typeName == typeName; });
        }

        /**
         * Replaces the field of @p component that @p path names, whole, by @p value; false when the component holds that already. A refused call changes nothing
         *
         * The value is read into a new component of the class, strictly, as the entry of a put of the scene is, and only the field is taken from it: the
         * rules of a write (a `readonly` or `hidden` value) are those of RequireWritable().
         */
        std::expected<bool, ControlError> PutField(IComponent& component, StringView path, JsonView value) {
            const std::expected<PropertyPath, ControlError> parsed = ParsePath(path);
            if (!parsed) {
                return std::unexpected(parsed.error());
            }
            if (parsed->segments.size() != 1 || parsed->segments.front().kind != PathSegmentKind::Field) {
                return RefuseProperty(PropertyErrorCode::type_mismatch,
                                      Format("'{}': an object or a list is put at a field of the component: put that field whole, or write the leaves below it", path));
            }
            const StringView name(parsed->segments.front().text);
            if (name == kTypeKey || name == IComponent::kEnabledFieldName) {
                return RefuseProperty(PropertyErrorCode::type_mismatch, Format("'{}' takes a single value", name));
            }
            const TypedRef live = TypedRef::Of(component);
            const Vector<FieldRef> fields = TypeRegistry::GetInstance().AllFields(*live.type);
            const auto field = eastl::find_if(fields.begin(), fields.end(), [&](const FieldRef& ref) { return ref.field->name == name && ref.field->save != nullptr && ref.field->load != nullptr; });
            if (field == fields.end()) {
                return RefuseProperty(PropertyErrorCode::not_found, Format("'{}': {} has no field '{}'", path, component.GetTypeMeta().typeName, name));
            }
            const String wrapped = Format(R"({{"{}":{}}})", name, value.Raw());
            JsonTape tape;
            if (!tape.Parse(wrapped)) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}': the value is no JSON", path)));
            }
            const auto made = LoadNewComponent(component.GetTypeMeta(), JsonView(tape, 0), path, PoolNameMode::Intern);
            if (!made) {
                return std::unexpected(AsInvalidParams(made.error()));
            }
            const TypedRef fresh = TypedRef::Of(**made);
            const String now = SaveReflectedField(live, *field);
            const IntrusivePtr<IComponent> held = AbstractFactory<IComponent>::GetInstance().Create(component.GetTypeMeta());
            const ControlError unwritable = MakeControlError(ControlErrors::kInvalidParams, Format("'{}': the value cannot be written", path));
            // Compared load with load, as `scene_put` does: what a live component lists only because of its other fields is no value of this one
            if (!held || !LoadReflectedField(TypedRef::Of(*held), *field->field, now)) {
                return std::unexpected(unwritable);
            }
            if (const auto writable = RequireWritable(*field->field, TypedRef::Of(*held), fresh, component.GetTypeMeta().typeName); !writable) {
                return std::unexpected(writable.error());
            }
            const String wanted = SaveReflectedField(fresh, *field);
            if (wanted == now) {
                return false;
            }
            if (!LoadReflectedField(live, *field->field, wanted)) {
                return std::unexpected(unwritable);
            }
            return true;
        }

        /// The @p index-th (from 0) @p element child of @p list; null when there are not that many
        pugi::xml_node NthElement(pugi::xml_node list, StringView element, size_t index) {
            for (pugi::xml_node child = list.child(element.data()); child; child = child.next_sibling(element.data())) {
                if (index-- == 0) {
                    return child;
                }
            }
            return {};
        }

        size_t CountElements(pugi::xml_node list, StringView element) {
            size_t count = 0;
            for (pugi::xml_node child = list.child(element.data()); child; child = child.next_sibling(element.data())) {
                ++count;
            }
            return count;
        }

        /// What a splice of the shape of a node refused, with the code a client is told: ChangeForm() answers `not_editable` for what the splice itself says
        struct ShapeRefusal {
            Optional<ControlError> error;

            std::unexpected<String> Refuse(PropertyErrorCode code, String message) {
                error = MakePropertyControlError({code, std::move(message)});
                return std::unexpected(String("refused"));
            }
        };

        /// A new component of the class that @p entry names, an object with its `type`, as a load makes one and initialised as a scene does before it is written
        std::expected<IntrusivePtr<IComponent>, ControlError> MakeNewComponent(JsonView entry, StringView path) {
            String type;
            const Optional<JsonView> member = entry.IsObject() ? entry.Find(kTypeKey) : Optional<JsonView>{};
            if (!member || !member->ReadText(type) || type.empty()) {
                return RefuseProperty(PropertyErrorCode::type_mismatch, Format("{}: a component is an object with the class in its 'type'", path));
            }
            const ClassMeta* const meta = AbstractFactory<IComponent>::GetInstance().FindMeta(type);
            if (meta == nullptr) {
                return RefuseProperty(PropertyErrorCode::unknown_type, Format("{}: there is no component type '{}'", path, ShownClientText(type)));
            }
            auto made = LoadNewComponent(*meta, entry, path, PoolNameMode::Intern);
            if (!made) {
                return std::unexpected(AsInvalidParams(made.error()));
            }
            (*made)->Initialize();
            return made;
        }

        /// A new plain child from @p entry: `name` (required), `layer`, `type` (a class of the node factory) and `components`; nothing nests, a further call adds the grandchild
        std::expected<IntrusivePtr<SceneNode>, ControlError> MakeNewChild(JsonView entry) {
            if (!entry.IsObject()) {
                return RefuseInvalidParams("'value' is the new node: an object with its 'name'");
            }
            if (entry.Find(kChildrenElementName)) {
                return RefuseInvalidParams("'value' holds no 'children': add them with a further call at the new node");
            }
            String name;
            if (const Optional<JsonView> member = entry.Find(kNameKey); !member || !member->ReadText(name)) {
                return RefuseInvalidParams("'value' needs the 'name' of the new node, a string");
            }
            if (const auto fits = CheckClientNodeName(name); !fits) {
                return RefuseInvalidParams(Format("'value': a name {}", StringView(fits.error())));
            }
            if (const Optional<JsonView> source = entry.Find(kNodeSourceAttribute); source && !source->TextEquals("")) {
                return RefuseInvalidParams("'value': a new node takes no source");
            }
            String type(SceneNode::GetStaticTypeName().data(), SceneNode::GetStaticTypeName().size());
            if (const Optional<JsonView> member = entry.Find(kTypeKey); member && !member->ReadText(type)) {
                return RefuseInvalidParams("'value': the 'type' is a string");
            }
            const ClassMeta* const meta = AbstractFactory<SceneNode>::GetInstance().FindMeta(type);
            if (meta == nullptr) {
                return RefuseProperty(PropertyErrorCode::unknown_type, Format("'value': there is no node type '{}'", ShownClientText(type)));
            }
            auto node = LoadNewNode(*meta, entry, "value", PoolNameMode::Intern);
            if (!node) {
                return std::unexpected(AsInvalidParams(node.error()));
            }
            const auto pooled = RequireClientName(name, /*authoring=*/true);
            if (!pooled) {
                return std::unexpected(pooled.error());
            }
            (*node)->SetName(*pooled);
            if (const Optional<JsonView> member = entry.Find(kLayerKey)) {
                const Optional<int64_t> layer = member->AsInt64();
                if (!layer || *layer < std::numeric_limits<int32_t>::min() || *layer > std::numeric_limits<int32_t>::max()) {
                    return RefuseInvalidParams("'value': a layer is an integer of 32 bits");
                }
                (*node)->SetLayer(static_cast<int32_t>(*layer));
            }
            if (const Optional<JsonView> components = entry.Find(kComponentsElementName)) {
                if (!components->IsArray()) {
                    return RefuseInvalidParams("'value': the 'components' are an array");
                }
                size_t index = 0;
                for (const JsonView item : components->Items()) {
                    auto component = MakeNewComponent(item, Format("value.components[{}]", index++));
                    if (!component) {
                        return std::unexpected(component.error());
                    }
                    if (!(*node)->AppendLoadedComponent(std::move(*component))) {
                        return RefuseProperty(PropertyErrorCode::component_exists, Format("'value': the node holds a component of one class once (components[{}])", index - 1));
                    }
                }
            }
            return node;
        }

        /// The entry of a new element of a list of classes as JSON: @p element with @p type as its `type`, or an entry of that `type` alone when there is none
        std::expected<String, ControlError> TypedEntry(Optional<JsonView> element, StringView type) {
            if (element) {
                return ElementOfType(*element, type);
            }
            String made;
            JsonWriter writer(made);
            writer.BeginObject();
            writer.Member("type", type);
            writer.EndObject();
            return made;
        }

        std::expected<ListEditResult, ControlError> InsertComponentEntry(NodeFileDocument& document, const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) {
            const std::expected<String, ControlError> given = TypedEntry(element, type);
            if (!given) {
                return std::unexpected(given.error());
            }
            JsonTape tape;
            if (!tape.Parse(StringView(*given))) {
                return RefuseInvalidParams("'value' is no JSON");
            }
            const auto component = MakeNewComponent(JsonView(tape, 0), address.path);
            if (!component) {
                return std::unexpected(component.error());
            }
            const StringView name = (*component)->GetTypeMeta().typeName;
            ShapeRefusal refusal;
            size_t size = 0;
            size_t position = 0;
            const auto changed = document.ChangeForm(
                address,
                [&](NodeFormEdit& edit) -> StructureEdit {
                    size = CountElements(edit.node.child(kComponentsElementName.data()), kComponentElementName);
                    if (at && *at > size) {
                        return refusal.Refuse(PropertyErrorCode::out_of_range, Format("the list 'components' takes a position up to {}", size));
                    }
                    position = at.value_or(size);
                    if (!(*component)->AllowsSeveral() && FindComponentElement(edit.node, name, 0)) {
                        return refusal.Refuse(PropertyErrorCode::component_exists, Format("the node holds a component of the class '{}' already", name));
                    }
                    return InsertComponent(edit.node, **component, position);
                },
                Format("Insert component {}", name));
            if (!changed) {
                return std::unexpected(refusal.error ? std::move(*refusal.error) : changed.error());
            }
            return ListEditResult{position, size + 1};
        }

        std::expected<ListEditResult, ControlError> InsertChildEntry(NodeFileDocument& document, const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) {
            if (!element) {
                return RefuseInvalidParams("a new child is given as 'value': an object with its 'name'");
            }
            const std::expected<String, ControlError> given = ElementOfType(*element, type);
            if (!given) {
                return std::unexpected(given.error());
            }
            JsonTape tape;
            if (!tape.Parse(StringView(*given))) {
                return RefuseInvalidParams("'value' is no JSON");
            }
            const auto child = MakeNewChild(JsonView(tape, 0));
            if (!child) {
                return std::unexpected(child.error());
            }
            ShapeRefusal refusal;
            size_t size = 0;
            size_t position = 0;
            const auto changed = document.ChangeForm(
                address,
                [&](NodeFormEdit& edit) -> StructureEdit {
                    size = CountElements(edit.node.child(kChildrenElementName.data()), kNodeElementName);
                    if (at && *at > size) {
                        return refusal.Refuse(PropertyErrorCode::out_of_range, Format("the list 'children' takes a position up to {}", size));
                    }
                    position = at.value_or(size);
                    return InsertChild(edit.node, **child, position, edit.loader, edit.chain);
                },
                Format("Insert child {}", (*child)->GetName().ToStringView()));
            if (!changed) {
                return std::unexpected(refusal.error ? std::move(*refusal.error) : changed.error());
            }
            return ListEditResult{position, size + 1};
        }

        std::expected<ListEditResult, ControlError> RemoveEntry(NodeFileDocument& document, const ContentAddress& address, size_t at, bool components) {
            const StringView list = components ? kComponentsElementName : kChildrenElementName;
            ShapeRefusal refusal;
            size_t size = 0;
            const auto changed = document.ChangeForm(
                address,
                [&](NodeFormEdit& edit) -> StructureEdit {
                    const pugi::xml_node holder = edit.node.child(list.data());
                    const StringView elementName = components ? kComponentElementName : kNodeElementName;
                    size = CountElements(holder, elementName);
                    const pugi::xml_node entry = NthElement(holder, elementName, at);
                    if (!entry) {
                        return refusal.Refuse(PropertyErrorCode::out_of_range, Format("the list '{}' holds {} entries", list, size));
                    }
                    if (components) {
                        const StringView type = entry.attribute(kComponentTypeAttribute.data()).value();
                        size_t ordinal = 0;
                        for (pugi::xml_node before = holder.child(kComponentElementName.data()); before != entry; before = before.next_sibling(kComponentElementName.data())) {
                            ordinal += StringView(before.attribute(kComponentTypeAttribute.data()).value()) == type ? 1 : 0;
                        }
                        return RemoveComponent(edit.node, type, ordinal);
                    }
                    const StringView name = entry.attribute(kNameKey.data()).value();
                    if (name.empty()) {
                        return std::unexpected(String("the entry has no name to take it out by: edit the file"));
                    }
                    size_t ordinal = 0;
                    for (pugi::xml_node before = holder.child(kNodeElementName.data()); before != entry; before = before.next_sibling(kNodeElementName.data())) {
                        ordinal += StringView(before.attribute(kNameKey.data()).value()) == name ? 1 : 0;
                    }
                    return RemoveChild(edit.node, name, ordinal);
                },
                Format("Remove from {} at {}", list, at));
            if (!changed) {
                return std::unexpected(refusal.error ? std::move(*refusal.error) : changed.error());
            }
            return ListEditResult{at, size - 1};
        }

    }  // namespace

    String NodeFileDocument::LogName() const {
        return Format("Node file '{}'", _ref.ToStringView());
    }

    String NodeFileDocument::ClientName() const {
        return Format("the node file '{}'", _ref.ToStringView());
    }

    std::expected<Path, String> NodeFileDocument::FindFile() const {
        return FindEditableNodeFile(GetFileSystem(), _ref.ToStringView());
    }

    std::expected<String, String> NodeFileDocument::LoadForm(pugi::xml_node root, StringView /*text*/) const {
        if (const auto checked = CheckNodeFileRoot(root, Format("{}/{}{}", kNodeFilesMountPoint, _ref.ToStringView(), kNodeFileExtension)); !checked) {
            return std::unexpected(checked.error());
        }
        return FormOfElement(root);
    }

    String NodeFileDocument::FormOfElement(pugi::xml_node element) const {
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        Vector<String> dropped;
        const IntrusivePtr<SceneNode> node = LoadFileNode(element, files, _chain, LogName(), &dropped);
        for (const String& message : dropped) {
            LOG_ERROR("{}: {}", LogName(), message);
        }
        Vector<LostNodeLink> unheard;
        return FormOf(*node, files, _chain, unheard);
    }

    std::expected<String, String> NodeFileDocument::ReadDependencies(StringView text) {
        XmlDocument document;
        if (!document.LoadFromString(text)) {
            return String();  // the read of the file says why
        }
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        String read;
        const auto recorded = [&files, &read](StringView ref, pugi::xml_document& out, String& error) {
            const bool loaded = files(ref, out, error);
            read += Format("{}\n{}\n", ref, loaded ? XmlFieldDiff::CompactText(out.document_element()) : error);
            return loaded;
        };
        pugi::xml_document copy;
        NodeExpansion nested = ExpandChildReferences(copy.append_copy(document.GetRoot().GetPugiNode()), recorded, _chain);
        // A patch cannot find an instance that does not load: it would append what was edited beside the reference that is there
        for (const String& message : nested.errors) {
            if (HasUnsavedEdits() && eastl::find(_dropped.begin(), _dropped.end(), message) == _dropped.end()) {
                return std::unexpected(Format("{}; the unsaved edits wait until it loads again", message));
            }
        }
        _dropped = std::move(nested.errors);
        _cutByLimit = nested.cutByLimit;
        _lostByRewrite.clear();
        const auto written = eastl::find_if(nested.unloaded.begin(), nested.unloaded.end(), [](const UnloadedReference& reference) { return reference.inText; });
        if (written != nested.unloaded.end()) {
            _lostByRewrite = Format("node reference '{}' did not load, and a whole rewrite of the node would remove it: {}", written->ref, written->reason);
        }
        return read;
    }

    Vector<String> NodeFileDocument::FindSaveProblems() const {
        // A patch keeps a reference that was refused, but an override made below a cut would remove for good what the cut left out
        Vector<String> problems;
        if (_cutByLimit) {
            problems.push_back(String("what it nests is past a size or nesting limit, which a save could drop: the log says what"));
        }
        return problems;
    }

    void NodeFileDocument::PatchRoot(pugi::xml_node root, StringView current, StringView base) {
        pugi::xml_document currentForm;
        pugi::xml_document baseForm;
        ParseForm(currentForm, current);
        ParseForm(baseForm, base);
        const String what = LogName();
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        PatchNodeElement(root, currentForm.document_element(), baseForm.document_element(), [&](pugi::xml_node fileNode, pugi::xml_node out) {
            const IntrusivePtr<SceneNode> node = LoadFileNode(fileNode, files, _chain, what);
            if (!node) {
                return false;
            }
            Vector<LostNodeLink> unheard;
            AppendChildNodeElement(out, *node, files, _chain, unheard);
            return true;
        });
    }

    Optional<String> NodeFileDocument::RewriteRoot(pugi::xml_node root, StringView form) {
        if (!_lostByRewrite.empty()) {
            return {};
        }
        pugi::xml_document parsed;
        ParseForm(parsed, form);
        pugi::xml_node parent = root.parent();
        pugi::xml_node whole = parent.insert_copy_before(parsed.document_element(), root);
        // The form holds no content version, which is the file's
        if (const pugi::xml_attribute version = root.attribute(kContentVersionAttribute.data())) {
            whole.append_copy(version);
        }
        parent.remove_child(root);
        return String(kRewrittenNote);
    }

    String NodeFileDocument::DescribeRewriteRefusal() const {
        return _lostByRewrite;
    }

    String NodeFileDocument::TakeInChange(pugi::xml_node root, StringView current, StringView base, const String& /*loaded*/) {
        // Another writer changed the file: the unsaved edits move onto its node
        PatchRoot(root, current, base);
        return FormOfElement(root);
    }

    void NodeFileDocument::AppendSaveNotes(Vector<String>& notes) {
        CoreManager::GetNodeFileSync().Request();
        // The sync takes the change into what was made through the images, in any state of the session; a build without the editor makes its scenes past them
        if (CoreManager::GetPlaySession().IsEditing() || CoreManager::GetNodeFileImages().Holds(_ref.ToStringView())) {
            return;  // the instances take the change in the next frame
        }
        if (const size_t instances = _countInstances ? _countInstances(_ref) : 0; instances > 0) {
            notes.push_back(Format("the active scene holds {} instance(s) of the node file: they keep the old values until the scene is loaded again", instances));
        }
    }

    std::expected<NodeFileDocument::Loaded, ControlError> NodeFileDocument::Load(const ContentAddress& address) {
        if (address.node && address.node->id != 0) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "a node of a node file is named by its path below the file's node: it has no id"));
        }
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        pugi::xml_document form;
        ParseForm(form, GetForm());
        Loaded loaded;
        loaded.root = LoadFileNode(form.document_element(), MakeFileSystemNodeLoader(GetFileSystem()), _chain, LogName());
        auto at = RequireDocumentTarget(*loaded.root, address, "node file", _ref.ToStringView());
        if (!at) {
            return std::unexpected(std::move(at.error()));
        }
        loaded.at = std::move(*at);
        return loaded;
    }

    EditorDocumentState NodeFileDocument::GetInfo() const {
        EditorDocumentState state = MakeNodeFileDocument(GetFileSystem(), _ref);
        state.dirty = HasUnsavedEdits();
        return state;
    }

    std::expected<PropertyValue, ControlError> NodeFileDocument::Get(const ContentAddress& address) {
        const auto loaded = Load(address);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        return ReadDocumentValue(loaded->at, address.path);
    }

    std::expected<void, ControlError> NodeFileDocument::Set(const ContentAddress& address, const PropertyValue& value) {
        const ContentWrite write{address.path, value};
        return WriteLeaves(address, Span<const ContentWrite>(&write, 1), Format("Set {}", address.path));
    }

    std::expected<void, ControlError> NodeFileDocument::SetMany(const ContentAddress& where, Span<const ContentWrite> writes) {
        return WriteLeaves(where, writes, Format("Set {} values", writes.size()));
    }

    std::expected<bool, ControlError> NodeFileDocument::Put(const ContentAddress& address, JsonView value) {
        const auto loaded = Load(address);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        const String held(GetForm());
        if (const Optional<PropertyValue> leaf = ScalarPropertyValue(value); leaf && ReadDocumentValue(loaded->at, address.path)) {
            if (auto written = Set(address, *leaf); !written) {
                return std::unexpected(std::move(written.error()));
            }
            return GetForm() != held;
        }
        if (loaded->at.component == nullptr) {
            return NotEditable(
                Format("{}: without a 'component' only the `layer` of a node is put: add and take out its `components` and `children` with doc_list_insert and doc_list_remove", ClientName()));
        }
        const std::expected<bool, ControlError> put = PutField(*loaded->at.component, address.path, value);
        if (!put || !*put) {
            return put;
        }
        if (auto kept = CommitLoaded(*loaded, Format("Put {}", address.path), /*mustLoadAsWritten=*/true); !kept) {
            return std::unexpected(std::move(kept.error()));
        }
        return GetForm() != held;
    }

    std::expected<ListEditResult, ControlError> NodeFileDocument::ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) {
        if (!address.component) {
            if (address.path == kComponentsElementName) {
                return InsertComponentEntry(*this, address, at, type, element);
            }
            return address.path == kChildrenElementName ? InsertChildEntry(*this, address, at, type, element) : NodeListsNotEditable();
        }
        const auto loaded = Load(address);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        IComponent& component = *loaded->at.component;
        const std::expected<PropertyPath, ControlError> parsed = ParsePath(address.path);
        if (!parsed) {
            return std::unexpected(parsed.error());
        }
        String given;
        if (element) {
            const std::expected<String, ControlError> typed = ElementOfType(*element, type);
            if (!typed) {
                return std::unexpected(typed.error());
            }
            given = *typed;
        }
        // A UI component of an element is one of each class: a second would be dropped by the next load
        if (UICanvasComponent* const canvas = component.Cast<UICanvasComponent>(); canvas != nullptr && IsCanvasTreeList(*parsed) && parsed->segments.back().text == kComponentsElementName) {
            StringView added = type;
            JsonTape tape;
            String own;
            if (element && tape.Parse(given)) {
                if (const Optional<JsonView> member = JsonView(tape, 0).Find(kTypeKey); member && member->ReadText(own)) {
                    added = own;
                }
            }
            const UIElement* const owner = FindCanvasListOwner(*canvas, *parsed);
            if (owner != nullptr && HoldsPart(*owner, added)) {
                return RefuseProperty(PropertyErrorCode::component_exists, Format("path '{}': the element holds a component of that class already", address.path));
            }
        }
        std::expected<ListEditResult, PropertyError> inserted;
        if (element) {
            JsonDeserializer reader;
            SetUpClientReader(reader);
            if (!reader.Load(StringView(given))) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}': 'value' does not parse", address.path)));
            }
            inserted = InsertLoadedListElement(TypedRef::Of(component), address.path, at, reader);
            reader.FinishLoad();
            // The refusal of the list comes first: a list that takes no data reads none of the keys. What the load reports refuses the edit too
            if (inserted && reader.HasErrors()) {
                return std::unexpected(UnreadValueError(address.path, reader));
            }
        } else {
            inserted = InsertListElement(TypedRef::Of(component), address.path, at, type);
        }
        if (!inserted) {
            return std::unexpected(MakePropertyControlError(inserted.error()));
        }
        if (auto kept = CommitLoaded(*loaded, Format("Insert into {}", address.path), /*mustLoadAsWritten=*/true); !kept) {
            return std::unexpected(std::move(kept.error()));
        }
        return *inserted;
    }

    std::expected<ListEditResult, ControlError> NodeFileDocument::ListRemove(const ContentAddress& address, size_t at) {
        if (!address.component) {
            if (address.path == kComponentsElementName || address.path == kChildrenElementName) {
                return RemoveEntry(*this, address, at, address.path == kComponentsElementName);
            }
            return NodeListsNotEditable();
        }
        const auto loaded = Load(address);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        const std::expected<ListEditResult, PropertyError> removed = RemoveListElement(TypedRef::Of(*loaded->at.component), address.path, at);
        if (!removed) {
            return std::unexpected(MakePropertyControlError(removed.error()));
        }
        if (auto kept = CommitLoaded(*loaded, Format("Remove from {}", address.path), /*mustLoadAsWritten=*/true); !kept) {
            return std::unexpected(std::move(kept.error()));
        }
        return *removed;
    }

    std::expected<void, ControlError> NodeFileDocument::WriteLeaves(const ContentAddress& where, Span<const ContentWrite> writes, StringView label) {
        const auto loaded = Load(where);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        const auto setLayer = [](SceneNode& node, int32_t layer) { node.SetLayer(layer); };
        for (const ContentWrite& write : writes) {
            // No OnPropertyWritten: the component is attached to nothing. The documents are the editor's, so a new name is content
            if (auto written = WriteDocumentValue(loaded->at, write.path, write.value, /*authoring=*/true, setLayer); !written) {
                return written;
            }
        }
        return CommitLoaded(*loaded, label, /*mustLoadAsWritten=*/false);
    }

    std::expected<void, ControlError> NodeFileDocument::CommitLoaded(const Loaded& loaded, StringView label, bool mustLoadAsWritten) {
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        Vector<LostNodeLink> lost;
        const String changed = FormOf(*loaded.root, files, _chain, lost);
        if (!lost.empty()) {
            return std::unexpected(
                MakePropertyControlError({PropertyErrorCode::read_only, Format("the nested instance '{}' cannot hold this as an override of its <node ref>: {}. Edit its node file instead",
                                                                               lost.front().node->GetName().CStr(), lost.front().reason)}));
        }
        // Loaded once more: what is kept is what a load of it gives, so that a save finds the file to load as the document does
        pugi::xml_document form;
        ParseForm(form, changed);
        String kept = FormOfElement(form.document_element());
        if (mustLoadAsWritten && kept != changed) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("{}: the node file does not load as it would be written with this change", ClientName())));
        }
        Commit(std::move(kept), label);
        return {};
    }

    std::expected<pugi::xml_node, ControlError> NodeFileDocument::FindFormNode(pugi::xml_node form, StringView path) const {
        const auto refuseInstance = [&](StringView name) {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("{}: the node '{}' is an instance of another node file: change it in that file", ClientName(), name)));
        };
        const auto segments = SplitSceneNodePath(path);
        if (!segments) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'node': {}", segments.error())));
        }
        pugi::xml_node node = form;
        for (const SceneNodePathSegment& segment : *segments) {
            uint32_t left = segment.sibling;
            pugi::xml_node found;
            for (pugi::xml_node child = node.child(kChildrenElementName.data()).child(kNodeElementName.data()); child && !found; child = child.next_sibling(kNodeElementName.data())) {
                if (StringView{child.attribute("name").value()} == StringView(segment.name) && left-- == 0) {
                    found = child;
                }
            }
            if (!found) {
                return std::unexpected(MakeControlError(SceneControlErrors::kNodeNotFound, Format("there is no node '{}' in {}", ShownClientText(path), ClientName())));
            }
            if (found.attribute(kNodeRefAttribute.data())) {
                return refuseInstance(segment.name);
            }
            node = found;
        }
        return node;
    }

    std::expected<void, ControlError> NodeFileDocument::ChangeForm(const ContentAddress& where, FunctionRef<StructureEdit(NodeFormEdit&)> change, StringView label) {
        if (where.node && where.node->id != 0) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "a node of a node file is named by its path below the file's node: it has no id"));
        }
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        pugi::xml_document form;
        ParseForm(form, GetForm());
        const std::expected<pugi::xml_node, ControlError> element = where.node ? FindFormNode(form.document_element(), where.node->path) : form.document_element();
        if (!element) {
            return std::unexpected(element.error());
        }
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        NodeFormEdit edit{*element, files, _chain};
        if (const StructureEdit changed = change(edit); !changed) {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("{} cannot be changed: {}", ClientName(), changed.error())));
        }
        // What is kept is what a load of the splice gives, which must be the splice: a component that does not load would come back as another one
        const String spliced = XmlFieldDiff::CompactText(form.document_element());
        pugi::xml_document again;
        ParseForm(again, spliced);
        String loaded = FormOfElement(again.document_element());
        if (loaded != spliced) {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("{} cannot be changed: the node file would not load as it was written", ClientName())));
        }
        Commit(std::move(loaded), label);
        return {};
    }

    IntrusivePtr<SceneNode> NodeFileDocument::MakeView() const {
        if (GetForm().empty()) {
            return {};
        }
        pugi::xml_document form;
        ParseForm(form, GetForm());
        return LoadFileNode(form.document_element(), MakeFileSystemNodeLoader(GetFileSystem()), _chain, LogName());
    }

    std::expected<void, ControlError> NodeFileDocument::Validate(const ContentCheckSources& sources, ContentFindings& findings) {
        // The text a save leaves, not the normal form: that holds nothing a load of the file drops or does not know
        const std::expected<String, ControlError> text = DryRunSave(findings);
        if (!text) {
            return std::unexpected(text.error());
        }
        ValidateNodeFileContent(_ref, StringView(*text), sources, findings);
        return {};
    }

    std::expected<void, ControlError> NodeFileDocument::WriteSnapshot(const ContentAddress& address, JsonWriter& writer) {
        const auto loaded = Load(address);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        return WriteDocumentSnapshot(loaded->at, address.path, writer);
    }

}  // namespace BECore
