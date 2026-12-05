#include "SceneNodeInstance.h"

#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/OpenDeserializer.h>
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

        /**
         * @brief Appends to @p parent the `<node>` of @p node as a reference is diffed and checked: every own field, every component with each field
         * it saves, and the authored children, the same way
         *
         * Which fields of a component are saved is asked of the component at the same place below @p asked (@p node itself where it has none), so
         * that two forms compared leave out the same ones.
         */
        void AppendComparedNode(pugi::xml_node parent, const SceneNode& node, const SceneNode& asked) {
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
                AppendComparedNode(childrenEl, *child, counterpart != nullptr ? *counterpart : *child);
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
        };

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
            if (const auto diffed = AppendNodeTreeDiff(source.forms, depth, refEl); !diffed) {
                reason = diffed.error();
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
            const IntrusivePtr<SceneNode> loaded = DeserializeNode(reloaded.document_element(), source.ref);
            pugi::xml_document loadedForm;
            AppendComparedNode(loadedForm, *loaded, *loaded);
            if (XmlFieldDiff::CompactText(loadedForm.document_element()) != XmlFieldDiff::CompactText(source.forms.live)) {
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

        SerializedFields liveNode;
        SerializeFields(live, liveNode);
        SerializedFields baseNode;
        SerializeFields(*baseline, baseNode);
        if (!CanOverrideOwnFields(liveNode, baseNode, reason)) {
            return false;
        }

        pugi::xml_document liveForm;
        AppendComparedNode(liveForm, live, live);
        // The live node answers for the baseline too, which was never attached and may be in another state
        pugi::xml_document baseForm;
        AppendComparedNode(baseForm, *baseline, live);
        pugi::xml_document addedForm;
        AppendNodeElement(addedForm, live, NodeWriteOptions{.skipGenerated = true, .skipDefaults = true});
        const ReferenceSource source{
            .live = live, .baseline = *baseline, .ref = ref, .forms = {baseForm.document_element(), liveForm.document_element(), addedForm.document_element(), expanded.document_element()}};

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
