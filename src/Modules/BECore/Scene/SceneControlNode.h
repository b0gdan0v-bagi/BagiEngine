#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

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

    /// The node a SceneNodeRef names
    struct NamedSceneNode {
        SceneNode* node = nullptr;
        uint64_t id = 0;
        /// The `node` of an answer: the path as the request wrote it, or, for a request by id, the path of the node when it was found
        String path;
    };

    /// The scene of @p activeScene now, or the `no_scene` of none
    [[nodiscard]] std::expected<Scene*, ControlError> RequireActiveScene(SceneProvider& activeScene);

    /// The member @p key of @p params that names a node, or the `invalid_params` of a member that is absent or neither form
    [[nodiscard]] std::expected<SceneNodeRef, ControlError> RequireParamNode(JsonView params, StringView key = "node");

    /**
     * @brief The node @p ref names below the root of @p scene
     *
     * The root itself has no name here: an id of it is `node_not_found`, as is the id of a node that is not in this scene's tree. A bad path
     * is `invalid_params`, whose message calls the member @p key.
     */
    [[nodiscard]] std::expected<NamedSceneNode, ControlError> RequireSceneNode(Scene& scene, SceneNodeRef ref, StringView key = "node");

    /**
     * @brief RequireSceneNode() below any root: a refusal calls the tree @p treeKind and @p treeName (`scene 'Main'`)
     */
    [[nodiscard]] std::expected<NamedSceneNode, ControlError> RequireNodeBelow(SceneNode& root, SceneNodeRef ref, StringView treeKind, StringView treeName, StringView key = "node");

    /// The `generated_node` of a node that a save leaves out with what is done to it: itself or one above it is generated (SceneNode::IsGenerated())
    [[nodiscard]] std::expected<void, ControlError> RequireAuthoredNode(const NamedSceneNode& named);

    /// The member `parent`: no ref for the scene root, which `null` names, and an absent member too unless it is @p required
    [[nodiscard]] std::expected<Optional<SceneNodeRef>, ControlError> ReadParamParent(JsonView params, bool required = false);

    /// The node @p ref names as the `parent` of others; the root of @p scene without one
    [[nodiscard]] std::expected<NamedSceneNode, ControlError> RequireParentNode(Scene& scene, Optional<SceneNodeRef> ref);

    /**
     * @brief `invalid_params` when a subtree of @p height levels (1: a leaf) below @p parent would be deeper than a path names
     *
     * Such a tree is out of reach of the requests, and the walks of a tree recurse once per level.
     */
    [[nodiscard]] std::expected<void, ControlError> RequireDepth(const SceneNode& parent, size_t height);

    /// What a client may call a node; the error says what is asked of one that is not, to follow the name of the member that held it
    [[nodiscard]] std::expected<void, String> CheckClientNodeName(StringView name);

    /**
     * @brief The PoolString of a name a client gave: one the pool holds, or, while @p authoring, a new one; else `interning`, with nothing interned
     *
     * The pool never frees: a handler has bounded the length of @p name and calls this after every other check of its request.
     */
    [[nodiscard]] std::expected<PoolString, ControlError> RequireClientName(StringView name, bool authoring);

}  // namespace BECore
