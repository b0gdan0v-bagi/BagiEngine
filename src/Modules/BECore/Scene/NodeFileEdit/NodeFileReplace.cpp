#include "NodeFileReplace.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scene/NodeFileEdit/NodeFileFromNode.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReferences.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>

namespace BECore {

    namespace {

        size_t IndexAmongSiblings(const SceneNode& node) {
            const SceneNode::ChildList& siblings = node.GetParent()->GetChildren();
            for (size_t index = 0; index < siblings.size(); ++index) {
                if (siblings[index].Get() == &node) {
                    return index;
                }
            }
            return siblings.size();
        }

    }  // namespace

    std::expected<SceneNode*, String> ReplaceNodeByNodeFile(SceneEditHistory& history, Scene& scene, SceneNode& node, PoolString ref, const FileSystem& fileSystem, NodeFileLoaderRef loader) {
        if (history.GetOpenGroup() != nullptr) {
            return std::unexpected(String("a group of edits is open: end it before a node becomes a node file"));
        }
        if (auto checked = CheckNodeForFile(scene, node); !checked) {
            return std::unexpected(eastl::move(checked.error()));
        }
        const std::expected<PoolString, String> validRef = ValidateNewNodeFileRef(fileSystem, ref.ToStringView());
        if (!validRef) {
            return std::unexpected(validRef.error());
        }
        pugi::xml_document text;
        if (auto made = MakeNodeFileDocument(node, loader, text); !made) {
            return std::unexpected(eastl::move(made.error()));
        }
        std::expected<Vector<FollowedReference>, String> references = CollectFollowedReferences(scene, node, loader);
        if (!references) {
            return std::unexpected(eastl::move(references.error()));
        }
        const std::expected<Path, String> file = WriteNodeFile(fileSystem, *validRef, text);
        if (!file) {
            return std::unexpected(file.error());
        }

        // The written file is the only thing outside the scene: a refusal after this point takes it away again
        const auto undoAll = [&](String why) -> std::expected<SceneNode*, String> {
            [[maybe_unused]] const auto removed = RemoveFile(file->View());
            return std::unexpected(eastl::move(why));
        };

        // Keeps the node alive past RemoveNode: the refusal below still names it
        const IntrusivePtr<SceneNode> old(&node);
        SceneNode* const parent = node.GetParent();
        const size_t index = IndexAmongSiblings(node);

        pugi::xml_document reference;
        reference.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(validRef->CStr());
        const IntrusivePtr<SceneNode> instance = scene.InstantiateNode(reference.document_element(), loader, parent, index);
        if (!instance) {
            return undoAll(Format("the new node file '{}' cannot be instantiated", validRef->ToStringView()));
        }
        instance->SetGenerated(false);
        if (!HoldsSameData(node, *instance) || !MapToInstance(*references, node, *instance)) {
            parent->RemoveChild(instance.Get());
            return undoAll(Format("the instance of '{}' does not hold the data of '{}'", validRef->ToStringView(), node.GetName().ToStringView()));
        }

        history.BeginGroup(scene, Format("New node file {}", validRef->ToStringView()));
        if (!history.RecordAddedNode(scene, *instance)) {
            parent->RemoveChild(instance.Get());
            history.EndGroup();
            return undoAll(String("the instance could not be recorded"));
        }
        if (!history.RemoveNode(scene, node) || !RewriteReferences(history, scene, *references)) {
            history.RollbackGroup(scene);
            return undoAll(Format("'{}' could not be replaced", node.GetName().ToStringView()));
        }
        history.EndGroup();
        return instance.Get();
    }

}  // namespace BECore
