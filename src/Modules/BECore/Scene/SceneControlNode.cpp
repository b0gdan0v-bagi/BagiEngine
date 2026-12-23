#include "SceneControlNode.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>

namespace BECore {

    namespace {

        constexpr StringView kParentParam = "parent";

        /// The segments of the path of @p node: 0 for the root
        size_t DepthOf(const SceneNode& node) {
            size_t depth = 0;
            for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
                ++depth;
            }
            return depth;
        }

        SceneNode* FindBelow(SceneNode& root, uint64_t id) {
            for (const auto& child : root.GetChildren()) {
                if (SceneNode* const found = FindNodeByRuntimeId(*child, id)) {
                    return found;
                }
            }
            return nullptr;
        }

    }  // namespace

    std::expected<Scene*, ControlError> RequireActiveScene(SceneProvider& activeScene) {
        Scene* const scene = activeScene ? activeScene() : nullptr;
        if (scene == nullptr) {
            return std::unexpected(MakeControlError(SceneControlErrors::kNoScene, "there is no active scene"));
        }
        return scene;
    }

    std::expected<SceneNodeRef, ControlError> RequireParamNode(JsonView params, StringView key) {
        if (const Optional<JsonView> member = FindParam(params, key)) {
            SceneNodeRef ref;
            if (member->ReadText(ref.path)) {
                return ref;
            }
            if (const Optional<int64_t> id = member->AsInt64(); id && *id > 0) {
                ref.id = static_cast<uint64_t>(*id);
                return ref;
            }
        }
        return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' has to be a path (a string) or the id of a node (an integer of 1 or more)", key)));
    }

    std::expected<NamedSceneNode, ControlError> RequireSceneNode(Scene& scene, SceneNodeRef ref, StringView key) {
        return RequireNodeBelow(scene.GetRootNode(), std::move(ref), "scene", scene.GetName().ToStringView(), key);
    }

    std::expected<NamedSceneNode, ControlError> RequireNodeBelow(SceneNode& root, SceneNodeRef ref, StringView treeKind, StringView treeName, StringView key) {
        if (ref.id != 0) {
            SceneNode* const node = FindBelow(root, ref.id);
            if (node == nullptr) {
                return std::unexpected(MakeControlError(SceneControlErrors::kNodeNotFound, Format("there is no node with id {} in {} '{}'", ref.id, treeKind, treeName)));
            }
            NamedSceneNode named{node, ref.id, {}};
            AppendSceneNodePath(named.path, *node);
            return named;
        }
        const auto found = FindSceneNodeByPath(root, ref.path);
        if (!found) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}': {}", key, found.error())));
        }
        if (*found == nullptr) {
            return std::unexpected(MakeControlError(SceneControlErrors::kNodeNotFound, Format("there is no node '{}' in {} '{}'", ShownClientText(ref.path), treeKind, treeName)));
        }
        return NamedSceneNode{*found, (*found)->GetRuntimeId(), std::move(ref.path)};
    }

    std::expected<void, ControlError> RequireAuthoredNode(const NamedSceneNode& named) {
        for (const SceneNode* node = named.node; node != nullptr; node = node->GetParent()) {
            if (node->IsGenerated()) {
                return std::unexpected(MakeControlError(SceneControlErrors::kGeneratedNode,
                                                        Format("node '{}' is made at run time, or is below such a node: a save would leave the edit out", ShownClientText(named.path))));
            }
        }
        return {};
    }

    std::expected<Optional<SceneNodeRef>, ControlError> ReadParamParent(JsonView params, bool required) {
        const Optional<JsonView> member = FindParam(params, kParentParam);
        if (!member && required) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' has to name a node, or be null for the scene root", kParentParam)));
        }
        if (!member || member->IsNull()) {
            return Optional<SceneNodeRef>{};
        }
        auto ref = RequireParamNode(params, kParentParam);
        if (!ref) {
            return std::unexpected(std::move(ref.error()));
        }
        return Optional<SceneNodeRef>{std::move(*ref)};
    }

    std::expected<NamedSceneNode, ControlError> RequireParentNode(Scene& scene, Optional<SceneNodeRef> ref) {
        if (!ref) {
            return NamedSceneNode{&scene.GetRootNode(), scene.GetRootNode().GetRuntimeId(), {}};
        }
        return RequireSceneNode(scene, std::move(*ref), kParentParam);
    }

    std::expected<void, ControlError> RequireDepth(const SceneNode& parent, size_t height) {
        if (DepthOf(parent) + height > SceneNodePathLimits::kMaxSegments) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("the tree would be deeper than the {} levels a path names", SceneNodePathLimits::kMaxSegments)));
        }
        return {};
    }

    std::expected<void, String> CheckClientNodeName(StringView name) {
        if (name.size() > SceneNode::kMaxNameBytes || HasControlCharacter(name) || name.find_first_not_of(' ') == StringView::npos) {
            return std::unexpected(Format("has to be 1 to {} bytes, not all spaces, with no control character", SceneNode::kMaxNameBytes));
        }
        return {};
    }

    std::expected<PoolString, ControlError> RequireClientName(StringView name, bool authoring) {
        if (const Optional<PoolString> known = PoolString::Find(name)) {
            return *known;
        }
        if (!authoring) {
            return std::unexpected(MakePropertyControlError(
                {PropertyErrorCode::interning, "outside the editor run mode a node takes only a name the program already knows, so that a client cannot grow the string pool"}));
        }
        return PoolString::Intern(name);
    }

}  // namespace BECore
