#include "SceneControlNode.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>

namespace BECore {

    namespace {

        constexpr StringView kNodeParam = "node";

        SceneNode* FindBelow(SceneNode& root, uint64_t id) {
            for (const auto& child : root.GetChildren()) {
                if (SceneNode* const found = FindNodeByRuntimeId(*child, id)) {
                    return found;
                }
            }
            return nullptr;
        }

    }  // namespace

    std::expected<SceneNodeRef, ControlError> RequireParamNode(JsonView params) {
        if (const Optional<JsonView> member = FindParam(params, kNodeParam)) {
            SceneNodeRef ref;
            if (member->ReadText(ref.path)) {
                return ref;
            }
            if (const Optional<int64_t> id = member->AsInt64(); id && *id > 0) {
                ref.id = static_cast<uint64_t>(*id);
                return ref;
            }
        }
        return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' has to be a path (a string) or the id of a node (an integer of 1 or more)", kNodeParam)));
    }

    std::expected<NamedSceneNode, ControlError> RequireSceneNode(Scene& scene, SceneNodeRef ref) {
        if (ref.id != 0) {
            SceneNode* const node = FindBelow(scene.GetRootNode(), ref.id);
            if (node == nullptr) {
                return std::unexpected(MakeControlError(SceneControlErrors::kNodeNotFound, Format("there is no node with id {} in scene '{}'", ref.id, scene.GetName().ToStringView())));
            }
            NamedSceneNode named{node, ref.id, {}};
            AppendSceneNodePath(named.path, *node);
            return named;
        }
        const auto found = FindSceneNodeByPath(scene.GetRootNode(), ref.path);
        if (!found) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}': {}", kNodeParam, found.error())));
        }
        if (*found == nullptr) {
            return std::unexpected(MakeControlError(SceneControlErrors::kNodeNotFound, Format("there is no node '{}' in scene '{}'", ShownClientText(ref.path), scene.GetName().ToStringView())));
        }
        return NamedSceneNode{*found, (*found)->GetRuntimeId(), std::move(ref.path)};
    }

}  // namespace BECore
