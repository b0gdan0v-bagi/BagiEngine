#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    class UIElement;

    /// What a choice in a tree does to the selection: the node alone, one more, one less
    CORE_ENUM(UITreeSelect, uint8_t, Only, Add, Remove)

    /**
     * @brief The data of a tree view: the nodes, what each one shows and what a person may do with them. Given to a tree with `UITreeView::SetTreeSource`.
     *
     * A node is its key. The empty key is the root, which has no row; every other key names one node of the whole tree, and a key that comes again is left out.
     *
     * The tree holds the source by reference count, so **a source holds no pointer to the canvas, its node or the view**.
     */
    class UITreeSource : public RefCounted {
    public:
        /// How many children @p node has. Asked only of the root and of a node that is expanded
        [[nodiscard]] virtual uint32_t GetChildCount(PoolString node) const = 0;

        /// The key of child @p index (below `GetChildCount(node)`) of @p node
        [[nodiscard]] virtual PoolString GetChild(PoolString node, uint32_t index) const = 0;

        /// Whether @p node can be expanded. It is asked of every node of a listed level, so it answers without listing the children
        [[nodiscard]] virtual bool HasChildren(PoolString node) const = 0;

        /// The node @p node is a child of; empty for a child of the root and for a key that names nothing
        [[nodiscard]] virtual PoolString GetParent(PoolString node) const = 0;

        /// The key @p text spells, for a caller that has only text (the control API); nothing when it names no node. A source that composes its keys only when asked overrides it, and interns
        /// nothing for a text that names no node
        [[nodiscard]] virtual Optional<PoolString> FindKey(StringView text) const {
            return PoolString::Find(text);
        }

        /// Moves when a node has other children or shows something else: the tree asks again at its next draw, with no `Invalidate()`
        [[nodiscard]] virtual uint64_t GetVersion() const = 0;

        /// Writes @p node into @p row, a copy of the row template that shows another node a moment later: the contract of `UIListSource::BindItem`
        virtual void BindItem(PoolString node, UIElement& row) = 0;

        /// Whether the row of @p node is drawn as chosen
        [[nodiscard]] virtual bool IsSelected(PoolString /*node*/) const {
            return false;
        }

        /// A person chose @p node. The selection is the source's to keep
        virtual void Select(PoolString /*node*/, UITreeSelect /*how*/) {}

        [[nodiscard]] virtual bool CanRename(PoolString /*node*/) const {
            return false;
        }

        /// The text a rename of @p node starts with; valid until the source changes
        [[nodiscard]] virtual StringView GetName(PoolString /*node*/) const {
            return {};
        }

        /// A person typed another name for a node that `CanRename`
        virtual void Rename(PoolString /*node*/, StringView /*name*/) {}
    };

}  // namespace BECore
