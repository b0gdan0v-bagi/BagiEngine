#pragma once

#include <BECore/UI/UIListView.h>
#include <BECore/UI/UITreeRows.h>
#include <BECore/UI/UITreeSource.h>
#include <BECore/UI/UITreeVariables.h>

namespace BECore {

    /**
     * @brief A tree of expandable rows: a `UIListView` over the visible nodes, one vertical column (`.claude/rules/ui-tree-view.md`).
     *
     * `children[0]` is the **row template**, and only the rows near the view exist. The box of a row spans the view; its children are laid out right of `indent * (depth + 1)` units, and the last of
     * those units holds the triangle of a node with children. `scrollAxis` and `wrapChildren` are not read.
     *
     * The nodes come from a `UITreeSource`, or with none from the variables of `bind` (`UITreeVariables`); `UIListView::SetSource` does nothing to a tree. What is expanded is runtime state like
     * the scroll offset: not reflected and not saved.
     */
    class UITreeView : public UIListView {
        BE_CLASS(UITreeView)
    public:
        static constexpr float kDefaultIndent = 20.0f;
        static constexpr float kArrowShare = 0.5f;                  ///< the long side of a triangle as a share of the smaller side of its gutter
        static constexpr float kArrowDepth = 0.5f;                  ///< from its base to its tip, as a share of the long side
        static constexpr Color kArrowFallback{160, 160, 160, 255};  ///< a grey that shows on a light and on a dark fill

        UITreeView() = default;
        ~UITreeView() override = default;

        BE_REFLECT_FIELD float indent = kDefaultIndent;  ///< units per level, and the width of the gutter of the triangle
        BE_REFLECT_FIELD UIColor arrowColor;             ///< transparent: kArrowFallback

        [[nodiscard]] UITreeView* AsTreeView() override {
            return this;
        }

        /// Where the nodes come from; null for the variables of `bind`. Runtime: not saved
        void SetTreeSource(IntrusivePtr<UITreeSource> source);

        /// A tree has no items of a list
        void SetSource(IntrusivePtr<UIListSource> /*source*/) override {}

        /// Shown at once, with no `Invalidate()`; a node below a collapsed one keeps the flag until it is shown
        void SetExpanded(PoolString node, bool expanded);

        [[nodiscard]] bool IsExpanded(PoolString node) const {
            return _rows.IsExpanded(node);
        }

        /// Expands the ancestors of @p node and scrolls its row into view, where it is laid out when this returns; a tree that is not laid out only expands. @return false when the node has no
        /// row
        bool Reveal(PoolString node);

        /// The visible nodes; row `i` is item `i` of the list
        [[nodiscard]] Span<const UITreeRow> GetRows() const {
            return _rows.GetRows();
        }

        /// The part of the rect @p row of a row that holds the triangle of a node at @p depth
        [[nodiscard]] Rect GetGutter(const Rect& row, uint32_t depth) const;

        /// Takes in the nodes that changed and places them, with no layout of the canvas, then does what a list does
        [[nodiscard]] bool Poll() override;

        /// The triangles, cut to the view, then the bar
        void DrawOverlay(IRenderer& renderer) override;

    protected:
        [[nodiscard]] uint32_t ReadCount() const override;
        [[nodiscard]] DataVersion ReadVersion() const override;
        void PrepareItems() override;
        /// The key of the node, so an element that shows another node is recycled
        [[nodiscard]] uint64_t GetItemIdentity(uint32_t index) const override;
        void FillItem(uint32_t index, UIElement& item) override;
        [[nodiscard]] Rect GetItemContentArea(uint32_t index, const Rect& itemRect) const override;
        /// `arrowColor` as well (UIElement::ApplyTheme)
        void ApplyTheme(UIThemes& themes) override;

    private:
        [[nodiscard]] float GetIndentStep() const;
        /// Gives the rows the source that is in effect now
        void SyncSource();
        /// @return true when the rows are others
        bool UpdateRows();
        void Refresh();
        void DrawArrow(IRenderer& renderer, const Rect& gutter, bool expanded, const Color& color) const;

        IntrusivePtr<UITreeSource> _treeSource;  ///< the app's
        IntrusivePtr<UITreeVariables> _variables;
        UITreeRows _rows;
    };

}  // namespace BECore
