#pragma once

#include <BECore/UI/UIListView.h>
#include <BECore/UI/UITreeRows.h>
#include <BECore/UI/UITreeSource.h>
#include <BECore/UI/UITreeVariables.h>
#include <BECore/Utils/PassKey.h>
#include <SDL3/SDL_keycode.h>

namespace BECore {

    class UICanvasComponent;
    class UICanvasTextFocus;

    /// How a choice changes the selection: the three of `UITreeSelect`, and the two a modified click asks for
    CORE_ENUM(UITreeChoice, uint8_t, Only, Add, Remove, Toggle, Range)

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
        BE_REFLECT_FIELD PoolString selectionBind;       ///< the variable with the keys of the chosen nodes, space separated; empty: the source says
        BE_REFLECT_FIELD PoolString selectAction;        ///< emitted with `key`, `+key` (added) or `-key` (removed) when a node is chosen
        BE_REFLECT_FIELD bool multiSelect = false;       ///< a Ctrl or Cmd click toggles a node, a Shift click takes a range
        BE_REFLECT_FIELD PoolString renameAction;        ///< emitted with the key of a renamed node; a tree of variables renames only with one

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

        /// The key @p text spells (`UITreeSource::FindKey`), of the source in effect
        [[nodiscard]] Optional<PoolString> FindKey(StringView text);

        /**
         * @brief Chooses @p node: tells the source, then emits `selectAction`, whose handler may destroy the canvas. Nothing for a disabled tree.
         *
         * With `multiSelect` off everything but `Remove` is `Only`. A `Range` runs over the rows from the node of the last choice that was no range: the source gets `Only` for that one and `Add`
         * for the rest, the action names @p node alone. With no such row it is `Only`
         *
         * @return the value `selectAction` was emitted with, empty when nothing was emitted
         */
        PoolString Select(PoolString node, UITreeChoice how);

        /// Marks the shown rows `selected` as the data is now and `groupDisabled` while the tree is disabled; the draw does it
        void SyncState();

        /**
         * @brief A click ended on @p row, a shown row, at @p canvasX: left of the content of a node with children it toggles that node and does no more; elsewhere it chooses the node, a second
         * click of a double one toggles it instead, and then the row does what a click on it does anyway
         *
         * @p clicks is the count SDL gives the event
         */
        void ClickRow(UIElement& row, float canvasX, SDL_Keymod mod, uint8_t clicks, PassKey<UICanvasComponent>);

        /**
         * @brief Shows the rename field in the row of @p node, which the canvas gives the keyboard at its next draw, with the name selected. The field is the first element below the root of the row
         * template that has a UITextFieldComponent. Enter commits; every other end of the focus cancels, with no event.
         *
         * @return false, with nothing done, for a disabled tree or one that is not laid out, and for a node that cannot be renamed or has no row once its ancestors are expanded
         */
        bool BeginRename(PoolString node);

        /// Ends a rename with no event
        void CancelRename();

        /// The node that is renamed, empty for none
        [[nodiscard]] PoolString GetRenaming() const {
            return _renaming;
        }

        /// A rename began and no canvas has given its field the keyboard yet
        [[nodiscard]] bool IsRenameWaiting() const {
            return _renameWaiting;
        }

        /// The name a rename of @p node starts with; valid until the source changes
        [[nodiscard]] StringView GetNodeName(PoolString node) const;

        /// The canvas: the field of the waiting rename, which waits no more; null when no shown row has it
        [[nodiscard]] UIElement* TakeRenameField(PassKey<UICanvasTextFocus>);

        /// The canvas: Enter in the field. Tells the source, then emits `renameAction`, whose handler may destroy the canvas
        void CommitRename(PoolString node, StringView name, PassKey<UICanvasTextFocus>);

        /// The visible nodes; row `i` is item `i` of the list
        [[nodiscard]] Span<const UITreeRow> GetRows() const {
            return _rows.GetRows();
        }

        /// The part of the rect @p row of a row that holds the triangle of a node at @p depth
        [[nodiscard]] Rect GetGutter(const Rect& row, uint32_t depth) const;

        /// Takes in the nodes that changed and places them, with no layout of the canvas, then does what a list does
        [[nodiscard]] bool Poll() override;

        void DrawSelf(IRenderer& renderer) override;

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
        /// A row takes clicks and shows its state, with or without a `UIInputClicker`
        void OnItemMade(UIElement& item) override;

    private:
        [[nodiscard]] float GetIndentStep() const;
        /// Gives the rows the source that is in effect now
        void SyncSource();
        /// @return true when the rows are others
        bool UpdateRows();
        void Refresh();
        /// Binds the rows again, as after a change of what the tree itself shows in them
        void Rebind();
        /// The element of the rename field below @p row, a row or the row template; null for none
        [[nodiscard]] static UIElement* FindRenameField(const UIElement& row);
        [[nodiscard]] bool CanRename(PoolString node) const;
        /// Whether @p node is chosen, by `selectionBind` or else by the source
        [[nodiscard]] bool IsMarked(PoolString node);
        /// Splits the text of `selectionBind` again when it is another
        void ReadMarks();
        void DrawArrow(IRenderer& renderer, const Rect& gutter, bool expanded, const Color& color) const;

        IntrusivePtr<UITreeSource> _treeSource;  ///< the app's
        IntrusivePtr<UITreeVariables> _variables;
        UITreeRows _rows;
        PoolString _anchor;           ///< where a range starts
        PoolString _lastClicked;      ///< a double click is two clicks on one node
        PoolString _renaming;         ///< the node whose row shows the rename field
        bool _renameWaiting = false;  ///< the field has no keyboard yet
        PoolString _marksBind;        ///< `selectionBind` as `_marks` was read
        String _marksText;            ///< the value of that variable
        Vector<StringView> _marks;    ///< the keys in `_marksText`, sorted
        uint64_t _marksVersion = 0;   ///< of the variables at the last look
    };

}  // namespace BECore
