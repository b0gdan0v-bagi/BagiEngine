#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UICanvasScaler.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UILayoutValidator.h>
#include <BECore/UI/UIPages.h>
#include <BECore/UI/UIRegions.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UITransitionComponent.h>
#include <BECore/UI/UIVariant.h>
#include <BECore/UI/UIWindowLayer.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The layout of one canvas as pure code: scale and bounds, variants, the laid-out tree, a hit test and the validator. No scene, window or renderer.
     *
     * UICanvasComponent owns one and feeds it the context of the frame. It is separate so that the layout is built, run and validated in a test over a matrix of
     * sizes without a scene. The fields are public: change them and call Invalidate() (the settings in `params` are noticed by themselves).
     *
     * Update() works in this order: resolve the scale and bounds (UICanvasScaler), choose the variants of the bounds (UIVariants::Apply, only when
     * the bounds changed or after Invalidate()), lay the tree out in the content bounds (UITreeLayout), an element that names a published region in that
     * region. It does nothing when neither the context, the params, the `regions` nor the tree changed. A change of `regions` lays the tree out again and
     * does not choose the variants again: they depend on the bounds and the named states only.
     *
     * **Lists.** Update() asks each `UIListView` of the last layout whether its items are others now (`UIListView::Poll`): another count or source lays the canvas out again, another
     * version binds the shown items in place. Each `UITable` is asked too (`UITable::Poll`): a column of another width places its header row and rows again, with no layout of the canvas.
     *
     * **Named states.** While a variant of these bounds has a `state:` part, Update() looks at which of those states are on in the tree, only after a state or a UI variable changed, and when it is
     * another set chooses the variants and lays out again, with no Invalidate().
     *
     * **Pages.** Right after the variants each `UIPages` hides every child but the one it shows. Update() looks at the variables they are bound to and, when another page
     * is to be shown, chooses the variants and lays out again as after Invalidate(): that is what gives the page that comes back its authored `active`.
     *
     * **Windows.** Right after the variants each `UIWindowLayer` hides the windows that are not open and orders the others. Update() looks at `UIWindows::GetVersion()` (and at whether the
     * scenes are edited, for the preview) and, when it moved, chooses the variants and lays out again. After the tree layout the dim of a layer takes the canvas bounds.
     *
     * **Transitions.** After the variants (and on every layout) a pass `Sync`s the run of each `UITransitionComponent` with the element's authored `active.visible`, makes a leaving element visible
     * again so it keeps its rect and is drawn, and sets `UIElement::inputLocked` on the subtree of a transitioning element whose input is off. The authored state is the target.
     */
    class UICanvasLayout {
    public:
        /**
         * @brief Lays a live canvas out for other contexts and gives it back when it goes out of scope: the context, the rects and `active` of the elements and the runs of their
         * `UITransitionComponent`s. A canvas that had no layout has none again.
         *
         * A probed layout shows the authored state: no transition animates and no element is "leaving". The tree is not to be edited while the probe lives. `GetLayoutRuns()` moves, so whatever is
         * keyed by it looks again.
         */
        class Probe {
        public:
            struct SavedTransition {
                IntrusivePtr<UITransitionComponent> component;  ///< held: a probed layout may make the items of a list anew and free the old ones
                UITransitionRun run;
                bool held = false;
            };

            /// @p saved is the caller's, so a probe that repeats allocates nothing
            Probe(UICanvasLayout& canvas, Vector<SavedTransition>& saved);
            ~Probe();

            Probe(const Probe&) = delete;
            Probe& operator=(const Probe&) = delete;

            /// Lays the canvas out for @p context, with its `params` and `regions` as they are
            void Lay(const UILayoutContext& context);

        private:
            UICanvasLayout& _canvas;
            Vector<SavedTransition>& _saved;
            UILayoutContext _live;
            bool _hadLayout = false;
        };

        UICanvasScaleParams params;
        IntrusivePtr<UIElement> root = New<UIElement>();  ///< the canvas itself: its children are the elements; its rect is the content bounds
        Vector<UIVariant> variants;
        UIRegionSet regions;  ///< the rectangles the game published, in canvas units; noticed by Update() by themselves, like `params`
        double time = 0.0;    ///< game time of this frame in seconds, for the transitions of the elements; the owner sets it before Update() (it is no part of what makes Update() lay out again)

        /// @return true when the layout was computed again
        bool Update(const UILayoutContext& context);

        /// Asks the transition runs of the elements (`UITransitionComponent`) whether one ended at @p now; then the layout is invalidated, so the next Update() lets a hidden element go (its rect
        /// is cleared) and unlocks the input of a shown one. A steady canvas pays a loop over the elements that have the component. @return true when a run ended
        bool AdvanceTransitions(double now);

        /// Whether a transition run of an element, as the last Update() found them, is on at @p now
        [[nodiscard]] bool IsTransitioning(double now) const;

        /// Moves the scroll views the last layout found over @p seconds, their content with them, and their bars to the game time @p now; one that cannot scroll (`UIScrollView::TakesScroll`, or
        /// an element above it is disabled) loses what the pointer left moving, and one with no rect is at the target of its glide at once. @return the game time the next frame of theirs is at
        /// (@p now while one moves or is dragged), nothing when they rest
        [[nodiscard]] Optional<double> AdvanceScrolls(float seconds, double now);

        /// Ends the drag and the inertia of every scroll view (`UIScrollView::StopUserMotion`)
        void StopScrolls();

        /// The tree or the variants were edited: the next Update() chooses the variants and lays out again
        void Invalidate() {
            _valid = false;
            ++_editRevision;
        }

        /// Moves at every Invalidate(), so that what remembers whether an element is in the tree knows when to look again
        [[nodiscard]] uint64_t GetEditRevision() const {
            return _editRevision;
        }

        /// The layout in the tree is current: no Invalidate() since the last Update() that laid out
        [[nodiscard]] bool IsValid() const {
            return _valid;
        }

        /// False until the first Update()
        [[nodiscard]] bool HasLayout() const {
            return _hasContext;
        }

        [[nodiscard]] const UICanvasResolved& GetResolved() const {
            return _resolved;
        }

        [[nodiscard]] const UILayoutContext& GetContext() const {
            return _context;
        }

        /// How many times the variants were chosen and how many times the tree was laid out: tests read them to show that a stable canvas does neither
        [[nodiscard]] uint32_t GetVariantRuns() const {
            return _variantRuns;
        }
        [[nodiscard]] uint32_t GetLayoutRuns() const {
            return _layoutRuns;
        }

        /// The last layout found a `UIWindowLayer`, so something can be covered
        [[nodiscard]] bool HasWindowLayers() const {
            return !_windowLayers.empty();
        }

        /**
         * @brief Whether @p element is out of the player's reach: drawn under the shown dim of a window layer (in a popup of such an element too), or in a window that is closed.
         *
         * False for an element that is not in the tree. An element that holds the dim is not under it. A walk of the tree while there is a layer, nothing otherwise; allocates nothing
         */
        [[nodiscard]] bool IsCovered(const UIElement& element) const;

        /// The open window that is drawn over the other open windows of the layers, as of the last layout: what a Back closes. Empty when no layer shows one
        [[nodiscard]] PoolString FindTopWindow(const UIWindows& windows) const;

        /// A tree view of the last layout whose rename waits for the keyboard, null for none
        [[nodiscard]] UITreeView* FindRenameWaiting() const;

        /// Moves when a list changed what is drawn or in which order with no layout run (`UIListView::GetDrawListRevision`): with `GetLayoutRuns()` the key of a draw list
        [[nodiscard]] uint64_t GetListRevision() const;

        /// A point in render output pixels as a point of the canvas, using the layout of the last Update()
        [[nodiscard]] Pair<float, float> OutputToCanvas(float outputX, float outputY) const;

        /**
         * @brief The topmost hit-testable element at a point of the canvas, or null.
         *
         * Topmost is the one drawn last: a child before its parent, a later sibling before an earlier one. Hidden elements are not found.
         * A child is found outside its parent's rect unless the parent `ClipsChildren()`. The children of an open popup (`UIElement::HasPopupChildren`) are tested first, as they are drawn last; the
         * normal pass never goes into the children of a popup element.
         */
        [[nodiscard]] UIElement* HitTest(float canvasX, float canvasY) const;

        /**
         * @brief The topmost visible element at a point of the canvas that an editor can pick, or null: the root is never one.
         *
         * The same walk and order as HitTest(), but an element counts when it is hit-testable **or draws something** (a `color` that is not transparent, or a non-empty `components`),
         * so a plain label or a colored panel is found although it takes no input. HitTest() and the game's input are not changed by it.
         * It stays out of what is no part of the authored tree: the items of a list and the body of a table.
         */
        [[nodiscard]] UIElement* PickElement(float canvasX, float canvasY) const;

        /**
         * @brief The part of the rect of @p element that the elements that clip their children leave to be seen, in canvas units; the zero rect when nothing is left, or when the element is not
         * in the tree. An ancestor of a popup element does not cut the popup's children. Allocates nothing
         */
        [[nodiscard]] Rect VisibleRect(const UIElement& element) const;

        /// The two steps of `VisibleRect`, for a walk of the tree that carries the clip along: what @p cut leaves of @p rect (the zero rect when nothing; no cut leaves all of it), and the
        /// cut the children of @p element are in when the element is in @p cut
        [[nodiscard]] static Rect CutRect(const Rect& rect, const Optional<Rect>& cut);
        [[nodiscard]] static Optional<Rect> CutBelow(const UIElement& element, const Optional<Rect>& cut);

        /// Calls @p visit for each element with `HasPopupChildren()` that is open, in tree order; only visible ones, and a popup inside the children of another is not looked for.
        /// Allocates nothing. @p visit may call `ClosePopup()` on the element it is given (the walk has read the flag and does not enter it); nothing else may change the tree inside one
        void ForEachOpenPopup(FunctionRef<void(UIElement&)> visit) const;

        /// Whether any popup is open: ForEachOpenPopup() that stops at the first one
        [[nodiscard]] bool HasOpenPopup() const;

        /// The open popups in tree order as a list. **Allocates**: for tests and tools, never for a frame (use ForEachOpenPopup())
        [[nodiscard]] Vector<UIElement*> OpenPopups() const;

        [[nodiscard]] Vector<UILayoutIssue> Validate(const UILayoutValidatorOptions& options) const;

        /**
         * @brief Validate(), and what a named state adds to it: each state the variants of these bounds name is turned on for every element in turn, the canvas is laid out and checked under a
         * `Probe`, and the live layout is given back.
         *
         * Only what is not among the earlier findings is added, with `UILayoutIssue::state`. Each state alone: combinations are not looked at. With no `state:` condition, or before the first
         * layout, it is Validate() and nothing is laid out.
         */
        [[nodiscard]] Vector<UILayoutIssue> ValidateStates(const UILayoutValidatorOptions& options);

    private:
        /// The page a `UIPages` of the tree named at the last choice of the variants; `named` is only compared, never read
        struct PagesChoice {
            IntrusivePtr<UIPages> pages;
            const UIElement* named = nullptr;
        };

        /// Back to the state of a canvas that no Update() ran on
        void ForgetLayout();

        /// Asks the lists of the last layout for new data and the tables for new column widths. @return true when one needs a layout
        [[nodiscard]] bool PollViews();

        /// Whether a variable names another page of one of `_pages` than at the last choice. Costs one comparison while no variable changes
        [[nodiscard]] bool HavePagesMoved();

        /// Whether another set of `_variantStates` is on in the tree than at the last choice. Costs two comparisons while no state and no variable changes
        [[nodiscard]] bool HaveStatesMoved();

        /// Lists in `_variantStates` the states the variants of the bounds name and in `_statesOn` those that are on
        void FollowStates();

        /// Whether the windows, or whether the scenes are edited, changed since the last choice
        [[nodiscard]] bool HaveWindowsMoved() const;

        /// What follows a choice of the variants in the subtree of @p element: hides the pages that are not shown and lists its `UIPages` in `_pages`, arranges the window layers and lists them in
        /// `_windowLayers`, gives each list the variants its items need (@p parent: what is above @p element) and tells each table to bring its shown children up to date
        void FollowVariants(UIElement& element, const UIStateLineage* parent);

        UICanvasScaleParams _params;
        UIRegionSet _regions;
        UILayoutContext _context;
        UICanvasResolved _resolved;
        bool _valid = false;       // the layout in the tree is current
        bool _hasContext = false;  // an Update() has run
        Rect _variantBounds;
        bool _variantsChosen = false;
        uint32_t _variantRuns = 0;
        uint32_t _layoutRuns = 0;
        uint64_t _editRevision = 0;
        Vector<IntrusivePtr<UITransitionComponent>> _transitions;  ///< the components found by the last layout, in tree order; kept so a steady frame allocates nothing
        Vector<IntrusivePtr<UIScrollView>> _scrollViews;           ///< the same for the scroll views, hidden ones too
        Vector<IntrusivePtr<UIElement>> _scrollPath;               ///< scratch of AdvanceScrolls
        Vector<PagesChoice> _pages;                                ///< found when the variants were last chosen, hidden ones too
        uint64_t _pagesVarsVersion = 0;                            ///< `UIVars::GetVersion()` when `_pages` were last looked at
        Vector<PoolString> _variantStates;                         ///< the states the variants of the last choice name
        Vector<UIStateOn> _statesOn;                               ///< what of them was on then
        Vector<UIStateOn> _statesScratch;                          ///< scratch of HaveStatesMoved
        uint64_t _stateRevision = 0;                               ///< `UIEnvironment::GetStateRevision()` when the states were last looked at
        uint64_t _statesVarsVersion = 0;                           ///< `UIVars::GetVersion()` then
        Vector<IntrusivePtr<UIWindowLayer>> _windowLayers;         ///< found when the variants were last chosen, hidden ones too
        uint64_t _windowsVersion = 0;                              ///< `UIWindows::GetVersion()` at that choice
        bool _windowsEditing = false;                              ///< `PlaySession::IsEditing()` at that choice
    };

}  // namespace BECore
