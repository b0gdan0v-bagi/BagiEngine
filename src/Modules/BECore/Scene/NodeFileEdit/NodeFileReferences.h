#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <expected>

// The references that name a node which an instance of its own node file replaces (ReplaceNodeByNodeFile)
namespace BECore {

    class Scene;
    class SceneEditHistory;
    class SceneNode;

    /// A reference held outside the replaced node that names it or a node below it
    struct FollowedReference {
        SceneNode* holder = nullptr;         ///< outside the replaced subtree
        IntrusivePtr<IComponent> component;  ///< of `holder`, the one with the field
        String field;                        ///< the property path below the component, `targets[2]`
        PoolString text;                     ///< as written ahead of the replacement
        SceneNode* target = nullptr;         ///< what it names: in the replaced subtree, after MapToInstance() in the instance
    };

    /**
     * @brief The references of @p scene, soft and dormant ones too, that are held outside @p node and name it or a node below it
     *
     * @return Why the first of them that cannot be written anew cannot: its holder is generated or locked, it is a field of the node itself, its target is
     * one no file holds, or its text is that of the node file of an instance around the holder. Changes nothing
     */
    [[nodiscard]] std::expected<Vector<FollowedReference>, String> CollectFollowedReferences(Scene& scene, const SceneNode& node, NodeFileLoaderRef loader);

    /// Points every target at the node at the same place below @p instance, which holds the data of @p node; false when one has no such node
    [[nodiscard]] bool MapToInstance(Vector<FollowedReference>& references, const SceneNode& node, SceneNode& instance);

    /**
     * @brief Writes each reference anew to name its target, ids given to the instance included, as edits of the group open on @p history
     *
     * @return False, with no field written, when a target cannot be named; the group is then to be taken back
     */
    [[nodiscard]] bool RewriteReferences(SceneEditHistory& history, Scene& scene, const Vector<FollowedReference>& references);

}  // namespace BECore
