#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class Scene;
    class SceneNode;

    /**
     * @brief The `node` member of a scene method as the client wrote it: a path (a JSON string, SceneNodePath.h) or an id (a JSON integer,
     * SceneNode::GetRuntimeId())
     *
     * The JSON type alone tells them apart, so a node whose name is digits stays reachable by its path.
     */
    struct SceneNodeRef {
        String path;      // read only when there is no id
        uint64_t id = 0;  // 0 for a path: no node has that id
    };

    /// The node a SceneNodeRef names in a scene
    struct NamedSceneNode {
        SceneNode* node = nullptr;
        uint64_t id = 0;
        /// The `node` of an answer: the path as the request wrote it, or, for a request by id, the path of the node when it was found
        String path;
    };

    /// The `node` member of @p params, or the `invalid_params` of a member that is absent or neither form
    [[nodiscard]] std::expected<SceneNodeRef, ControlError> RequireParamNode(JsonView params);

    /**
     * @brief The node @p ref names below the root of @p scene
     *
     * The root itself has no name here: an id of it is `node_not_found`, as is the id of a node that is not in this scene's tree. A bad path
     * is `invalid_params`.
     */
    [[nodiscard]] std::expected<NamedSceneNode, ControlError> RequireSceneNode(Scene& scene, SceneNodeRef ref);

}  // namespace BECore
