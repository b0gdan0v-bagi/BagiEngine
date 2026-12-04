#include "SceneDetachedRead.h"

#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNodeInstance.h>

namespace BECore {

    namespace {

        constexpr const char* kTypeAttribute = "type";

        /// What the reader of a node says nothing about: the lists of its components and children are `no_factory` fields, so an unknown component is
        /// dropped and an unknown child becomes a plain node without a word. @p prefix is the property path of @p nodeEl below the node of the file
        void FindUnknownTypes(pugi::xml_node nodeEl, const String& prefix, Vector<DeserializeError>& errors) {
            const auto report = [&errors](String path, StringView type, StringView outcome) {
                errors.push_back({eastl::move(path), Format("Unknown factory type: '{}', so a load {}", type, outcome)});
            };
            size_t index = 0;
            for (const pugi::xml_node component : nodeEl.child(kComponentsElementName.data()).children(kComponentElementName.data())) {
                const StringView type = component.attribute(kComponentTypeAttribute.data()).value();
                if (AbstractFactory<IComponent>::GetInstance().FindMeta(type) == nullptr) {
                    report(Format("{}components[{}].type", prefix, index), type, "drops the component");
                }
                ++index;
            }
            index = 0;
            for (const pugi::xml_node child : nodeEl.child(kChildrenElementName.data()).children(kNodeElementName.data())) {
                const pugi::xml_attribute type = child.attribute(kNodeTypeAttribute.data());
                if (type && AbstractFactory<SceneNode>::GetInstance().FindMeta(type.value()) == nullptr) {
                    report(Format("{}children[{}].type", prefix, index), type.value(), "makes a plain node");
                }
                FindUnknownTypes(child, Format("{}children[{}].", prefix, index), errors);
                ++index;
            }
        }

        DetachedNode ReadNodeDetached(pugi::xml_node nodeEl, NodeFileLoaderRef loader, DiagnosticsMode diagnostics, StringView what) {
            DetachedNode read;
            pugi::xml_document expanded;
            pugi::xml_node element = nodeEl;
            if (const pugi::xml_attribute ref = nodeEl.attribute(kNodeRefAttribute.data())) {
                read.ref = ref.value();
                if (!ExpandNodeReference(nodeEl, loader, true, expanded, read.expansionError)) {
                    return read;
                }
                element = expanded.document_element();
            }
            XmlDeserializer deserializer;
            deserializer.SetDiagnostics(diagnostics);
            if (deserializer.LoadFromXmlNode(XmlNode{element})) {
                read.node = DeserializeNode(deserializer, what);
                deserializer.FinishLoad();
            }
            read.errors = deserializer.GetErrors();
            read.warnings = deserializer.GetWarnings();
            FindUnknownTypes(element, {}, read.errors);
            return read;
        }

    }  // namespace

    DetachedSceneFields ReadSceneFieldsDetached(pugi::xml_node sceneEl, DiagnosticsMode diagnostics) {
        pugi::xml_document copy;
        pugi::xml_node fields = copy.append_copy(sceneEl);
        while (fields.remove_child(kNodesElementName.data())) {
        }

        DetachedSceneFields read;
        XmlDeserializer deserializer;
        deserializer.SetDiagnostics(diagnostics);
        if (deserializer.LoadFromXmlNode(XmlNode{fields})) {
            const StringView type = fields.attribute(kTypeAttribute).value();
            deserializer.NoteKnownKey(kTypeAttribute);
            read.scene = AbstractFactory<Scene>::GetInstance().Create(type);
            if (!read.scene && !type.empty()) {
                deserializer.ReportError(kTypeAttribute, Format("Unknown factory type: '{}'", type));
            }
            if (!read.scene) {
                read.scene = New<Scene>();
            }
            read.scene->Deserialize(deserializer);
            deserializer.FinishLoad();
        } else {
            read.scene = New<Scene>();
        }
        read.errors = deserializer.GetErrors();
        read.warnings = deserializer.GetWarnings();
        return read;
    }

    Vector<DetachedNode> ReadSceneNodesDetached(pugi::xml_node sceneEl, NodeFileLoaderRef loader, DiagnosticsMode diagnostics, StringView what) {
        Vector<DetachedNode> nodes;
        const pugi::xml_node nodesEl = sceneEl.child(kNodesElementName.data());
        for (pugi::xml_node node = nodesEl.child(kNodeElementName.data()); node; node = node.next_sibling(kNodeElementName.data())) {
            nodes.push_back(ReadNodeDetached(node, loader, diagnostics, what));
        }
        return nodes;
    }

}  // namespace BECore
