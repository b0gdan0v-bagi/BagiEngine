#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Types/Types.h>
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

        /// The node the id @p id names in the scope @p scope (the first in tree order), null when there is none
        [[nodiscard]] SceneNode* Find(SceneNode& root, const SceneNode& scope, StringView id);

    private:
        struct Entry {
            const SceneNode* scope = nullptr;
            PoolString id;
            uint32_t order = 0;  // place in the walk of the tree: of an id written twice the first one is found
            SceneNode* node = nullptr;
        };

        void Add(SceneNode& node, const SceneNode* scopeAbove);
        void Insert(const SceneNode& scope, PoolString id, SceneNode& node);

        Vector<Entry> _entries;  // by (scope, id, order); keeps its capacity over rebuilds
        bool _valid = false;
    };

    /**
     * @brief The text a reference held by @p from needs to name @p target, giving the nodes on the way the ids they lack
     *
     * A new id is a `refId`, or an `instanceId` for an instance named from outside it: 8 random hex digits, unused in the scope, not from any seeded generator.
     *
     * @return Empty, with no id changed, when no text resolves back to @p target: it is not in the tree of @p from, it is the root of a scene, or an id
     * nearer to @p from shadows the way to it
     */
    [[nodiscard]] Optional<PoolString> MakeReferenceText(const SceneNode& from, SceneNode& target);

}  // namespace BECore
