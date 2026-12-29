#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <expected>

// The references that an edit of the tree would take from their node: New Node File (ReplaceNodeByNodeFile) and a move
namespace BECore {

    class Scene;
    class SceneEditHistory;
    class SceneNode;

    /// A reference that has to be written anew to stay on its node
    struct FollowedReference {
        SceneNode* holder = nullptr;
        IntrusivePtr<IComponent> component;  ///< of `holder`, the one with the field
        String field;                        ///< the property path below the component, `targets[2]`
        PoolString text;                     ///< as written ahead of the edit
        SceneNode* target = nullptr;         ///< what it has to name; for a replacement, after MapToInstance() in the instance

        /// The name of the reflected field that the property path @p path is, or is below
        [[nodiscard]] static StringView ReflectedFieldOf(StringView path) {
            return path.substr(0, path.find_first_of(".["));
        }

        [[nodiscard]] StringView GetReflectedField() const {
            return ReflectedFieldOf({field.data(), field.size()});
        }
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
     * A text is found by its component, the reflected field and what it says, not by its place: the edit may have shifted the elements of a list.
     *
     * @return False, with no field written, when a target cannot be named; the group is then to be taken back
     */
    [[nodiscard]] bool RewriteReferences(SceneEditHistory& history, Scene& scene, const Vector<FollowedReference>& references);

    /// One move of an edit, with the arguments of Scene::MoveNode
    struct PlannedMove {
        SceneNode* node = nullptr;
        /// In the scene, the root when null. For a parent the edit has yet to make: the nearest node above it that is there, which has the same id scope
        SceneNode* newParent = nullptr;
        size_t index = 0;
    };

    /**
     * @brief The references of @p scene that @p moves, made in their order, would leave naming another node or none
     *
     * @param isDropped True for a reference that the edit takes out or writes over, which is then not looked at
     * @return Those for RewriteReferences() once the nodes have moved, or why the first that cannot be written anew cannot. Changes nothing: the nodes
     * are moved to be asked, and put back
     */
    [[nodiscard]] std::expected<Vector<FollowedReference>, String> CollectReferencesBrokenByMoves(Scene& scene, Span<const PlannedMove> moves, NodeFileLoaderRef loader,
                                                                                                  FunctionRef<bool(const FollowedReference&)> isDropped);

    /// Whether @p component, in a scene or not, holds the text of @p reference in the reflected field that has it
    [[nodiscard]] bool HoldsReference(IComponent& component, const FollowedReference& reference);

    /**
     * @brief SceneEditHistory::MoveNode that keeps every reference of the scene on its node: an id is looked up in the scopes of where the holder and
     * the target stand, so a move into or out of an instance, or of an instance, can leave a text naming nothing or another node
     *
     * Those texts are written anew in the step of the move, which joins an open group. References held inside the moved subtree count too.
     *
     * @return True when the node moved, false when it stays (refused by Scene::MoveNode, or at that place already). The reason when one reference
     * cannot be written anew: tree, ids, history and journal are then as they were
     */
    [[nodiscard]] std::expected<bool, String> MoveNodeKeepingReferences(SceneEditHistory& history, Scene& scene, SceneNode& node, SceneNode* newParent, size_t index, NodeFileLoaderRef loader);

}  // namespace BECore
