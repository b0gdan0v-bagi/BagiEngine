#pragma once

#include <BECore/UI/UIListItemScope.h>
#include <BECore/UI/UIListSource.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UIVariant.h>

namespace BECore {

    /**
     * @brief A list or a grid of N items of which only those near the view exist: a scroll view whose content is made from an item template (`.claude/rules/ui-virtual-list.md`).
     *
     * `children[0]` is the **item template**: authored, saved and edited like any element, never laid out, drawn or hit. What is on screen is a pool of copies of it, which are no part of the
     * authored tree: `GetShownChildren()` answers them, `children` does not. Shown child `k` is item `GetFirstShown() + k`, and every shown one holds a real item.
     *
     * All items have the template's size. `wrapChildren` makes a grid; `spacing` and `padding` are the ordinary ones, `layout` is ignored.
     *
     * A `state:` variant holds item by item (`.claude/rules/ui-virtual-list.md`, "Item states").
     *
     * The data comes from a `UIListSource`, or with none from `UIVars`: the variable `bind` holds the count and `<bind>.<i>.<field>` what item `i` shows, which the template names by tokens
     * (`UIListItemScope`).
     */
    class UIListView : public UIScrollView {
        BE_CLASS(UIListView)
    public:
        static constexpr uint32_t kMaxItemCount = 100000;  ///< a source that answers more is cut to this
        static constexpr uint32_t kMaxPoolItems = 1024;    ///< elements a list makes at most, however small its items are

        UIListView() = default;
        ~UIListView() override = default;

        BE_REFLECT_FIELD PoolString bind;  ///< the variable that holds the count when there is no source, and the prefix of the items' own variables

        /// The count the text of a variable says: a finite whole number of 1 or more, cut to `kMaxItemCount`; anything else is 0
        [[nodiscard]] static uint32_t ParseCount(StringView text);

        [[nodiscard]] UIListView* AsListView() override {
            return this;
        }
        [[nodiscard]] Span<const IntrusivePtr<UIElement>> GetShownChildren() const override {
            return {_items.data(), _shownCount};
        }

        /// Where the items come from; null for the variables of `bind`. Runtime: not saved. A live canvas shows it at its next draw, with no `Invalidate()`
        virtual void SetSource(IntrusivePtr<UIListSource> source);

        /// The items of the last layout, shown or not
        [[nodiscard]] uint32_t GetItemCount() const {
            return _count;
        }
        /// The item the first shown child is
        [[nodiscard]] uint32_t GetFirstShown() const {
            return _first;
        }
        /// The items side by side across the axis: 1 in a list, 0 before the items have a size
        [[nodiscard]] uint32_t GetColumns() const {
            return _metrics.columns;
        }

        /**
         * @brief The canvas asks at every look at its layout, once the list was laid out: binds the shown items again when the data moved (their state stays): the version of the source, or a
         * variable while there is no source or a `bind` whose tokens read them. An item whose states are others than at its bind is bound again too, whatever the data says.
         *
         * @return true when the count or the source is another than at the last layout, so the view has to be laid out again. A hidden view asks for nothing
         */
        [[nodiscard]] virtual bool Poll();

        /// Moves when a draw list made before no longer fits: a bind showed or hid an element of an item, or the pool turned, so the items are drawn in another order
        [[nodiscard]] uint64_t GetDrawListRevision() const {
            return _drawListRevision;
        }

        /// The template may differ from the one the items were made of
        void MarkTemplateStale() {
            _templateStale = true;
        }

        /// The variants of the canvas ran for @p bounds: the template is stale, and what of @p variants depends on a state of an item is kept for the binds. @p view is the list and what is above it
        void FollowVariants(Span<const UIVariant> variants, const Rect& bounds, const UIStateLineage& view);

        /// The tree layout calls it once the view has its rect: measures the content, gives the window its items and lays each out. The bounds are those the tree was laid out in
        void LayoutItems(const Rect& contentBounds, const Rect& fullBounds);

    protected:
        [[nodiscard]] float MeasureContentExtent(Span<UIElement* const> visibleChildren) const override;
        /// The offset changed: the items that stay move with it, those that leave at one end come back at the other with their next index
        void MoveContent(float delta) override;
        /// Computes the place from the index, so it needs no element of the item. Nothing for an index past the count
        void BringItemToStart(size_t index, bool animated) override;
        /// One point per row
        void AppendSnapPoints(Span<UIElement* const> visibleChildren, Vector<float>& points) const override;

        /// Whether the list lets the direct child @p index of an item show at all, on top of what the template and the source say
        [[nodiscard]] virtual bool ShowsItemPart(size_t /*index*/) const {
            return true;
        }

        /// Lays out what is below @p item, which has its rect: its children by its own `layout`
        virtual void LayoutItemContent(UIElement& item, const Rect& contentBounds, const Rect& fullBounds);

        /// The versions of what the items are bound from
        struct DataVersion {
            uint64_t source = 0;
            uint64_t variables = 0;
            bool operator==(const DataVersion&) const = default;
        };

        /// How many items there are now
        [[nodiscard]] virtual uint32_t ReadCount() const;
        /// Moves when what some item shows may have changed
        [[nodiscard]] virtual DataVersion ReadVersion() const;
        /// A layout begins: what the items are read from is brought up to date
        virtual void PrepareItems() {}
        /// What the item at @p index is. An element of the pool is recycled when the answer for its place changes
        [[nodiscard]] virtual uint64_t GetItemIdentity(uint32_t index) const {
            return index;
        }
        /// Writes into @p item, a copy of the template, what item @p index shows
        virtual void FillItem(uint32_t index, UIElement& item);
        /// The area of the rect @p itemRect of item @p index that its children are laid out in
        [[nodiscard]] virtual Rect GetItemContentArea(uint32_t /*index*/, const Rect& itemRect) const {
            return itemRect;
        }
        /// The pool got another element
        virtual void OnItemMade(UIElement& /*item*/) {}

        /// The tokens of the subtree of @p from, the element of the template, into @p item, its copy
        static void BindTemplateTokens(const UIElement& from, UIElement& item, const UIListItemScope& scope);

        /// The items are others than the view shows: measures and places them at once, with no layout of the canvas. Nothing for a view that has no rect
        void PlaceItems();
        /// Every element of the pool is taken for another item from now on
        void ForgetItems();

        [[nodiscard]] const UIElement* GetTemplate() const {
            return children.empty() ? nullptr : children.front().Get();
        }
        /// Where item @p index is at the shown offset; only while `GetColumns()` is above 0
        [[nodiscard]] Rect GetItemRect(uint32_t index) const;

    private:
        static constexpr uint64_t kNoItem = ~uint64_t{0};

        /// What the items of the last layout measure, in canvas units
        struct Metrics {
            float itemAlong = 0.0f;  ///< the size along the axis and across it
            float itemAcross = 0.0f;
            float spacing = 0.0f;
            float startAlong = 0.0f;  ///< the padding ahead of the first item on each axis
            float startAcross = 0.0f;
            float endAlong = 0.0f;
            uint32_t columns = 0;   ///< 0: the items have no size, and none is made
            uint32_t poolSize = 0;  ///< the most items the view can show at once
        };

        /// What a pool element holds
        struct Slot {
            uint64_t item = kNoItem;   ///< `GetItemIdentity`
            bool stale = true;         ///< it is to be bound again before it is shown
            Vector<UIStateOn> states;  ///< what of `_itemStates` was on in the element at its last bind
        };

        /// The items the view shows at its offset
        struct Window {
            uint32_t first = 0;
            uint32_t count = 0;
        };

        [[nodiscard]] Metrics MeasureItems();
        [[nodiscard]] Window FindWindow() const;
        [[nodiscard]] uint32_t GetRows() const {
            return _metrics.columns == 0 ? 0 : (_count + _metrics.columns - 1) / _metrics.columns;
        }

        /// Drops the items when the template no longer serializes to the bytes they were made from, or `bind` is another
        void TakeTemplate();
        [[nodiscard]] IntrusivePtr<UIElement> MakeItem() const;
        /// The source or its count is not what the last layout measured
        [[nodiscard]] bool HasOtherItems() const;
        /**
         * @brief Grows the pool to the window, turns it with the window, gives each shown element its index and binds what needs it.
         *
         * An element that is bound is laid out; with @p layoutAll every shown one is, else the rest only move to where their index is
         */
        void PlaceWindow(bool layoutAll);
        void BindItem(UIElement& item, uint32_t index);
        /// Marks stale the elements whose states are others than at their bind. Two comparisons while no state and no variable changes. @return true when a shown one is
        [[nodiscard]] bool MarkRestatedItems();

        IntrusivePtr<UIListSource> _source;
        Vector<IntrusivePtr<UIElement>> _items;  ///< the pool; it never shrinks, and the first `_shownCount` are the shown ones in index order
        Vector<Slot> _slots;                     ///< of `_items`, element for element
        Vector<uint8_t> _templateBytes;          ///< the template as the items were made from it
        UIListItemScope::InternedNames _internedNames;
        Vector<UIVariant> _itemVariants;  ///< `UIVariants::CollectForItems` of the last run of the canvas
        Vector<PoolString> _itemStates;   ///< the states those ask an item for
        Vector<UIStateOn> _statesScratch;
        uint64_t _stateRevision = 0;      ///< `UIEnvironment::GetStateRevision()` when the states of the items were last looked at
        uint64_t _statesVarsVersion = 0;  ///< `UIVars::GetVersion()` then
        PoolString _itemsBind;            ///< `bind` as the items were bound with it
        Metrics _metrics;
        Rect _contentBounds;
        Rect _fullBounds;
        DataVersion _version;  ///< when the shown items were last all bound
        uint64_t _drawListRevision = 0;
        uint32_t _count = 0;
        uint32_t _first = 0;
        uint32_t _shownCount = 0;
        bool _templateStale = true;
        bool _sourceChanged = false;  ///< `SetSource` since the last layout
        bool _warnedChildren = false;
        bool _warnedSize = false;
    };

}  // namespace BECore
