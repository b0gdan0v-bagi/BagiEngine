#include "NodeFileFromNode.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDepth.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>

namespace BECore {

    namespace {

        constexpr StringView kConfigFolder = "config/";
        constexpr StringView kBinaryExtension = ".bin";
        constexpr StringView kNodesFolder = "nodes/";

        bool IsRefCharacter(char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        }

        String Refusal(const SceneNode& node, StringView reason) {
            return Format("'{}' cannot become a node file: {}", node.GetName().ToStringView(), reason);
        }

        String FileVirtualPath(StringView ref, StringView extension) {
            return Format("{}{}{}", kConfigFolder, ref, extension);
        }

    }  // namespace

    std::expected<void, String> CheckNodeForFile(const Scene& scene, const SceneNode& node) {
        if (node.TryGetScene() != &scene) {
            return std::unexpected(Refusal(node, "it is not in this scene"));
        }
        if (node.GetParent() == nullptr) {
            return std::unexpected(Refusal(node, "it is the root of the scene"));
        }
        if (!node.GetSourceRef().Empty()) {
            return std::unexpected(Refusal(node, Format("it is an instance of '{}': edit that node file (Apply to prefab) instead of copying it", node.GetSourceRef().ToStringView())));
        }
        for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
            if (!above->GetSourceRef().Empty()) {
                return std::unexpected(
                    Refusal(node, Format("it is part of the instance '{}' of '{}': edit that node file instead", above->GetName().ToStringView(), above->GetSourceRef().ToStringView())));
            }
        }
        for (const SceneNode* at = &node; at != nullptr; at = at->GetParent()) {
            if (at->IsGenerated()) {
                return std::unexpected(
                    Refusal(node, at == &node ? String("it is generated at run time and its maker makes it again") : Format("it is below the generated node '{}'", at->GetName().ToStringView())));
            }
        }
        for (const SceneNode* at = &node; at != nullptr; at = at->GetParent()) {
            if (at->HasEditorFlag(EditorFlags::Locked)) {
                return std::unexpected(Refusal(node, at == &node ? String("it is locked") : Format("it is below the locked node '{}'", at->GetName().ToStringView())));
            }
        }
        return {};
    }

    String NotANodeRefText(StringView ref) {
        return Format("'{}' is not a node file reference: segments of letters, digits, '_' and '-' separated by '/', such as nodes/Hud", ref);
    }

    std::expected<PoolString, String> ValidateNewNodeFileRef(const FileSystem& fileSystem, StringView ref) {
        if (!IsValidNodeRef(ref)) {
            return std::unexpected(NotANodeRefText(ref));
        }
        for (const StringView extension : {kNodeFileExtension, kBinaryExtension}) {
            if (fileSystem.Exists(FileVirtualPath(ref, extension))) {
                return std::unexpected(Format("the node file '{}' exists already: pick another name", ref));
            }
        }
        return PoolString::Intern(ref);
    }

    String DefaultNodeFileRef(const SceneNode& node) {
        const StringView name = node.GetName().ToStringView();
        String ref(kNodesFolder);
        bool anyKept = false;
        for (const char ch : name) {
            anyKept = anyKept || IsRefCharacter(ch);
            ref.push_back(IsRefCharacter(ch) ? ch : '_');
        }
        return anyKept ? ref : String();
    }

    std::expected<void, String> MakeNodeFileDocument(const SceneNode& node, NodeFileLoaderRef loader, pugi::xml_document& out) {
        out.reset();
        // The file does not exist yet, so no reference below the node can close a cycle through it: the chain is empty
        Vector<LostNodeLink> lost;
        AppendInlineNodeElement(out, node, loader, {}, lost);
        if (!lost.empty()) {
            return std::unexpected(
                Refusal(node, Format("the link of the instance '{}' to its node file cannot be kept in the file: {}", lost.front().node->GetName().ToStringView(), lost.front().reason)));
        }

        Vector<String> dropped;
        const IntrusivePtr<SceneNode> loaded = LoadFileNode(out.document_element(), loader, {}, node.GetName().ToStringView(), &dropped);
        if (!loaded || !dropped.empty() || !HoldsSameData(node, *loaded)) {
            return std::unexpected(Refusal(node, "what it holds does not load back as it is, and the file would lose data"));
        }

        // After the proof: the loaders take the version off a file before they read it, so the text that was proven is the text without it
        out.document_element().prepend_attribute(kContentVersionAttribute.data()).set_value(kContentVersion);
        return {};
    }

    std::expected<Path, String> WriteNodeFile(const FileSystem& fileSystem, PoolString ref, const pugi::xml_document& document) {
        const String virtualPath = FileVirtualPath(ref.ToStringView(), kNodeFileExtension);
        if (fileSystem.Exists(virtualPath)) {
            return std::unexpected(Format("the node file '{}' exists already", ref.ToStringView()));
        }
        const Path inLayer = fileSystem.PathInTopLayer(virtualPath);
        if (inLayer.Empty()) {
            return std::unexpected(Format("there is no folder to write '{}' into", virtualPath));
        }
        const Path target = fileSystem.WriteTarget(inLayer);
        if (FindTooDeepElement(document)) {
            return std::unexpected(Format("'{}' would be nested deeper than {} elements", ref.ToStringView(), ReaderLimits::kMaxXmlNesting));
        }

        XmlDocument text;
        text.LoadFromNode(document.document_element());
        const String written = text.ToText();
        if (written.size() > ReaderLimits::kMaxXmlDocumentBytes) {
            return std::unexpected(Format("'{}' would be over the {} bytes of an XML document", ref.ToStringView(), ReaderLimits::kMaxXmlDocumentBytes));
        }
        if (auto made = CreateDirectories(target.Parent().View()); !made) {
            return std::unexpected(Format("the folder of '{}' cannot be made: {}", ref.ToStringView(), made.error()));
        }
        if (auto saved = WriteFileAtomically(target.View(), written); !saved) {
            return std::unexpected(Format("'{}' cannot be written: {}", target.View(), saved.error()));
        }
        NoteProjectFileWritten(fileSystem, target);
        return target;
    }

}  // namespace BECore
