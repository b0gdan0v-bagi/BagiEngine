#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneControlPutComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class Scene;
    class SceneEditHistory;

    /// What a put writes into one node that is in the scene
    struct NodePut {
        SceneNode* node = nullptr;
        Optional<PoolString> name;
        Optional<int32_t> layer;
    };

    /// A component a put gives a node that is in the scene: loaded, not initialized
    struct AddedComponent {
        IntrusivePtr<IComponent> component;
        size_t at = 0;  ///< its place among the components of the node after the put
    };

    /// What a put takes from the components of a node that is in the scene and what it gives it; those that stay keep their order
    struct ComponentListPut {
        IntrusivePtr<SceneNode> node;
        SmallVector<StringView, 4> removed;  ///< class names (static storage)
        Vector<AddedComponent> added;        ///< in the order of their places
    };

    /// A node as it stands among the children of another after the put
    struct PlacedNode {
        IntrusivePtr<SceneNode> node;
        /// The node is made by the put: it is in no scene, and `components` are its own, loaded and not initialized
        bool isNew = false;
        Vector<IntrusivePtr<IComponent>> components;
    };

    /// The authored children a node has after the put, in their order
    struct ChildListPut {
        IntrusivePtr<SceneNode> parent;
        Vector<PlacedNode> children;
    };

    /// Everything a put changes, found before the first change
    struct ScenePutPlan {
        Vector<NodePut> nodes;
        Vector<ComponentPut> components;
        Vector<ComponentListPut> componentLists;
        /// Those that differ from now. A parent stands ahead of every list below it, the order that places each node under parents that are at their places
        Vector<ChildListPut> childLists;
        /// The nodes no entry names, to take out once everything is placed; none of them is below another
        Vector<IntrusivePtr<SceneNode>> removed;
        /// Every authored node the put takes out: those of `removed` and what stays below them, a parent ahead of its children
        Vector<IntrusivePtr<SceneNode>> leaving;
        /// The runtime ids of the new nodes, a parent before its children, in the order of the snapshot
        Vector<uint64_t> added;

        [[nodiscard]] bool IsEmpty() const {
            return nodes.empty() && components.empty() && componentLists.empty() && childLists.empty() && removed.empty();
        }
    };

    /**
     * @brief Compares @p given, a snapshot entry of @p target, with its entry now, @p live, and says what a put writes; changes nothing
     *
     * The shapes, the rules and the codes: `.claude/rules/control-scene-api.md`.
     *
     * @param isRoot @p target is the root of the scene, whose entry is its `children` alone
     * @param live What WriteSceneNodeSnapshot() or WriteSceneRootSnapshot() writes of @p target now, at all levels
     * @param names How a name the pool does not hold is treated. Only Intern adds one, so it is the mode of a put that has passed the check under
     * SkipUnknown, whose plan is not one to apply
     */
    [[nodiscard]] std::expected<ScenePutPlan, ControlError> PlanScenePut(SceneNode& target, bool isRoot, JsonView live, JsonView given, PoolNameMode names);

    /**
     * @brief The components that the `components` member @p entries of a new node gives, each loaded and not initialized, under the rules of a new node of
     * a put; changes nothing. @p names as PlanScenePut() takes it
     */
    [[nodiscard]] std::expected<Vector<IntrusivePtr<IComponent>>, ControlError> LoadNewNodeComponents(JsonView entries, PoolNameMode names);

    /// Puts the new node of @p placed with its components below @p parent at @p at, as a step of @p history
    [[nodiscard]] bool InsertNewNode(Scene& scene, SceneEditHistory& history, PlacedNode& placed, SceneNode& parent, size_t at);

}  // namespace BECore
