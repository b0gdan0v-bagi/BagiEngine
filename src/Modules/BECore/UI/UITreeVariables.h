#pragma once

#include <BECore/UI/UITreeSource.h>

namespace BECore {

    /**
     * @brief A tree as data in `UIVars` alone: the variable `bind` holds the number of root nodes, a node's key is its index path (`2`, `2.0`) and `<bind>.<key>` holds its number of children.
     *
     * A count is read like the one of a list (`UIListView::ParseCount`). What a node shows are the variables `<bind>.<key>.<field>`, which the row template names by tokens (`UIListItemScope`),
     * so `BindItem` writes nothing.
     */
    class UITreeVariables : public UITreeSource {
    public:
        explicit UITreeVariables(PoolString bind) : _bind(bind) {}

        [[nodiscard]] PoolString GetBind() const {
            return _bind;
        }

        [[nodiscard]] uint32_t GetChildCount(PoolString node) const override;
        [[nodiscard]] PoolString GetChild(PoolString node, uint32_t index) const override;
        [[nodiscard]] bool HasChildren(PoolString node) const override {
            return GetChildCount(node) > 0;
        }
        [[nodiscard]] PoolString GetParent(PoolString node) const override;
        /// An index path that the counts allow, listed or not
        [[nodiscard]] Optional<PoolString> FindKey(StringView text) const override;
        [[nodiscard]] uint64_t GetVersion() const override;
        /// `<bind>.<node>.name`
        [[nodiscard]] StringView GetName(PoolString node) const override;
        void BindItem(PoolString /*node*/, UIElement& /*row*/) override {}

    private:
        PoolString _bind;
    };

}  // namespace BECore
