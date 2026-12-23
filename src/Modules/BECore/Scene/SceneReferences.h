#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

// Node ids and the references that name them: Scene/CLAUDE.md, "Object references"
namespace BECore {

    class SceneNode;

    /**
     * @brief The ids of the nodes of one scene's tree, each under the scope that has it
     *
     * Built from the tree at the first lookup after a change and kept until the next one, so a lookup in a tree that does not change walks and allocates
     * nothing. It holds raw pointers: whatever takes a node with an id out of the tree, or moves one, has to say so before the next lookup.
     */
    class SceneIdIndex {
    public:
        void Invalidate() {
            _valid = false;
        }

        /// @p subtree joined the tree, left it or moved in it: a subtree with no id in it changes nothing here
        void SubtreeChanged(const SceneNode& subtree);

        /**
         * @brief Ids are found in @p node and below it before it is among the children of its parent, which it names already: a load or an insert
         * attaches components first. Until Joined()
         */
        void Join(SceneNode& node);
        /// @p node is among the children of its parent now
        void Joined(const SceneNode& node);

        /// The node the id @p id names in the scope @p scope (the first in tree order), null when there is none
        [[nodiscard]] SceneNode* Find(SceneNode& root, const SceneNode& scope, StringView id);

        /// Calls @p report for every node whose id an earlier node of its scope, @p first, has too: references find the first one
        void ForEachDuplicate(SceneNode& root, FunctionRef<void(SceneNode& first, SceneNode& later, PoolString id)> report);

    private:
        struct Entry {
            const SceneNode* scope = nullptr;
            PoolString id;
            uint32_t order = 0;  // place in the walk of the tree: of an id written twice the first one is found
            SceneNode* node = nullptr;
        };

        /// Builds the index of @p root and of what is joining, when it is not up to date
        void Refresh(SceneNode& root);
        void Add(SceneNode& node, const SceneNode* scopeAbove);
        void Insert(const SceneNode& scope, PoolString id, SceneNode& node);

        Vector<Entry> _entries;  // by (scope, id, order); keeps its capacity over rebuilds
        SmallVector<SceneNode*, 4> _joining;
        bool _valid = false;
    };

    /// An id MakeReferenceText() gave to a node that had none
    struct GivenNodeId {
        SceneNode* node = nullptr;
        bool isInstanceId = false;  ///< its `instanceId`, else its `refId`
    };

    /**
     * @brief The text a reference held by @p from needs to name @p target, giving the nodes on the way the ids they lack
     *
     * A new id is 8 random hex digits, unused in the scope, not from any seeded generator. It is a `refId`, or an `instanceId` for an instance named from
     * outside it, and from inside it when its node file gave its root no `refId`: a reference to a node file cannot override one.
     *
     * @param given When not null, the ids that were given are appended
     * @return Empty, with no id changed, when no text resolves back to @p target: it is not in the tree of @p from, it is the root of a scene, or an id
     * nearer to @p from shadows the way to it
     */
    [[nodiscard]] Optional<PoolString> MakeReferenceText(const SceneNode& from, SceneNode& target, Vector<GivenNodeId>* given = nullptr);

    /**
     * @brief Gives every id that @p copy has in the scope around it a free one derived from it (`<id>-2`, then `-3`), and points the
     * references of the copy that name a node of the original at the copy of that node
     *
     * @p copy is a detached copy of @p original, a node with a parent, without its generated nodes. It is to be a child of @p parent, a node of
     * the same tree, or of the parent of @p original when null. Ids below an instance stay, being in its own scope.
     */
    void RenameCopiedIds(const SceneNode& original, SceneNode& copy, const SceneNode* parent = nullptr);

    /// What FindReferenceProblems() looks at
    CORE_ENUM(ReferenceCheck, uint8_t,
              Load,    ///< the hard references: a node or a component must be there, an asset is loaded and held
              Content  ///< the node and component references, hard and soft; loads nothing and leaves the asset references to the caller
    )

    /// A reference that names nothing, or an id that two nodes of one scope have
    struct ReferenceProblem {
        const SceneNode* node = nullptr;  ///< the owner of the reference; for an id written twice, the node references do not find
        String nodePath;                  ///< of `node`, from below the top of its tree (SceneNodePath.h)
        StringView component;             ///< the class of the component that holds the field, empty for a field of the node itself
        String field;                     ///< the property path below the component or the node, `targets[2]`
        PoolString text;                  ///< what names the missing target, or the id written twice
        String message;
        bool duplicateId = false;  ///< an id written twice, else a reference that names nothing
    };

    /**
     * @brief Appends what is wrong with the references of the components and the fields of @p subtree and of the nodes below it, and the ids of those
     * nodes that another node of their scope has too
     *
     * The nodes need their parents linked and no more: a tree of no scene is checked as it is. A subtree with no reference and no id allocates nothing.
     */
    void FindReferenceProblems(SceneNode& subtree, ReferenceCheck check, Vector<ReferenceProblem>& problems);

}  // namespace BECore
