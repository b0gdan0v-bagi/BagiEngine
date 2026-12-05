#include "SceneNodeInstance.h"

#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/TypeRegistry.h>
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

            bool operator==(const SerializedFields& other) const {
                return type == other.type && XmlFieldDiff::CompactText(Root()) == XmlFieldDiff::CompactText(other.Root());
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

        /// The saved fields of the components of @p node. @p asked says which are saved, by its component at the same index, so it has at least as many
        Vector<SerializedFields> SerializeSavedComponents(const SceneNode& node, const SceneNode& asked) {
            Vector<SerializedFields> result(node.GetComponents().size());
            for (size_t i = 0; i < result.size(); ++i) {
                SerializeFields(*node.GetComponents()[i], result[i]);
                RemoveUnsavedFields(*asked.GetComponents()[i], result[i].Root());
            }
            return result;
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

        /// True when @p other has the type, the own fields and the components of the live node (the round trip check)
        bool SameAsLive(const SerializedFields& liveNode, const Vector<SerializedFields>& liveComponents, const SceneNode& other) {
            SerializedFields otherNode;
            SerializeFields(other, otherNode);
            return liveNode == otherNode && liveComponents == SerializeSavedComponents(other, other);
        }

        /// What a reference of a node file is built from and checked against
        struct ReferenceSource {
            const SceneNode& live;
            const SceneNode& baseline;  // what the node file loads as without overrides
            pugi::xml_node fileNode;    // the `<node>` of the file, as written
            StringView ref;
            SerializedFields liveNode;
            Vector<SerializedFields> liveComponents;
            Vector<SerializedFields> baseComponents;  // of the types of liveComponents, in the same order
        };

        /// Appends to @p refEl the `<components>` that overrides, to @p depth, what differs from the node file; none when nothing does
        bool AppendComponentOverrides(pugi::xml_node refEl, const ReferenceSource& source, NodeOverrideDepth depth, String& reason) {
            pugi::xml_node componentsEl;
            for (size_t i = 0; i < source.liveComponents.size(); ++i) {
                const SerializedFields& live = source.liveComponents[i];
                const pugi::xml_node fileEl =
                    source.fileNode.child(kComponentsElementName.data()).find_child_by_attribute(kComponentElementName.data(), kComponentTypeAttribute.data(), live.type.c_str());
                pugi::xml_document overrides;
                pugi::xml_node componentEl = overrides.append_child(kComponentElementName.data());
                const TypeInfo* type = TypeRegistry::GetInstance().Find(StringView{live.type.c_str(), live.type.size()});
                if (const auto diffed = AppendNodeOverrideDiff({source.baseComponents[i].Root(), live.Root(), fileEl}, type, depth, componentEl); !diffed) {
                    reason = Format("component '{}': {}", live.type, diffed.error());
                    return false;
                }
                if (!componentEl.first_attribute() && !componentEl.first_child()) {
                    continue;
                }
                componentEl.prepend_attribute(kComponentTypeAttribute.data()).set_value(live.type.c_str());
                if (!componentsEl) {
                    componentsEl = refEl.append_child(kComponentsElementName.data());
                }
                componentsEl.append_copy(componentEl);
            }
            return true;
        }

        /// Makes in @p out the `<node ref>` with overrides of @p depth; false when it cannot be written or does not load as the live node
        bool BuildCheckedReference(pugi::xml_document& out, const ReferenceSource& source, NodeFileLoaderRef loader, NodeOverrideDepth depth, String& reason) {
            const String ref(source.ref);
            pugi::xml_node refEl = out.append_child(kNodeElementName.data());
            refEl.append_attribute(kNodeRefAttribute.data()).set_value(ref.c_str());
            if (source.live.GetName() != source.baseline.GetName()) {
                refEl.append_attribute(kNodeNameAttribute.data()).set_value(source.live.GetName().CStr());
            }
            if (source.live.GetLayer() != source.baseline.GetLayer()) {
                refEl.append_attribute("layer").set_value(source.live.GetLayer());
            }
            if (!AppendComponentOverrides(refEl, source, depth, reason)) {
                return false;
            }

            // Whatever is written must load back as the live node, with every patch finding its target
            pugi::xml_document reloaded;
            String error;
            Vector<String> warnings;
            if (!ExpandNodeReference(refEl, loader, false, reloaded, error, &warnings)) {
                reason = Format("the reference does not expand again: {}", error);
                return false;
            }
            if (!warnings.empty()) {
                reason = Format("the reference does not apply to its node file: {}", warnings.front());
                return false;
            }
            if (!SameAsLive(source.liveNode, source.liveComponents, *DeserializeNode(reloaded.document_element(), source.ref))) {
                reason = "the instance cannot be written as a reference (it loads differently)";
                return false;
            }
            return true;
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
        return node;
    }

    IntrusivePtr<SceneNode> DeserializeNode(pugi::xml_node nodeEl, StringView what) {
        XmlDeserializer deserializer;
        if (!deserializer.LoadFromXmlNode(XmlNode{nodeEl})) {
            return New<SceneNode>();
        }
        return DeserializeNode(deserializer, what);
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
            // On the result, which drops the field for both sides: the base is the cached default and answers for its own state
            if (!options.keepUnsavedFields) {
                RemoveUnsavedFields(component, componentEl);
            }
        }

        void AppendNodeElementWith(pugi::xml_node parent, const SceneNode& node, const NodeWriteOptions& options, WriteDefaults& defaults) {
            pugi::xml_node nodeEl = parent.append_child(kNodeElementName.data());
            if (node.GetTypeMeta() != SceneNode::GetStaticTypeMeta()) {
                nodeEl.append_attribute(kNodeTypeAttribute.data()).set_value(node.GetTypeMeta().typeName.data());
            }
            // Apart from the other fields: it is written even when it is the default
            nodeEl.append_attribute(kNodeNameAttribute.data()).set_value(node.GetName().CStr());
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
                if (options.skipGenerated && child->IsGenerated()) {
                    continue;
                }
                if (!childrenEl) {
                    childrenEl = nodeEl.append_child(kChildrenElementName.data());
                }
                AppendNodeElementWith(childrenEl, *child, options, defaults);
            }
        }

    }  // namespace

    void AppendComponentElement(pugi::xml_node parent, const IComponent& component, const NodeWriteOptions& options) {
        DefaultFieldsCache defaults;
        AppendComponentElementWith(parent, component, options, defaults);
    }

    void AppendNodeElement(pugi::xml_node parent, const SceneNode& node, const NodeWriteOptions& options) {
        WriteDefaults defaults;
        AppendNodeElementWith(parent, node, options, defaults);
    }

    bool BuildNodeReference(const SceneNode& live, NodeFileLoaderRef loader, pugi::xml_node nodesEl, String& reason) {
        const String ref = live.GetSourceRef().CStr();
        if (ref.empty()) {
            reason = "the node has no node file";
            return false;
        }

        pugi::xml_document bare;
        bare.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(ref.c_str());
        pugi::xml_document expanded;
        if (!ExpandNodeReference(bare.document_element(), loader, false, expanded, reason)) {
            return false;
        }
        const IntrusivePtr<SceneNode> baseline = DeserializeNode(expanded.document_element(), ref);

        const auto& liveList = live.GetComponents();
        const auto& baseList = baseline->GetComponents();
        bool sameTypes = liveList.size() == baseList.size();
        for (size_t i = 0; sameTypes && i < liveList.size(); ++i) {
            sameTypes = liveList[i]->GetTypeMeta() == baseList[i]->GetTypeMeta();
        }
        if (!sameTypes) {
            reason = "its components are not those of the node file (one was added, removed or moved)";
            return false;
        }

        ReferenceSource source{.live = live, .baseline = *baseline, .fileNode = expanded.document_element(), .ref = ref};
        SerializeFields(live, source.liveNode);
        SerializedFields baseNode;
        SerializeFields(*baseline, baseNode);
        if (!CanOverrideOwnFields(source.liveNode, baseNode, reason)) {
            return false;
        }
        source.liveComponents = SerializeSavedComponents(live, live);
        // The live node answers for the baseline too, which was never attached and may be in another state
        source.baseComponents = SerializeSavedComponents(*baseline, live);

        // Field by field first; a patch that does not give the live node back leaves whole fields. Built apart, so a refusal appends nothing
        for (const NodeOverrideDepth depth : {NodeOverrideDepth::Deep, NodeOverrideDepth::WholeFields}) {
            pugi::xml_document candidate;
            if (BuildCheckedReference(candidate, source, loader, depth, reason)) {
                nodesEl.append_copy(candidate.document_element());
                return true;
            }
        }
        return false;
    }

}  // namespace BECore
