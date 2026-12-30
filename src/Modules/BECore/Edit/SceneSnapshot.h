#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IComponent;
    class Scene;

    /// Where a node sits in its scene, without pointing at anything
    struct NodePlace {
        uint64_t parent = 0;  ///< `SceneNode::GetRuntimeId()`; 0 for a node without a parent
        size_t index = 0;     ///< among the children of the parent

        [[nodiscard]] bool operator==(const NodePlace&) const = default;
    };

    [[nodiscard]] NodePlace PlaceOf(const SceneNode& node);

    /// Appends to @p into the node files that @p node and every node above it were made from: those its data may come from
    void AppendSourceRefsUpFrom(const SceneNode& node, Vector<PoolString>& into);

    /// The place of @p component among the components of @p node, which holds it
    [[nodiscard]] size_t ComponentIndexOf(const SceneNode& node, const IComponent& component);

    /// The components of the class @p type that @p node holds
    [[nodiscard]] size_t CountOfClass(const SceneNode& node, StringView type);

    /// The place of @p component among the components of its class on @p node, which holds it: what the edit journal and the items of `InstanceOverrides` call the ordinal
    [[nodiscard]] uint32_t ComponentOrdinalOf(const SceneNode& node, const IComponent& component);

    /// The component of the class @p type at @p ordinal among those of it on @p node, the way back from ComponentOrdinalOf(); null when there is none
    [[nodiscard]] IComponent* FindComponentByOrdinal(const SceneNode& node, StringView type, uint32_t ordinal);

    /**
     * @brief What a removed node comes back from, with its subtree
     *
     * Data only: the XML of the nodes, and per node what no XML keeps (the runtime id, the editor flags, the generated flag, the source reference). A
     * generated descendant is not kept: the component that made it makes it again when the node is attached. Neither is state outside the reflected fields.
     */
    class NodeSnapshot {
    public:
        /// Holds nothing: Restore() refuses
        NodeSnapshot() = default;

        /// Of @p node, which has a parent
        [[nodiscard]] static NodeSnapshot Of(const SceneNode& node);

        /**
         * @brief Makes the node again through the loader and puts it into @p scene under its parent, at its index (clamped)
         *
         * @return The node; null, with nothing changed, when the parent is not in the scene, a node with the id is, or the XML cannot be read
         */
        [[nodiscard]] SceneNode* Restore(Scene& scene) const;

        /// Appends to @p into the runtime ids of the authored descendants of the node the snapshot holds
        void AppendIdsBelow(Vector<uint64_t>& into) const;

        /// Appends to @p into the node files the data held here may come from; nothing while it holds nothing
        void AppendSourceRefs(Vector<PoolString>& into) const;

        /// A copy that comes back under the node of runtime id @p parent, for a scene of the same shape as the one it was taken of (its root has another id)
        [[nodiscard]] NodeSnapshot Reparented(uint64_t parent) const;

        /// A copy that comes back at @p place instead of where the node stood
        [[nodiscard]] NodeSnapshot At(const NodePlace& place) const;

        /// A copy whose nodes come back with the editor flags that @p other holds for the same runtime ids
        [[nodiscard]] NodeSnapshot WithEditorFlagsOf(const NodeSnapshot& other) const;

        /**
         * @brief A copy that also holds what changed from @p from to @p to, two snapshots of the same node
         *
         * Told node by node (by runtime id), then component by component, field by field and, in a list whose elements say their class, element by
         * element: what @p to holds as @p from does stays as here, the rest is as @p to has it, removals included. A node has the editor flags of @p to.
         */
        [[nodiscard]] NodeSnapshot WithChanges(const NodeSnapshot& from, const NodeSnapshot& to) const;

        /// Whether the nodes of both are written the same and have the same runtime ids: a node swapped for an equal one differs. Places and editor flags are not compared
        [[nodiscard]] bool HoldsSameContent(const NodeSnapshot& other) const;

        /**
         * @brief Gives @p fresh, a node that was never in a scene and is to take the place of @p old, what no file holds of that one: the runtime ids and
         * the editor flags, those of @p old to @p fresh and below them those of the n-th authored child of a name to the n-th. A node without a partner
         * keeps its own
         */
        static void HandOver(const SceneNode& old, SceneNode& fresh);

    private:
        struct Kept {
            uint64_t id = 0;
            EditorFlags flags = EditorFlags::None;
            bool generated = false;
            PoolString sourceRef;
        };

        /// Notes @p node and then the descendants that go into the XML, in the order it holds them
        void Keep(const SceneNode& node);
        /// Gives @p node and its descendants what Keep() noted, from @p next on; false when there are more nodes than notes
        [[nodiscard]] bool GiveBack(SceneNode& node, size_t& next) const;

        NodePlace _place;
        String _xml;
        Vector<Kept> _nodes;
        Vector<PoolString> _above;  // the source references of the nodes above
    };

    /// What a removed component comes back from: the XML of its fields and its place. State outside the reflected fields is not kept
    class ComponentSnapshot {
    public:
        /// Holds nothing: Restore() refuses
        ComponentSnapshot() = default;

        /// Of @p component, which is attached to a node
        [[nodiscard]] static ComponentSnapshot Of(const IComponent& component);

        /**
         * @brief Makes the component again through the loader and puts it on its node in @p scene, at its index (clamped)
         *
         * @return The component; null, with nothing changed, when the node is not in the scene or already holds one of a type that allows only one, or the XML cannot be read
         */
        [[nodiscard]] IComponent* Restore(Scene& scene) const;

        /// Appends to @p into the node files the data held here may come from; nothing while it holds nothing
        void AppendSourceRefs(Vector<PoolString>& into) const;

    private:
        uint64_t _node = 0;
        size_t _index = 0;
        String _xml;
        Vector<PoolString> _sources;
    };

}  // namespace BECore
