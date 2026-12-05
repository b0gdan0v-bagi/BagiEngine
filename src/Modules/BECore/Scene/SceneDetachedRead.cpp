#include "SceneDetachedRead.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr const char* kTypeAttribute = "type";

        /// What the reader of a node says nothing about: the lists of its components and children are `no_factory` fields, so an unknown component
        /// loads as a plain IComponent and an unknown child as a plain node without a word, and a save writes those in their place. @p prefix is the
        /// property path of @p nodeEl below the node of the file
        void FindUnknownTypes(pugi::xml_node nodeEl, const String& prefix, Vector<DeserializeError>& errors) {
            const auto report = [&errors](String path, StringView type, StringView outcome) {
                errors.push_back({eastl::move(path), Format("Unknown factory type: '{}', so a load {} and a save loses the type", type, outcome)});
            };
            size_t index = 0;
            for (const pugi::xml_node component : nodeEl.child(kComponentsElementName.data()).children(kComponentElementName.data())) {
                const StringView type = component.attribute(kComponentTypeAttribute.data()).value();
                if (AbstractFactory<IComponent>::GetInstance().FindMeta(type) == nullptr) {
                    report(Format("{}components[{}].type", prefix, index), type, "makes a plain component");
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

        /// Reads @p element, a node with no reference left to expand, into @p read
        void ReadElementDetached(pugi::xml_node element, DiagnosticsMode diagnostics, StringView what, DetachedNode& read) {
            XmlDeserializer deserializer;
            deserializer.SetDiagnostics(diagnostics);
            if (deserializer.LoadFromXmlNode(XmlNode{element})) {
                read.node = DeserializeNode(deserializer, what);
                deserializer.FinishLoad();
            }
            read.errors = deserializer.GetErrors();
            read.warnings = deserializer.GetWarnings();
            FindUnknownTypes(element, {}, read.errors);
        }

        DetachedNode ReadNodeDetached(pugi::xml_node nodeEl, NodeFileLoaderRef loader, DiagnosticsMode diagnostics, StringView what) {
            DetachedNode read;
            pugi::xml_document expanded;
            pugi::xml_node element = nodeEl;
            // Only a `<node>` can be a reference or hold one (ExpandNodeReferences)
            const bool isNode = StringView(nodeEl.name()) == kNodeElementName;
            if (const pugi::xml_attribute ref = nodeEl.attribute(kNodeRefAttribute.data()); ref && isNode) {
                read.ref = ref.value();
                NestedNodeFindings nested;
                if (!ExpandNodeReference(nodeEl, loader, true, expanded, read.expansionError, &read.expansionWarnings, &nested)) {
                    return read;
                }
                read.nestedErrors = eastl::move(nested.errors);
                for (String& warning : nested.warnings) {
                    read.expansionWarnings.push_back(eastl::move(warning));
                }
                element = expanded.document_element();
            } else if (isNode) {
                const pugi::xml_node copy = expanded.append_copy(nodeEl);
                NodeExpansion below = ExpandChildReferences(copy, loader, {}, true);
                // Without a reference below, the element itself is read: only it knows the lines of its findings
                if (below.expanded != 0 || !below.errors.empty()) {
                    read.nestedErrors = eastl::move(below.errors);
                    read.expansionWarnings = eastl::move(below.warnings);
                    element = copy;
                }
            }
            ReadElementDetached(element, diagnostics, what, read);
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

    DetachedNode ReadNodeFileDetached(pugi::xml_node root, StringView ref, NodeFileLoaderRef loader, DiagnosticsMode diagnostics, StringView what) {
        pugi::xml_document copy;
        pugi::xml_node element = copy.append_copy(root);
        element.remove_attribute(kContentVersionAttribute.data());
        DetachedNode read;
        const Array<StringView, 1> chain{ref};
        NodeExpansion below = ExpandChildReferences(element, loader, ref.empty() ? NodeFileChain{} : NodeFileChain{chain.data(), chain.size()}, true);
        read.nestedErrors = eastl::move(below.errors);
        read.expansionWarnings = eastl::move(below.warnings);
        ReadElementDetached(element, diagnostics, what, read);
        return read;
    }

    DetachedNode ReadNodeFileDetached(pugi::xml_node root, DiagnosticsMode diagnostics, StringView what) {
        const auto noFiles = [](StringView, pugi::xml_document&, String& error) {
            error = "this read was given no node files";
            return false;
        };
        return ReadNodeFileDetached(root, {}, noFiles, diagnostics, what);
    }

    Vector<DetachedNode> ReadSceneNodesDetached(pugi::xml_node sceneEl, NodeFileLoaderRef loader, DiagnosticsMode diagnostics, StringView what) {
        Vector<DetachedNode> nodes;
        Vector<PoolString> names;  // of the nodes read so far
        const pugi::xml_node nodesEl = sceneEl.child(kNodesElementName.data());
        for (const pugi::xml_node node : nodesEl.children()) {
            if (node.type() != pugi::node_element) {
                continue;
            }
            DetachedNode& read = nodes.emplace_back(ReadNodeDetached(node, loader, diagnostics, what));
            if (read.node) {
                AppendSceneNodeSegment(read.path, *read.node);
                if (const auto earlier = eastl::count(names.begin(), names.end(), read.node->GetName()); earlier > 0) {
                    read.path += Format("[{}]", earlier);
                }
                names.push_back(read.node->GetName());
            }
        }
        return nodes;
    }

}  // namespace BECore
