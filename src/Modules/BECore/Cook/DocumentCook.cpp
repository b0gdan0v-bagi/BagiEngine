#include "DocumentCook.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Cook/ContentCooker.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneDetachedRead.h>
#include <BECore/Scene/SceneNodeInstance.h>

namespace BECore {

    namespace {

        /// A part of a scene that was read: what the read said, else the object written into a serializer of its own
        template <typename TObject>
        void CookScenePart(StringView node, const TObject& object, const Vector<DeserializeError>& errors, const Vector<DeserializeError>& warnings, Vector<SceneCookFinding>& findings) {
            Vector<String> messages;
            AppendFindings(errors, messages);
            AppendFindings(warnings, messages);
            if (messages.empty()) {
                BinarySerializer dropped;
                object.Serialize(dropped);
            }
            for (String& message : messages) {
                findings.push_back({String(node), eastl::move(message)});
            }
        }

    }  // namespace

    void CookNodeDocument(StringView stem, const XmlNode& root, StringView ref, NodeFileLoaderRef loader, BinarySerializer& writer, Vector<String>& findings) {
        if (const auto version = CheckContentVersion(root.GetPugiNode(), Format("Config '{}'", stem)); !version) {
            findings.push_back(version.error());
            return;
        }
        if (root.GetPugiNode().attribute(kNodeRefAttribute.data())) {
            findings.push_back("the node of a node file cannot be a reference itself");
            return;
        }
        const size_t before = findings.size();
        pugi::xml_document copy;
        const pugi::xml_node expanded = copy.append_copy(root.GetPugiNode());
        const Array<StringView, 1> chain{ref};
        const NodeExpansion nested = ExpandChildReferences(expanded, loader, ref.empty() ? NodeFileChain{} : NodeFileChain{chain.data(), chain.size()}, true);
        findings.insert(findings.end(), nested.errors.begin(), nested.errors.end());
        findings.insert(findings.end(), nested.warnings.begin(), nested.warnings.end());

        XmlDeserializer reader;
        reader.SetStrictLayout(ConfigManager::IsStrictLayout());
        // Without a reference below, the document itself is read: only it knows the lines of its findings
        if (!reader.LoadFromXmlNode(nested.expanded == 0 && nested.errors.empty() ? root : XmlNode{expanded})) {
            findings.push_back("the document cannot be read");
            return;
        }
        reader.SetDiagnostics(DiagnosticsMode::Error);
        reader.NoteKnownKey(kContentVersionAttribute);
        const IntrusivePtr<SceneNode> node = DeserializeNode(reader, stem);
        reader.FinishLoad();
        AppendFindings(reader, findings);
        if (findings.size() != before) {
            return;
        }
        // The binary form of the root node carries no type, so a subclass would load as a plain SceneNode
        if (node->GetTypeMeta() != SceneNode::GetStaticTypeMeta()) {
            findings.push_back(Format("the node is a '{}', and a node file cooks only as a SceneNode", node->GetTypeMeta().typeName));
            return;
        }
        if (!WriteContentStamp(writer, kNodeRootType)) {
            findings.push_back(Format("the type '{}' is not reflected in this program", kNodeRootType));
            return;
        }
        node->Serialize(writer);
    }

    void CookNodeDocument(StringView stem, const XmlNode& root, BinarySerializer& writer, Vector<String>& findings) {
        const auto noFiles = [](StringView, pugi::xml_document&, String& error) {
            error = "this cook was given no node files to read";
            return false;
        };
        CookNodeDocument(stem, root, {}, noFiles, writer, findings);
    }

    Vector<SceneCookFinding> CookSceneElement(pugi::xml_node configRoot, pugi::xml_node sceneEl, NodeFileLoaderRef loader, StringView stem) {
        Vector<SceneCookFinding> findings;
        const String what = Format("Config '{}'", stem);
        if (const auto version = CheckContentVersion(configRoot, StringView(what)); !version) {
            findings.push_back({{}, version.error()});
            return findings;
        }
        const DetachedSceneFields fields = ReadSceneFieldsDetached(sceneEl, DiagnosticsMode::Error);
        CookScenePart({}, *fields.scene, fields.errors, fields.warnings, findings);
        for (const DetachedNode& read : ReadSceneNodesDetached(sceneEl, loader, DiagnosticsMode::Error, StringView(what))) {
            const String subject = read.ref.empty() ? String() : Format("the node reference '{}': ", read.ref);
            for (const String& warning : read.expansionWarnings) {
                findings.push_back({read.path, Format("{}{}", subject, warning)});
            }
            for (const String& error : read.nestedErrors) {
                findings.push_back({read.path, Format("{}{}", subject, error)});
            }
            if (read.node) {
                CookScenePart(StringView(read.path), *read.node, read.errors, read.warnings, findings);
            } else {
                findings.push_back({{}, Format("the node reference '{}' cannot be used: {}", read.ref, read.expansionError)});
            }
        }
        return findings;
    }

}  // namespace BECore
