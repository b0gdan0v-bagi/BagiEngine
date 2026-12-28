#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/SceneEditor/HierarchySource.h>

namespace BECore {
    struct ClassMeta;
    class SceneEditHistory;
}  // namespace BECore

namespace BECore::HierarchyModel {

    /// A name the user types for a node is at most this many characters (the panel's rename buffer is one more, for the terminator)
    inline constexpr size_t kMaxNodeNameLength = SceneNode::kMaxNameBytes;

    /// Where a dragged row lands on the row under the pointer: Before = the sibling right above the target, Into = the last child of the target, After = the sibling right below it
    CORE_ENUM(DropPlace, uint8_t, Before, Into, After)

    /// The new place of a dragged node, as the arguments of Scene::MoveNode: @c index counts the children of @c parent after the node left its old place
    struct DropTarget {
        SceneNode* parent = nullptr;
        size_t index = 0;
    };

    /// The one change of the scene a frame of the panel asks for. The panel walks the tree, notes the request and applies it after the walk (ApplyOperation), because Delete and Move change the child
    /// lists being walked. Delete removes @c node with its subtree, Duplicate makes a copy right after it, Move puts @c node at @c index under @c parent (the arguments of Scene::MoveNode),
    /// Rename gives @c node the @c name, AddComponent gives it @c component
    CORE_ENUM(OperationKind, uint8_t, None, Delete, Duplicate, Move, Rename, AddComponent)

    struct Operation {
        OperationKind kind = OperationKind::None;
        SceneNode* node = nullptr;
        SceneNode* parent = nullptr;         ///< Move: the new parent
        size_t index = 0;                    ///< Move: the place among its children
        PoolString name;                     ///< Rename: the new name
        IntrusivePtr<IComponent> component;  ///< AddComponent: a component that no node holds
    };

    struct OperationResult {
        bool changed = false;          ///< the scene is different
        SceneNode* created = nullptr;  ///< Duplicate: the copy
        SceneNode* reveal = nullptr;   ///< the node whose children the panel opens so the result is seen
    };

    /// True while the scenes are edited for a node that is SceneNode::IsGeneratedInTree(), which a save does not write. In a Play the Stop throws every edit
    /// away, so such a node is edited as any other
    [[nodiscard]] bool IsRefusedAsGenerated(const SceneNode& node);

    /// Why the editor takes no edit of @p node, as the person is told (IsRefusedAsGenerated, or the node's lock); empty when it takes them
    [[nodiscard]] StringView EditRefusal(const SceneNode& node);

    /// Why a save drops a component written to @p node: IsRefusedAsGenerated, or the scene root while the scenes are edited; empty when it keeps it. Says nothing
    /// of the lock, so it is the check of a door that writes to a locked node
    [[nodiscard]] StringView UnsavedComponentRefusal(const SceneNode& node);

    /// Why the editor adds no component to @p node and edits none it has; empty when it does. What EditRefusal() says, else what UnsavedComponentRefusal() does
    [[nodiscard]] StringView ComponentRefusal(const SceneNode& node);

    /**
     * @brief Applies @p operation to @p scene; a request that cannot be done (anything of the root but a component it takes, a node of another scene, a refused move) changes nothing
     *
     * With a @p history the change is one step of it; without one nothing takes it back and nothing marks the scene unsaved.
     * A Move with a history is MoveNodeKeepingReferences: one it refuses changes nothing and is told to the person in a toast.
     * A node with an EditRefusal() takes no change and nothing is moved into one; Duplicate of a locked node that is not IsRefusedAsGenerated() is done.
     * After a Delete the node is gone: the caller must note beforehand whether the selection lies in its subtree (IsSelfOrAncestorOf).
     */
    OperationResult ApplyOperation(Scene& scene, const Operation& operation, SceneEditHistory* history = nullptr);

    /// True when @p node is @p ancestor or lies below it. Null on either side gives false
    bool IsSelfOrAncestorOf(const SceneNode* ancestor, const SceneNode* node);

    /// True when @p node is @p root or lies in its tree. Compares pointers only, so a node that is already gone is safe to ask about
    bool ContainsNode(const SceneNode& root, const SceneNode* node);

    /// The node of the tree under @p root (the root included) that is @p wanted, or null. Compares pointers only and never dereferences @p wanted, so a
    /// pointer that is stale or from another scene is safe to ask about
    SceneNode* FindNode(SceneNode& root, const SceneNode* wanted);

    /// Replaces @p live with the pointers of @p wanted that are in the tree under @p root (the root included), in the order of @p wanted: one walk of the tree, where FindNode per pointer is a
    /// walk each. Compares pointers only and never dereferences one of @p wanted, so stale ones, null ones and ones of another scene are dropped. @p live keeps its capacity and the working
    /// list is on the ScratchArena, so a steady frame takes nothing from the heap
    void ResolveLive(SceneNode& root, Span<SceneNode* const> wanted, Vector<SceneNode*>& live);

    /// The same, and @p missing is left holding the pointers that were not found: it takes from the heap only when there are such
    void ResolveLive(SceneNode& root, Span<SceneNode* const> wanted, Vector<SceneNode*>& live, HashSet<const SceneNode*>& missing);

    /// Replaces the contents of @p out with the ancestors of @p node from the root down to its parent: the nodes whose rows must be open for @p node to be seen.
    /// @p out keeps its capacity
    void AncestorsOf(const SceneNode& node, Vector<SceneNode*>& out);

    /// Remembers the selection that was last told to others, so a selection event is sent once per change
    class SelectionTracker {
    public:
        /// True when (@p scene, @p node) differs from the last pair seen, which it then remembers. The pair before the first call is (null, null)
        bool Changed(const Scene* scene, const SceneNode* node) {
            if (scene == _scene && node == _node) {
                return false;
            }
            _scene = scene;
            _node = node;
            return true;
        }

    private:
        const Scene* _scene = nullptr;
        const SceneNode* _node = nullptr;
    };

    /// True when a search text or a component type is set, so the tree shows only what the filter keeps
    bool IsFilterActive(StringView query, StringView componentType);

    /**
     * @brief Whether the row itself passes the filter of the hierarchy panel
     *
     * The name must contain @p query (ASCII letters compared without case; empty keeps every name) and, when @p componentType is not empty, the node
     * must carry a component of that type name. Allocates nothing.
     */
    bool NodeMatchesFilter(const IHierarchySource& source, HierarchyRow row, StringView query, StringView componentType);

    /// True when the row or any row below it passes the filter: an ancestor of a match stays in the tree (the panel dims it and opens its path)
    bool SubtreeMatchesFilter(const IHierarchySource& source, HierarchyRow row, StringView query, StringView componentType);

    /**
     * @brief The filter's answers for the rows of a tree, from one walk that tests each row once
     *
     * The answers are those of the last Collect() and hold only while its tree stands. Rows are told apart by HierarchyRow::handle.
     * A walk that shows no more rows than an earlier one allocates nothing.
     */
    class FilterMatches {
    public:
        /// Walks the tree below @p root (the root included). True when any row passes the filter (NodeMatchesFilter)
        bool Collect(const IHierarchySource& source, HierarchyRow root, StringView query, StringView componentType);

        /// The row or a row below it passes: the tree shows it
        [[nodiscard]] bool IsShown(HierarchyRow row) const {
            return Find(row) != nullptr;
        }

        /// The row itself passes
        [[nodiscard]] bool IsMatch(HierarchyRow row) const {
            const Shown* const shown = Find(row);
            return shown != nullptr && shown->matches;
        }

    private:
        struct Shown {
            const void* handle = nullptr;
            bool matches = false;
        };

        bool Walk(const IHierarchySource& source, HierarchyRow row, StringView query, StringView componentType);
        [[nodiscard]] const Shown* Find(HierarchyRow row) const;

        Vector<Shown> _shown;  ///< sorted by handle
    };

    /// A buffer of this size holds the label of every component class of the engine
    inline constexpr size_t kComponentLabelSize = 96;

    /// Writes the label of a component type in an Add Component list, its icon and its class name, into @p out, cut to fit
    void FormatComponentLabel(const ClassMeta& meta, Span<char> out);

    /// The upper quarter of a row drops before it, the lower quarter after it, the middle into it. @p fractionOfRowHeight is 0 at the top of the row, 1 at the bottom
    DropPlace ClassifyDropPlace(float fractionOfRowHeight);

    /**
     * @brief Whether @p dragged may be dropped at @p place of @p target
     *
     * Refused: the root; a drop onto itself or into its own subtree; a dragged node with an EditRefusal(); a drop whose new parent (the target for Into,
     * the target's parent for Before and After) has one or does not exist (Before or After the root); a drop that would leave the node where it is.
     * Only the node's own lock counts, not the locks above it; for IsRefusedAsGenerated() a generated node above does count.
     */
    bool CanDrop(const SceneNode& dragged, const SceneNode& target, DropPlace place);

    /// The new parent and index of a drop that CanDrop() allows, ready for Scene::MoveNode. The target itself for Into (as its last child). Undefined for a refused drop
    DropTarget ResolveDrop(const SceneNode& dragged, SceneNode& target, DropPlace place);

    /// True when @p text has a character other than whitespace and is at most kMaxNodeNameLength long
    bool ValidateName(StringView text);

    /// Replaces the contents of @p out with the type names of the components in the tree below @p root (the root included), sorted and without repeats. @p out keeps its capacity
    void CollectComponentTypes(const SceneNode& root, Vector<StringView>& out);

}  // namespace BECore::HierarchyModel
