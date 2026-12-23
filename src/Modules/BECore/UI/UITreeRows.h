#pragma once

#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UITreeSource.h>
#include <cstdint>

namespace BECore {

    /// One visible node of a tree
    struct UITreeRow {
        PoolString key;
        uint32_t depth = 0;  ///< 0 for a child of the root
        bool hasChildren = false;
        bool expanded = false;  ///< only with children
    };

    /**
     * @brief The visible rows of a tree as a flat list, depth first: what a `UITreeSource` and the set of expanded nodes add up to. No element and no renderer.
     *
     * The children of a node are asked when it is first shown expanded, and kept; a collapse keeps them and what was expanded below. The expanded flags are kept by key, also over another
     * source and while a node is gone. Nothing here allocates for a source that answers what it answered before, nor for a node expanded again.
     *
     * **A source is not trusted.** The rows end at `kMaxRows` and at `kMaxDepth` levels, and a node with an empty key or a key that has a row already is left out, so no node is its own
     * descendant.
     */
    class UITreeRows {
    public:
        static constexpr uint32_t kMaxRows = UIListView::kMaxItemCount;
        static constexpr uint32_t kMaxDepth = 64;

        /// Another source is asked for everything again; the expanded flags stay
        void SetSource(IntrusivePtr<UITreeSource> source);

        [[nodiscard]] UITreeSource* GetSource() const {
            return _source.Get();
        }

        /// The rows follow at the next `Update()`. @return true when the flag changed
        bool SetExpanded(PoolString node, bool expanded);

        [[nodiscard]] bool IsExpanded(PoolString node) const;

        /// Expands every ancestor of @p node, as the source's `GetParent` names them; the rows follow at the next `Update()`
        void ExpandAncestors(PoolString node);

        /// Brings the rows in step with the source and the flags. @return true when they were made again
        bool Update();

        /// As of the last `Update()`
        [[nodiscard]] Span<const UITreeRow> GetRows() const {
            return {_rows.data(), _rows.size()};
        }

        /// The row of @p node as of the last `Update()`; nothing for a node that has none
        [[nodiscard]] Optional<uint32_t> FindRow(PoolString node) const;

    private:
        struct Child {
            PoolString key;
            bool hasChildren = false;

            [[nodiscard]] bool operator==(const Child&) const = default;
        };

        struct Node {
            Vector<Child> children;  ///< as the source answered, unchecked
            uint64_t listedAt = 0;   ///< the `_epoch` the children were asked at; 0: never
            uint64_t builtAt = 0;    ///< the `_build` that gave the node its row
            uint32_t row = 0;
            bool expanded = false;
        };

        /// Asks for the children of @p key again. @return true when they are others
        bool List(PoolString key, Node& node);
        void ListIfOld(PoolString key, Node& node);
        /// Whether a level that has rows now is another at the source
        [[nodiscard]] bool HasChanged();
        void Build();
        void AppendChildren(const Node& parent, uint32_t depth);
        void Warn(const char* what, PoolString key);

        IntrusivePtr<UITreeSource> _source;
        UnorderedPoolMap<Node> _nodes;  ///< every node that had a row or was expanded; a record stays where it is while others are added
        Node _root;
        Vector<UITreeRow> _rows;
        uint64_t _version = 0;  ///< of the source at the last look
        uint64_t _epoch = 0;    ///< moves with the source and its version: a list asked at another one is old
        uint64_t _build = 0;
        bool _stale = false;  ///< the source or a flag changed since the rows were made
        bool _warned = false;
    };

}  // namespace BECore
