#include "SceneNodeInstance.h"

#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Overrides/NodeOverrideDiff.h>

namespace BECore {

    namespace {

        constexpr StringView kNodeNameAttribute = "name";

        /// What a node or a component serializes to: its type and the XML of its fields
        struct SerializedFields {
            String type;
            pugi::xml_document document;

            /// The element that holds the attributes and child elements of the fields
            pugi::xml_node Root() const {
                return document.document_element();
            }
        };

        /// Writes a node without its two tree lists, which AppendNodeElement writes in a shape of its own: no subtree is serialized once per node above it
        class NodeFieldsSerializer final : public XmlSerializer {
        public:
            bool BeginArray(StringView name, StringView elementName, size_t& count) override {
                if (IsAtRoot() && (name == kComponentsElementName || name == kChildrenElementName)) {
                    return false;
                }
                return XmlSerializer::BeginArray(name, elementName, count);
            }
        };

        void SerializeFields(const IComponent& component, SerializedFields& out) {
            out.type = component.GetTypeMeta().typeName.data();
            XmlSerializer serializer;
            component.Serialize(serializer);
            out.document.append_copy(serializer.GetRootNode());
        }

        /// The own fields of @p node: what its `Serialize` writes but the tree lists and `sourceRef` (a node file link is not part of the node's data)
        void SerializeFields(const SceneNode& node, SerializedFields& out) {
            out.type = node.GetTypeMeta().typeName.data();
            NodeFieldsSerializer serializer;
            node.Serialize(serializer);
            out.document.append_copy(serializer.GetRootNode()).remove_attribute(kNodeSourceAttribute.data());
        }

        /// Both sides of a comparison need this with the same @p component: a field left on one side only differs, and is written as an empty element
        void RemoveUnsavedFields(const IComponent& component, pugi::xml_node fields) {
            for (pugi::xml_attribute attr = fields.first_attribute(); attr;) {
                const pugi::xml_attribute next = attr.next_attribute();
                if (!component.IsFieldSaved(attr.name())) {
                    fields.remove_attribute(attr);
                }
                attr = next;
            }
            for (pugi::xml_node child = fields.first_child(); child;) {
                const pugi::xml_node next = child.next_sibling();
                if (!component.IsFieldSaved(child.name())) {
                    fields.remove_child(child);
                }
                child = next;
            }
        }

        /// The authored child number @p ordinal (from 0) called @p name of @p node, or null
        const SceneNode* FindAuthoredChild(const SceneNode& node, PoolString name, size_t ordinal) {
            for (const auto& child : node.GetChildren()) {
                if (!child->IsGenerated() && child->GetName() == name && ordinal-- == 0) {
                    return child.Get();
                }
            }
            return nullptr;
        }

        /// How many authored children of @p node that stand before @p child have its name
        size_t OrdinalOfName(const SceneNode& node, const SceneNode& child) {
            size_t ordinal = 0;
            for (const auto& earlier : node.GetChildren()) {
                if (earlier.Get() == &child) {
                    break;
                }
                ordinal += !earlier->IsGenerated() && earlier->GetName() == child.GetName() ? 1u : 0u;
            }
            return ordinal;
        }

        /// The component of @p asked that stands where components[@p index] of @p node does (its type, in order among namesakes), else that one
        const IComponent& CounterpartOf(const SceneNode& node, size_t index, const SceneNode& asked) {
            const IComponent& component = *node.GetComponents()[index];
            size_t ordinal = 0;
            for (size_t i = 0; i < index; ++i) {
                ordinal += node.GetComponents()[i]->GetTypeMeta() == component.GetTypeMeta() ? 1u : 0u;
            }
            for (const auto& other : asked.GetComponents()) {
                if (other->GetTypeMeta() == component.GetTypeMeta() && ordinal-- == 0) {
                    return *other;
                }
            }
            return component;
        }

        void CopyFields(pugi::xml_node fields, pugi::xml_node target) {
            for (pugi::xml_attribute attr = fields.first_attribute(); attr; attr = attr.next_attribute()) {
                target.append_copy(attr);
            }
            for (pugi::xml_node child = fields.first_child(); child; child = child.next_sibling()) {
                target.append_copy(child);
            }
        }

        /// Whether a compared form says which child nodes are instances: a diff needs it to tell them apart, a comparison of data does not
        CORE_ENUM(ComparedLinks, uint8_t, Named, LeftOut)

        /**
         * @brief Appends to @p parent the `<node>` of @p node as a reference is diffed and checked: every own field, every component with each field
         * it saves, and the authored children, the same way
         *
         * Which fields of a component are saved is asked of the component at the same place below @p asked (@p node itself where it has none), so
         * that two forms compared leave out the same ones.
         */
        pugi::xml_node AppendComparedNode(pugi::xml_node parent, const SceneNode& node, const SceneNode& asked, ComparedLinks links) {
            pugi::xml_node nodeEl = parent.append_child(kNodeElementName.data());
            if (node.GetTypeMeta() != SceneNode::GetStaticTypeMeta()) {
                nodeEl.append_attribute(kNodeTypeAttribute.data()).set_value(node.GetTypeMeta().typeName.data());
            }
            SerializedFields own;
            SerializeFields(node, own);
            CopyFields(own.Root(), nodeEl);

            if (!node.GetComponents().empty()) {
                pugi::xml_node componentsEl = nodeEl.append_child(kComponentsElementName.data());
                for (size_t i = 0; i < node.GetComponents().size(); ++i) {
                    SerializedFields fields;
                    SerializeFields(*node.GetComponents()[i], fields);
                    RemoveUnsavedFields(CounterpartOf(node, i, asked), fields.Root());
                    pugi::xml_node componentEl = componentsEl.append_child(kComponentElementName.data());
                    componentEl.append_attribute(kComponentTypeAttribute.data()).set_value(fields.type.c_str());
                    CopyFields(fields.Root(), componentEl);
                }
            }

            pugi::xml_node childrenEl;
            for (const auto& child : node.GetChildren()) {
                if (child->IsGenerated()) {
                    continue;
                }
                if (!childrenEl) {
                    childrenEl = nodeEl.append_child(kChildrenElementName.data());
                }
                const SceneNode* counterpart = FindAuthoredChild(asked, child->GetName(), OrdinalOfName(node, *child));
                pugi::xml_node childEl = AppendComparedNode(childrenEl, *child, counterpart != nullptr ? *counterpart : *child, links);
                if (links == ComparedLinks::Named && !child->GetSourceRef().Empty()) {
                    childEl.append_attribute(kNodeSourceAttribute.data()).set_value(child->GetSourceRef().CStr());
                }
            }
            return nodeEl;
        }

        /// The authored child number @p place (from 0) of @p node, or null
        const SceneNode* NthAuthoredChild(const SceneNode& node, size_t place) {
            for (const auto& child : node.GetChildren()) {
                if (!child->IsGenerated() && place-- == 0) {
                    return child.Get();
                }
            }
            return nullptr;
        }

        /// The node that @p element, a `<node>` of the inline form of @p root without generated nodes whose document element is @p rootElement, was written from
        const SceneNode& NodeOfElement(pugi::xml_node element, pugi::xml_node rootElement, const SceneNode& root) {
            if (element == rootElement) {
                return root;
            }
            const SceneNode& parent = NodeOfElement(element.parent().parent(), rootElement, root);
            size_t place = 0;
            for (pugi::xml_node earlier = element.previous_sibling(); earlier; earlier = earlier.previous_sibling()) {
                ++place;
            }
            const SceneNode* const node = NthAuthoredChild(parent, place);
            ASSERT(node != nullptr);
            return *node;
        }

        /// Appends to @p lost every instance below @p live whose node in @p loaded, a tree of the same data, is not one of the same node file
        void CollectLostLinks(const SceneNode& live, const SceneNode& loaded, Span<const LostNodeLink> written, Vector<LostNodeLink>& lost) {
            size_t place = 0;
            for (const auto& child : live.GetChildren()) {
                if (child->IsGenerated()) {
                    continue;
                }
                const SceneNode* const other = NthAuthoredChild(loaded, place++);
                ASSERT(other != nullptr);
                if (!child->GetSourceRef().Empty() && (other == nullptr || child->GetSourceRef() != other->GetSourceRef())) {
                    const auto known = eastl::find_if(written.begin(), written.end(), [&](const LostNodeLink& link) { return link.node == child.Get(); });
                    lost.push_back({child.Get(), known != written.end() ? known->reason : String("the reference does not keep its link to the node file")});
                }
                if (other != nullptr) {
                    CollectLostLinks(*child, *other, written, lost);
                }
            }
        }

        /// False when @p live differs from the node file in what a reference cannot override: the type, or an own field outside kNodeOverrideAttributes
        bool CanOverrideOwnFields(const SerializedFields& live, const SerializedFields& base, String& reason) {
            if (live.type != base.type) {
                reason = Format("its type '{}' is not the '{}' of the node file", live.type, base.type);
                return false;
            }
            for (const String& name : XmlFieldDiff::FieldNames(live.Root(), base.Root())) {
                const bool overridable = eastl::find(kNodeOverrideAttributes.begin(), kNodeOverrideAttributes.end(), StringView{name.c_str(), name.size()}) != kNodeOverrideAttributes.end();
                if (!overridable && XmlFieldDiff::ReadField(live.Root(), name.c_str()) != XmlFieldDiff::ReadField(base.Root(), name.c_str())) {
                    reason = Format("its field '{}' differs from the node file and a reference cannot override it", name);
                    return false;
                }
            }
            return true;
        }

        /// What a reference of a node file is built from and checked against
        struct ReferenceSource {
            const SceneNode& live;
            const SceneNode& baseline;  // what the node file loads as without overrides
            StringView ref;
            NodeOverrideNodes forms;
            pugi::xml_node liveData;  // the compared form of `live` without the links
            NodeFileChain chain;
        };

        /// Makes in @p out the `<node ref>` with overrides of @p depth and returns what it loads as; empty when it cannot be written or does not load as the live node
        IntrusivePtr<SceneNode> BuildCheckedReference(pugi::xml_document& out, const ReferenceSource& source, NodeFileLoaderRef loader, NodeOverrideDepth depth, NewNodeWriterRef writeNew,
                                                      String& reason) {
            const String ref(source.ref);
            pugi::xml_node refEl = out.append_child(kNodeElementName.data());
            refEl.append_attribute(kNodeRefAttribute.data()).set_value(ref.c_str());
            if (source.live.GetInstanceId() != source.baseline.GetInstanceId()) {
                refEl.append_attribute(kNodeInstanceIdAttribute.data()).set_value(source.live.GetInstanceId().CStr());
            }
            if (source.live.GetName() != source.baseline.GetName()) {
                refEl.append_attribute(kNodeNameAttribute.data()).set_value(source.live.GetName().CStr());
            }
            if (source.live.GetLayer() != source.baseline.GetLayer()) {
                refEl.append_attribute("layer").set_value(source.live.GetLayer());
            }
            if (const auto diffed = AppendNodeTreeDiff(source.forms, depth, writeNew, refEl); !diffed) {
                reason = diffed.error();
                return {};
            }

            // Whatever is written must load back as the live node, with every patch finding its target
            pugi::xml_document reloaded;
            String error;
            Vector<String> warnings;
            if (!ExpandNodeReference(refEl, loader, true, reloaded, error, &warnings, nullptr, source.chain)) {
                reason = Format("the reference does not expand again: {}", error);
                return {};
            }
            if (!warnings.empty()) {
                reason = Format("the reference does not apply to its node file: {}", warnings.front());
                return {};
            }
            IntrusivePtr<SceneNode> loaded = DeserializeNode(reloaded.document_element(), source.ref);
            pugi::xml_document loadedData;
            AppendComparedNode(loadedData, *loaded, *loaded, ComparedLinks::LeftOut);
            if (XmlFieldDiff::CompactText(loadedData.document_element()) != XmlFieldDiff::CompactText(source.liveData)) {
                reason = "the instance cannot be written as a reference (it loads differently)";
                return {};
            }
            return loaded;
        }

        /// The serialized fields of a freshly made object per type name: the state the loader builds it in before it reads its fields.
        /// A null entry is a type the factory cannot create
        using DefaultFieldsCache = HashMap<String, UniquePtr<SerializedFields>>;

        /// One per call of the writers, not global, so a tree makes each default once
        struct WriteDefaults {
            DefaultFieldsCache nodes;
            DefaultFieldsCache components;
        };

        /// The element with the default fields of the type of @p object, empty (so that every field differs from it) when there is none
        template <typename Base>
        pugi::xml_node DefaultFieldsOf(const Base& object, DefaultFieldsCache& cache) {
            const String type = object.GetTypeMeta().typeName.data();
            auto found = cache.find(type);
            if (found == cache.end()) {
                UniquePtr<SerializedFields> defaults;
                if (const IntrusivePtr<Base> fresh = AbstractFactory<Base>::GetInstance().Create(StringView{type.c_str(), type.size()})) {
                    defaults = MakeUnique<SerializedFields>();
                    SerializeFields(*fresh, *defaults);
                }
                found = cache.emplace(type, eastl::move(defaults)).first;
            }
            return found->second ? found->second->Root() : pugi::xml_node{};
        }

    }  // namespace

    void LogUnknownTypes(StringView what, const IDeserializer& deserializer) {
        for (const UnknownFactoryType& unknown : deserializer.GetUnknownTypes()) {
            LOG_ERROR("'{}': unknown {} type '{}', a plain {} stands in; a save that writes it whole loses the type", what, unknown.baseName, unknown.typeName, unknown.baseName);
        }
    }

    IntrusivePtr<SceneNode> DeserializeNode(IDeserializer& deserializer, StringView what) {
        IntrusivePtr<SceneNode> node;
        StringView type;
        if (deserializer.ReadAttributeView(kNodeTypeAttribute, type)) {
            node = AbstractFactory<SceneNode>::GetInstance().Create(type);
            if (!node) {
                deserializer.ReportError(kNodeTypeAttribute, Format("Unknown factory type: '{}'", type));
            }
        }
        if (!node) {
            node = New<SceneNode>();
        }
        node->Deserialize(deserializer);
        if (deserializer.HasErrors()) {
            LogDeserializeErrors(what, deserializer);
        }
        LogUnknownTypes(what, deserializer);
        return node;
    }

    IntrusivePtr<SceneNode> ReadCookedNode(BinaryDeserializer& reader, bool loaded, StringView label, String& error) {
        if (!loaded) {
            const auto& errors = reader.GetErrors();
            error = Format("the node file '{}' is not a valid binary document: {}", label, errors.empty() ? StringView{"it cannot be read"} : StringView{errors.front().errorMessage});
            return {};
        }
        const auto stamp = CheckContentStamp(reader, label);
        if (!stamp) {
            error = stamp.error();
            return {};
        }
        if (stamp->rootType != kNodeRootType) {
            error = Format("the node file '{}' holds a '{}', not a '{}'", label, stamp->rootType, kNodeRootType);
            return {};
        }
        return DeserializeNode(reader, label);
    }

    IntrusivePtr<SceneNode> DeserializeNode(pugi::xml_node nodeEl, StringView what) {
        XmlDeserializer deserializer;
        if (!deserializer.LoadFromXmlNode(XmlNode{nodeEl})) {
            return New<SceneNode>();
        }
        return DeserializeNode(deserializer, what);
    }

    IntrusivePtr<SceneNode> LoadFileNode(pugi::xml_node fileNode, NodeFileLoaderRef loader, NodeFileChain chain, StringView what, Vector<String>* dropped) {
        pugi::xml_document expanded;
        NestedNodeFindings below;
        if (fileNode.attribute(kNodeRefAttribute.data())) {
            String error;
            if (!ExpandNodeReference(fileNode, loader, true, expanded, error, nullptr, &below, chain)) {
                return {};
            }
        } else {
            // One below that cannot be used is gone from the copy, as from what the loader makes
            below.errors = ExpandChildReferences(expanded.append_copy(fileNode), loader, chain, true).errors;
        }
        if (dropped != nullptr) {
            dropped->insert(dropped->end(), below.errors.begin(), below.errors.end());
        }
        return DeserializeNode(expanded.document_element(), what);
    }

    IntrusivePtr<IComponent> DeserializeComponent(pugi::xml_node componentEl, StringView what) {
        XmlDeserializer deserializer;
        StringView type;
        IntrusivePtr<IComponent> component;
        if (deserializer.LoadFromXmlNode(XmlNode{componentEl}) && deserializer.ReadAttributeView(kComponentTypeAttribute, type)) {
            component = AbstractFactory<IComponent>::GetInstance().Create(type);
        }
        if (!component) {
            LOG_ERROR("{}: no component of the type '{}'", what, type);
            return {};
        }
        component->Deserialize(deserializer);
        component->Initialize();
        if (deserializer.HasErrors()) {
            LogDeserializeErrors(what, deserializer);
        }
        return component;
    }

    namespace {

        void AppendComponentElementWith(pugi::xml_node parent, const IComponent& component, const NodeWriteOptions& options, DefaultFieldsCache& defaults) {
            pugi::xml_node componentEl = parent.append_child(kComponentElementName.data());
            componentEl.append_attribute(kComponentTypeAttribute.data()).set_value(component.GetTypeMeta().typeName.data());

            XmlSerializer serializer;
            component.Serialize(serializer);
            const pugi::xml_node base = options.skipDefaults ? DefaultFieldsOf(component, defaults) : pugi::xml_node{};
            XmlFieldDiff::AppendChangedFields(serializer.GetRootNode(), base, componentEl);
            if (options.skipDefaults) {
                component.DropNestedDefaults(componentEl);
            }
            // On the result, which drops the field for both sides: the base is the cached default and answers for its own state
            if (!options.keepUnsavedFields) {
                RemoveUnsavedFields(component, componentEl);
            }
        }

        /// The `<node>` of @p node; each child that @p options keeps goes into its `<children>` through @p appendChild
        void AppendNodeElementWith(pugi::xml_node parent, const SceneNode& node, const NodeWriteOptions& options, WriteDefaults& defaults,
                                   FunctionRef<void(pugi::xml_node, const SceneNode&)> appendChild) {
            pugi::xml_node nodeEl = parent.append_child(kNodeElementName.data());
            if (node.GetTypeMeta() != SceneNode::GetStaticTypeMeta()) {
                nodeEl.append_attribute(kNodeTypeAttribute.data()).set_value(node.GetTypeMeta().typeName.data());
            }
            // Apart from the other fields: it is written even when it is the default
            nodeEl.append_attribute(kNodeNameAttribute.data()).set_value(node.GetName().CStr());
            if (options.keepSourceRefs && !node.GetSourceRef().Empty()) {
                nodeEl.append_attribute(kNodeSourceAttribute.data()).set_value(node.GetSourceRef().CStr());
            }
            SerializedFields own;
            SerializeFields(node, own);
            own.Root().remove_attribute(kNodeNameAttribute.data());
            XmlFieldDiff::AppendChangedFields(own.Root(), DefaultFieldsOf(node, defaults.nodes), nodeEl);

            if (!node.GetComponents().empty()) {
                pugi::xml_node componentsEl = nodeEl.append_child(kComponentsElementName.data());
                for (const auto& component : node.GetComponents()) {
                    AppendComponentElementWith(componentsEl, *component, options, defaults.components);
                }
            }

            pugi::xml_node childrenEl;
            for (const auto& child : node.GetChildren()) {
                if (IsLeftOut(*child, options)) {
                    continue;
                }
                if (!childrenEl) {
                    childrenEl = nodeEl.append_child(kChildrenElementName.data());
                }
                appendChild(childrenEl, *child);
            }
        }

        void AppendInlineTree(pugi::xml_node parent, const SceneNode& node, const NodeWriteOptions& options, WriteDefaults& defaults) {
            AppendNodeElementWith(parent, node, options, defaults, [&](pugi::xml_node childrenEl, const SceneNode& child) { AppendInlineTree(childrenEl, child, options, defaults); });
        }

        constexpr NodeWriteOptions kFileOptions{.skipGenerated = true, .skipDefaults = true};

        /// What one call of the writers of a file's form carries down
        struct FileWrite {
            NodeFileChain chain;
            Vector<LostNodeLink>& lost;
            WriteDefaults defaults;
        };

        void AppendFileChild(pugi::xml_node parent, const SceneNode& node, NodeFileLoaderRef loader, FileWrite& write);

        void AppendFileInline(pugi::xml_node parent, const SceneNode& node, NodeFileLoaderRef loader, FileWrite& write) {
            AppendNodeElementWith(parent, node, kFileOptions, write.defaults, [&](pugi::xml_node childrenEl, const SceneNode& child) { AppendFileChild(childrenEl, child, loader, write); });
        }

        void AppendFileChild(pugi::xml_node parent, const SceneNode& node, NodeFileLoaderRef loader, FileWrite& write) {
            if (!node.GetSourceRef().Empty()) {
                String reason;
                if (BuildNodeReference(node, loader, parent, reason, write.chain, &write.lost)) {
                    pugi::xml_node reference = parent.last_child();
                    if (!reference.attribute(kNodeNameAttribute.data())) {
                        reference.insert_attribute_after(kNodeNameAttribute.data(), reference.attribute(kNodeRefAttribute.data())).set_value(node.GetName().CStr());
                    }
                    return;
                }
                write.lost.push_back({&node, eastl::move(reason)});
            }
            AppendFileInline(parent, node, loader, write);
        }

        /// The child nodes that the candidates of one reference add, as written: each is written once, however many candidates ask for it
        class AddedNodes {
        public:
            /// @p inlineForm is the inline form of @p live without generated nodes, which the diff reads the added nodes from
            AddedNodes(const SceneNode& live, pugi::xml_node inlineForm, NodeFileChain chain) : _live(live), _inlineForm(inlineForm), _write{chain, _lost, {}} {}

            /// Appends to @p patch the node that stands for @p added, a `<node>` of the inline form
            void Append(pugi::xml_node added, pugi::xml_node patch, NodeFileLoaderRef loader) {
                const SceneNode& node = NodeOfElement(added, _inlineForm, _live);
                auto known = eastl::find_if(_written.begin(), _written.end(), [&](const Written& written) { return written.node == &node; });
                if (known == _written.end()) {
                    AppendFileChild(_document, node, loader, _write);
                    known = _written.insert(_written.end(), {&node, _document.last_child()});
                }
                patch.append_copy(known->element);
            }

            /// The links that what was written does not keep
            Span<const LostNodeLink> Lost() const {
                return _lost;
            }

        private:
            struct Written {
                const SceneNode* node = nullptr;
                pugi::xml_node element;
            };

            const SceneNode& _live;
            pugi::xml_node _inlineForm;
            pugi::xml_document _document;
            Vector<Written> _written;
            Vector<LostNodeLink> _lost;
            FileWrite _write;
        };

    }  // namespace

    void AppendComponentElement(pugi::xml_node parent, const IComponent& component, const NodeWriteOptions& options) {
        DefaultFieldsCache defaults;
        AppendComponentElementWith(parent, component, options, defaults);
    }

    PoolString SeveralIdentityOf(const IComponent& component) {
        pugi::xml_document written;
        AppendComponentElement(written, component);
        return PoolString::Intern(written.first_child().attribute(kSeveralIdentityAttribute.data()).value());
    }

    bool IsLeftOut(const SceneNode& descendant, const NodeWriteOptions& options) {
        return (options.skipGenerated && descendant.IsGenerated()) || (options.skipPendingRemoval && descendant.IsPendingRemoval());
    }

    void AppendNodeElement(pugi::xml_node parent, const SceneNode& node, const NodeWriteOptions& options) {
        WriteDefaults defaults;
        AppendInlineTree(parent, node, options, defaults);
    }

    void AppendChildNodeElement(pugi::xml_node parent, const SceneNode& node, NodeFileLoaderRef loader, NodeFileChain chain, Vector<LostNodeLink>& lost) {
        FileWrite write{chain, lost, {}};
        AppendFileChild(parent, node, loader, write);
    }

    void AppendInlineNodeElement(pugi::xml_node parent, const SceneNode& node, NodeFileLoaderRef loader, NodeFileChain chain, Vector<LostNodeLink>& lost) {
        FileWrite write{chain, lost, {}};
        AppendFileInline(parent, node, loader, write);
    }

    bool HoldsSameData(const SceneNode& live, const SceneNode& other) {
        pugi::xml_document liveForm;
        AppendComparedNode(liveForm, live, live, ComparedLinks::Named);
        pugi::xml_document otherForm;
        AppendComparedNode(otherForm, other, live, ComparedLinks::Named);
        return XmlFieldDiff::CompactText(liveForm.document_element()) == XmlFieldDiff::CompactText(otherForm.document_element());
    }

    bool BuildNodeReference(const SceneNode& live, NodeFileLoaderRef loader, pugi::xml_node nodesEl, String& reason, NodeFileChain chain, Vector<LostNodeLink>* lost) {
        const String ref = live.GetSourceRef().CStr();
        if (ref.empty()) {
            reason = "the node has no node file";
            return false;
        }

        pugi::xml_document bare;
        bare.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(ref.c_str());
        pugi::xml_document expanded;
        if (!ExpandNodeReference(bare.document_element(), loader, true, expanded, reason, nullptr, nullptr, chain)) {
            return false;
        }
        const IntrusivePtr<SceneNode> baseline = DeserializeNode(expanded.document_element(), ref);

        SerializedFields liveNode;
        SerializeFields(live, liveNode);
        SerializedFields baseNode;
        SerializeFields(*baseline, baseNode);
        if (!CanOverrideOwnFields(liveNode, baseNode, reason)) {
            return false;
        }

        pugi::xml_document liveForm;
        AppendComparedNode(liveForm, live, live, ComparedLinks::Named);
        pugi::xml_document liveData;
        AppendComparedNode(liveData, live, live, ComparedLinks::LeftOut);
        // The live node answers for the baseline too, which was never attached and may be in another state
        pugi::xml_document baseForm;
        AppendComparedNode(baseForm, *baseline, live, ComparedLinks::Named);
        pugi::xml_document addedForm;
        AppendNodeElement(addedForm, live, kFileOptions);
        const ReferenceSource source{.live = live,
                                     .baseline = *baseline,
                                     .ref = ref,
                                     .forms = {baseForm.document_element(), liveForm.document_element(), addedForm.document_element(), expanded.document_element()},
                                     .liveData = liveData.document_element(),
                                     .chain = chain};
        AddedNodes added(live, addedForm.document_element(), chain);
        const auto writeNew = [&added, loader](pugi::xml_node node, pugi::xml_node patch) { added.Append(node, patch, loader); };

        // Field by field first; a patch that does not give the live node back leaves whole fields. Built apart, so a refusal appends nothing
        for (const NodeOverrideDepth depth : {NodeOverrideDepth::Deep, NodeOverrideDepth::WholeFields}) {
            pugi::xml_document candidate;
            if (const IntrusivePtr<SceneNode> loaded = BuildCheckedReference(candidate, source, loader, depth, writeNew, reason)) {
                if (lost != nullptr) {
                    CollectLostLinks(live, *loaded, added.Lost(), *lost);
                }
                nodesEl.append_copy(candidate.document_element());
                return true;
            }
        }
        return false;
    }

}  // namespace BECore
