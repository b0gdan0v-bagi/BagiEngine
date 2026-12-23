#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief One item of a list as the fields of its template name it: the list's `bind` and the index (`.claude/rules/ui-virtual-list.md`, "Items from variables"). A row of a tree has the
     * key of its node wherever an index is said here.
     *
     * An element or a component of an item writes the fields that hold a token from the same fields of the template (`UIElement::BindItemTokens`, `UIComponent::BindItemTokens`). Every Bind
     * leaves `out` as it is when the template's field holds no token, so what a source wrote to such a field stays.
     */
    class UIListItemScope {
    public:
        /// What a list keeps between the binds of its items: for a field of the template, how many items its names are interned for
        using InternedNames = UnorderedPoolMap<uint32_t>;

        /// @p count: the items of the list; a name field is interned for all of them when it is first bound, so that a scroll interns nothing
        UIListItemScope(PoolString bind, uint32_t index, uint32_t count, InternedNames& interned) : _interned(&interned), _bind(bind), _index(index), _count(count) {}

        /// The row of the node @p node, which is not empty. Its names are interned one at a time, as rows are bound: a tree has no list of its keys
        UIListItemScope(PoolString bind, PoolString node) : _bind(bind), _node(node) {}

        /// A text: `{.x}` becomes `{<bind>.<index>.x}` and `{$index}` the index. @p out keeps its capacity
        void BindText(const String& from, String& out) const;

        /// The name of a variable: a leading `.` becomes `<bind>.<index>.`
        void BindName(PoolString from, PoolString& out) const;

        /// An action or a value: every `$index` becomes the index
        void BindIndex(PoolString from, PoolString& out) const;

        /// A name that comes from data: a whole `{.x}` becomes the value the variable `<bind>.<index>.x` has now
        void BindData(PoolString from, PoolString& out) const;

        /// Whether @p name is such a `{.x}`: it names nothing by itself, so a check of the references of a file passes over it
        [[nodiscard]] static bool IsDataToken(PoolString name);

    private:
        /// The name @p compose makes for this item, after those of every item of a list are interned
        [[nodiscard]] PoolString InternForAll(PoolString field, FunctionRef<void(uint32_t, ArenaString&)> compose) const;

        InternedNames* _interned = nullptr;  ///< of a list; null for a row of a tree
        PoolString _bind;
        PoolString _node;  ///< of a tree: it stands for the index
        uint32_t _index = 0;
        uint32_t _count = 0;
    };

}  // namespace BECore
