#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstddef>

namespace BECore {

    class ControlService;
    class Scene;
    class SceneEditHistory;
    class SceneNode;

    /// Error codes of the scene methods (the common ones are in ControlErrors, the ones of a field access in PropertyErrorCode)
    namespace SceneControlErrors {
        inline constexpr StringView kNoScene = "no_scene";
        inline constexpr StringView kNodeNotFound = "node_not_found";
        inline constexpr StringView kComponentNotFound = "component_not_found";
        inline constexpr StringView kComponentExists = "component_exists";
        inline constexpr StringView kGeneratedNode = "generated_node";
        inline constexpr StringView kSnapshotTooLarge = "snapshot_too_large";
        inline constexpr StringView kBadSnapshot = "bad_snapshot";
        inline constexpr StringView kBadLayout = "bad_layout";
    }  // namespace SceneControlErrors

    namespace SceneControlLimits {
        /// Nodes `scene_tree` lists when the client names no limit
        inline constexpr size_t kDefaultTreeNodes = 500;
        /// The largest `limit` of `scene_tree`
        inline constexpr size_t kMaxTreeNodes = 5000;
        /// The largest `count` of `scene_duplicate_node`
        inline constexpr size_t kMaxCopies = 256;
    }  // namespace SceneControlLimits

    /// The scene the methods work on, asked on every request; null while there is none
    using SceneProvider = MoveOnlyFunction<Scene*()>;

    /// Every loaded scene, the inactive ones too, asked on every request (`SceneManager::GetScenes()`); empty while there is no manager
    using SceneListProvider = MoveOnlyFunction<Span<const IntrusivePtr<Scene>>()>;

    /// Whether the program is being authored, asked on every request that depends on it: only then does a client's new name go into the PoolString pool,
    /// which never frees
    using SceneAuthoringProvider = MoveOnlyFunction<bool()>;

    /**
     * @brief Registers the control API methods that reach the nodes of a scene: `scene_tree`, `scene_get` and `scene_set`. They take a node by its
     * path (a string, SceneNodePath.h) or by its id (an integer, SceneNode::GetRuntimeId()). Without @p authoring it is never the authoring mode.
     *
     * A write of an authored node is a step of @p history, `CoreManager::GetSceneEditHistory()` when it is null (asked at each call).
     * Shapes and codes: `.claude/rules/control-scene-api.md`. Registering twice replaces the handlers.
     */
    void RegisterSceneControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring = {}, SceneEditHistory* history = nullptr);

    /**
     * @brief Says that the control call of @p service running now touched @p node, or a component (its type name) and a field of it.
     *
     * For a method of a game that changes or acts on a node, before its answer: the editor shows the user where the client was. The rules are those of
     * ControlService::ReportTouch, so outside a call and for a call with no client nothing is recorded; a change made after the call takes the
     * overload of ReportTouch() that names the client, with SceneNode::GetRuntimeId().
     */
    void ReportNodeTouched(ControlService& service, const SceneNode& node, StringView component = {}, StringView field = {}, uint32_t index = 0);

    /// ReportNodeTouched() over the service of CoreManager
    void ReportNodeTouched(const SceneNode& node, StringView component = {}, StringView field = {}, uint32_t index = 0);

}  // namespace BECore
