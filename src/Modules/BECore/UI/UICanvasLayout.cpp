#include "UICanvasLayout.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UIListView.h>
#include <BECore/UI/UITable.h>
#include <BECore/UI/UITreeLayout.h>
#include <BECore/UI/UITreeView.h>
#include <BECore/UI/UIVars.h>
#include <BECore/UI/UIWindows.h>

namespace BECore {

    namespace {

        /// The topmost visible element at a point that @p accepts: a child before its parent, a later sibling before an earlier one. Without @p entersLists a list's items are not looked at
        template <typename TAccept>
        UIElement* FindIn(UIElement& element, float x, float y, const TAccept& accept, bool entersLists) {
            if (!element.active.visible) {
                return nullptr;
            }
            const Rect& rect = element.rect;
            const bool inside = x >= rect.x && y >= rect.y && x < rect.x + rect.w && y < rect.y + rect.h;
            if (!inside && element.ClipsChildren()) {
                return nullptr;  // nothing under it shows here
            }
            // The children of a popup element are found through the overlay pass of FindTopmost(), not here
            if (!element.HasPopupChildren() && (entersLists || !element.AsListView())) {
                // A walk that stays out of the lists picks for the editor, which has nothing to edit in the dim of a window layer either
                const UIWindowLayer* layer = entersLists ? nullptr : element.AsWindowLayer();
                // Of a table only the header row is authored
                const UITable* table = entersLists ? nullptr : element.AsTable();
                for (auto it = element.GetShownChildren().rbegin(); it != element.GetShownChildren().rend(); ++it) {
                    if ((layer && it->Get() == layer->GetDim()) || (table && it->Get() != table->GetHeader())) {
                        continue;
                    }
                    if (UIElement* hit = FindIn(**it, x, y, accept, entersLists)) {
                        return hit;
                    }
                }
            }
            return inside && accept(element) ? &element : nullptr;
        }

        /// The rect of @p searched cut by @p cut and by the clipping elements between @p element and it; nothing when it is not below @p element
        Optional<Rect> FindVisibleRect(const UIElement& element, const UIElement& searched, const Optional<Rect>& cut) {
            if (&element == &searched) {
                return UICanvasLayout::CutRect(element.rect, cut);
            }
            const Optional<Rect> below = UICanvasLayout::CutBelow(element, cut);
            for (const auto& child : element.GetShownChildren()) {
                if (const Optional<Rect> found = FindVisibleRect(*child, searched, below)) {
                    return found;
                }
            }
            return {};
        }

        void VisitOpenPopups(UIElement& element, FunctionRef<void(UIElement&)> visit) {
            if (!element.active.visible) {
                return;
            }
            if (element.HasPopupChildren()) {
                if (element.IsPopupOpen()) {
                    visit(element);
                }
                return;
            }
            for (const auto& child : element.GetShownChildren()) {
                VisitOpenPopups(*child, visit);
            }
        }

        bool AnyOpenPopup(const UIElement& element) {
            if (!element.active.visible) {
                return false;
            }
            if (element.HasPopupChildren()) {
                return element.IsPopupOpen();
            }
            for (const auto& child : element.GetShownChildren()) {
                if (AnyOpenPopup(*child)) {
                    return true;
                }
            }
            return false;
        }

        /// The children of the open popups, the topmost first: the reverse of the tree order, so a later popup comes before an earlier one and a later child before an earlier one
        template <typename TAccept>
        UIElement* FindInPopups(UIElement& element, float x, float y, const TAccept& accept, bool entersLists) {
            if (!element.active.visible || (!entersLists && element.AsListView())) {
                return nullptr;
            }
            if (element.HasPopupChildren()) {
                if (!element.IsPopupOpen()) {
                    return nullptr;
                }
                for (auto child = element.GetShownChildren().rbegin(); child != element.GetShownChildren().rend(); ++child) {
                    if (UIElement* hit = FindIn(**child, x, y, accept, entersLists)) {
                        return hit;
                    }
                }
                return nullptr;
            }
            for (auto child = element.GetShownChildren().rbegin(); child != element.GetShownChildren().rend(); ++child) {
                if (UIElement* hit = FindInPopups(**child, x, y, accept, entersLists)) {
                    return hit;
                }
            }
            return nullptr;
        }

        void CollectScrollViews(UIElement& element, Vector<IntrusivePtr<UIScrollView>>& views) {
            if (UIScrollView* view = element.AsScrollView()) {
                views.push_back(IntrusivePtr<UIScrollView>(view));
            }
            for (const auto& child : element.GetShownChildren()) {
                CollectScrollViews(*child, views);
            }
        }

        void SaveTransitions(UIElement& element, Vector<UICanvasLayout::Probe::SavedTransition>& saved) {
            if (UITransitionComponent* transition = element.GetComponent<UITransitionComponent>()) {
                saved.push_back({IntrusivePtr<UITransitionComponent>(transition), transition->run, transition->held});
            }
            for (const auto& child : element.GetShownChildren()) {
                SaveTransitions(*child, saved);
            }
        }

        void ClearResults(UIElement& element) {
            element.active = {};
            element.activePaint = {};
            element.rect = {};
            element.inputLocked = false;
            for (const auto& child : element.GetShownChildren()) {
                ClearResults(*child);
            }
        }

        /// The pass of the transitions over the whole tree (a hidden element too: its children have their own flags). @p variantsChosen: `active` was just reset from `style`, so a `held` element
        /// is not visible by its own state any more or again; otherwise the pass of the last layout left `active.visible` true for it and gives the authored `false` back first
        void SyncTransitions(UIElement& element, double now, bool inheritedLock, bool variantsChosen, Vector<IntrusivePtr<UITransitionComponent>>& found) {
            bool lock = inheritedLock;
            if (UITransitionComponent* transition = element.GetComponent<UITransitionComponent>()) {
                if (transition->held && !variantsChosen) {
                    element.active.visible = false;
                }
                transition->held = false;
                const UITransitionSpec spec = transition->MakeSpec();
                transition->run.Sync(element.active.visible, now, spec);
                if (transition->run.IsLeaving(now)) {
                    element.active.visible = true;  // it is drawn, laid out and hit until the run ends
                    transition->held = true;
                }
                lock = lock || (transition->run.IsTransitioning(now) && !spec.inputDuringTransition);
                found.push_back(IntrusivePtr<UITransitionComponent>(transition));
            }
            element.inputLocked = lock;
            const UIWindowLayer* layer = element.AsWindowLayer();
            for (const auto& child : element.GetShownChildren()) {
                // A window that is closed and still hides takes no input, whatever its transition says
                SyncTransitions(*child, now, lock || (layer && layer->IsClosed(*child)), variantsChosen, found);
            }
        }

        /**
         * @brief The walk of IsCovered(), the topmost first, so every dim met before @p searched is drawn over it
         *
         * @p shown: no ancestor is hidden, so a dim below counts. @p underDim: a shown dim was met already. @return true when @p searched was found, its answer in @p covered
         */
        bool FindCovered(const UIElement& element, const UIElement& searched, bool shown, bool inClosedWindow, bool& underDim, bool& covered) {
            const bool above = underDim;  // a dim inside the element is not over it
            const bool childrenShown = shown && element.active.visible;
            const UIWindowLayer* layer = element.AsWindowLayer();
            const Span<const IntrusivePtr<UIElement>> children = element.GetShownChildren();
            for (auto it = children.rbegin(); it != children.rend(); ++it) {
                const UIElement& child = **it;
                if (FindCovered(child, searched, childrenShown, inClosedWindow || (layer && layer->IsClosed(child)), underDim, covered)) {
                    return true;
                }
                underDim = underDim || (layer && &child == layer->GetDim() && childrenShown && child.active.visible);
            }
            if (&element != &searched) {
                return false;
            }
            covered = above || inClosedWindow;
            return true;
        }

        /// The walk of FindTopWindow(), the topmost first: what is inside a window is over the window itself
        PoolString FindShownWindow(const UIElement& element, const UIWindows& windows) {
            if (!element.active.visible) {
                return {};
            }
            const UIWindowLayer* layer = element.AsWindowLayer();
            const Span<const IntrusivePtr<UIElement>> children = element.GetShownChildren();
            for (auto it = children.rbegin(); it != children.rend(); ++it) {
                const UIElement& child = **it;
                if (layer && layer->IsClosed(child)) {
                    continue;
                }
                if (const PoolString found = FindShownWindow(child, windows); !found.Empty()) {
                    return found;
                }
                // The model is asked too: a window may have been closed since the layout
                if (layer && &child != layer->GetDim() && child.active.visible && windows.Find(child.name)) {
                    return child.name;
                }
            }
            return {};
        }

    }  // namespace

    UICanvasLayout::Probe::Probe(UICanvasLayout& canvas, Vector<SavedTransition>& saved) : _canvas(canvas), _saved(saved), _live(canvas._context), _hadLayout(canvas._hasContext) {
        _saved.clear();
        SaveTransitions(*_canvas.root, _saved);
    }

    UICanvasLayout::Probe::~Probe() {
        // The runs go back before the layout: the pass of the transitions reads them, and a run that a probed context started would keep an element visible in the live layout
        for (const SavedTransition& entry : _saved) {
            entry.component->run = entry.run;
            entry.component->held = entry.held;
        }
        _saved.clear();  // the vector outlives the probe and must not keep the tree alive
        if (_hadLayout) {
            _canvas.Invalidate();
            _canvas.Update(_live);
        } else {
            _canvas.ForgetLayout();
        }
    }

    void UICanvasLayout::Probe::Lay(const UILayoutContext& context) {
        // A run that starts from nothing snaps to its target at the first layout
        for (const SavedTransition& entry : _saved) {
            entry.component->run = UITransitionRun{};
            entry.component->held = false;
        }
        _canvas.Invalidate();
        _canvas.Update(context);
    }

    void UICanvasLayout::ForgetLayout() {
        ClearResults(*root);
        _transitions.clear();
        _scrollViews.clear();
        _pages.clear();
        _windowLayers.clear();
        _variantStates.clear();
        _statesOn.clear();
        _context = {};
        _resolved = {};
        _hasContext = false;
        _variantsChosen = false;
        _valid = false;
    }

    bool UICanvasLayout::HavePagesMoved() {
        if (_pages.empty()) {
            return false;
        }
        const uint64_t version = CoreManager::GetUIVars().GetVersion();
        if (version == _pagesVarsVersion) {
            return false;
        }
        _pagesVarsVersion = version;
        return std::any_of(_pages.begin(), _pages.end(), [](const PagesChoice& choice) { return choice.pages->FindNamedPage() != choice.named; });
    }

    bool UICanvasLayout::HaveStatesMoved() {
        if (_variantStates.empty()) {
            return false;
        }
        const uint64_t revision = CoreManager::GetUIEnvironment().GetStateRevision();
        const uint64_t varsVersion = CoreManager::GetUIVars().GetVersion();
        if (revision == _stateRevision && varsVersion == _statesVarsVersion) {
            return false;
        }
        _stateRevision = revision;
        _statesVarsVersion = varsVersion;
        _statesScratch.clear();
        UIVariants::CollectStatesOn(*root, _variantStates, _statesScratch);
        return _statesScratch != _statesOn;
    }

    void UICanvasLayout::FollowStates() {
        _variantStates.clear();
        for (const UIVariant& variant : variants) {
            if (!variant.when.Matches(_resolved.bounds)) {
                continue;
            }
            for (const PoolString state : variant.when.states) {
                if (eastl::find(_variantStates.begin(), _variantStates.end(), state) == _variantStates.end()) {
                    _variantStates.push_back(state);
                }
            }
        }
        _statesOn.clear();
        if (_variantStates.empty()) {
            return;
        }
        _stateRevision = CoreManager::GetUIEnvironment().GetStateRevision();
        _statesVarsVersion = CoreManager::GetUIVars().GetVersion();
        UIVariants::CollectStatesOn(*root, _variantStates, _statesOn);
    }

    bool UICanvasLayout::HaveWindowsMoved() const {
        return !_windowLayers.empty() && (CoreManager::GetUIWindows().GetVersion() != _windowsVersion || CoreManager::GetPlaySession().IsEditing() != _windowsEditing);
    }

    bool UICanvasLayout::IsCovered(const UIElement& element) const {
        if (_windowLayers.empty() || !root) {
            return false;
        }
        bool underDim = false;
        bool covered = false;
        FindCovered(*root, element, true, false, underDim, covered);
        return covered;
    }

    PoolString UICanvasLayout::FindTopWindow(const UIWindows& windows) const {
        return !_windowLayers.empty() && root ? FindShownWindow(*root, windows) : PoolString{};
    }

    bool UICanvasLayout::PollViews() {
        bool changed = false;
        for (const auto& view : _scrollViews) {
            if (UITable* table = view->AsTable()) {
                changed = table->Poll() || changed;  // a new column width alone moves nothing else of the canvas
            } else if (UIListView* list = view->AsListView()) {
                changed = list->Poll() || changed;
            }
        }
        return changed;
    }

    UITreeView* UICanvasLayout::FindRenameWaiting() const {
        for (const auto& view : _scrollViews) {
            if (UITreeView* tree = view->AsTreeView(); tree && tree->IsRenameWaiting()) {
                return tree;
            }
        }
        return nullptr;
    }

    uint64_t UICanvasLayout::GetListRevision() const {
        uint64_t revision = 0;
        for (const auto& view : _scrollViews) {
            if (const UIListView* list = view->AsListView()) {
                revision += list->GetDrawListRevision();
            }
        }
        return revision;
    }

    void UICanvasLayout::FollowVariants(UIElement& element, const UIStateLineage* parent) {
        const UIStateLineage lineage{element, parent};
        if (UIPages* pages = element.AsPages()) {
            _pages.push_back({IntrusivePtr<UIPages>(pages), pages->HideOtherPages()});
        }
        if (UIWindowLayer* layer = element.AsWindowLayer()) {
            layer->ArrangeWindows(CoreManager::GetUIWindows(), _windowsEditing, time);
            _windowLayers.push_back(IntrusivePtr<UIWindowLayer>(layer));
        }
        if (UIListView* list = element.AsListView()) {
            list->FollowVariants(variants, _resolved.bounds, lineage);
        }
        if (UITable* table = element.AsTable()) {
            table->SyncParts();  // before the walk below, and the later ones, read its shown children
        }
        for (const auto& child : element.GetShownChildren()) {
            FollowVariants(*child, &lineage);
        }
    }

    bool UICanvasLayout::Update(const UILayoutContext& context) {
        BE_PROFILE_SCOPE("UICanvasLayout::Update");
        BE_MEM_TAG(UI);
        if (HavePagesMoved() || HaveWindowsMoved() || HaveStatesMoved() || (_valid && PollViews())) {
            _valid = false;
        }
        if (_valid && _hasContext && context == _context && params == _params && regions == _regions) {
            return false;
        }

        _context = context;
        _params = params;
        _regions = regions;
        _hasContext = true;
        _resolved = UICanvasScaler::Resolve(params, context);

        // The variants depend on the bounds and the named states: a change of the regions, the safe area or the density alone does not choose again
        bool variantsChosen = false;
        if (!_valid || !_variantsChosen || _resolved.bounds != _variantBounds) {
            UIVariants::Apply(*root, variants, _resolved.bounds);
            FollowStates();
            _pages.clear();
            _windowLayers.clear();
            _windowsVersion = CoreManager::GetUIWindows().GetVersion();
            _windowsEditing = CoreManager::GetPlaySession().IsEditing();
            FollowVariants(*root, nullptr);
            if (!_pages.empty()) {
                _pagesVarsVersion = CoreManager::GetUIVars().GetVersion();
            }
            _variantBounds = _resolved.bounds;
            _variantsChosen = true;
            variantsChosen = true;
            ++_variantRuns;
        }

        _transitions.clear();
        SyncTransitions(*root, time, false, variantsChosen, _transitions);

        UITreeLayout::Run(*root, _resolved.contentBounds, _resolved.bounds, _regions);
        for (const auto& layer : _windowLayers) {
            layer->CoverBounds(_resolved.bounds);
        }
        _scrollViews.clear();
        CollectScrollViews(*root, _scrollViews);
        ++_layoutRuns;
        _valid = true;
        return true;
    }

    bool UICanvasLayout::AdvanceTransitions(double now) {
        bool ended = false;
        for (const auto& transition : _transitions) {
            ended = transition->run.TakeFinished(now) || ended;
        }
        if (ended) {
            Invalidate();
        }
        return ended;
    }

    bool UICanvasLayout::IsTransitioning(double now) const {
        return std::any_of(_transitions.begin(), _transitions.end(), [now](const auto& transition) { return transition->run.IsTransitioning(now); });
    }

    Optional<double> UICanvasLayout::AdvanceScrolls(float seconds, double now) {
        Optional<double> next;
        for (const auto& view : _scrollViews) {
            bool takes = view->TakesScroll();
            if (takes && (view->GetMotion().IsMoving() || view->GetMotion().IsDragging() || view->IsThumbHeld())) {
                // Only a view that has something to stop pays the walk to it
                _scrollPath.clear();
                takes = !root->FindPathTo(*view, _scrollPath) || std::none_of(_scrollPath.begin(), _scrollPath.end(), [](const auto& element) { return element->IsDisabled(); });
                _scrollPath.clear();
            }
            if (!takes) {
                view->StopUserMotion();
            }
            if (view->rect.IsEmpty()) {
                view->FinishGlide();  // no picture to glide over, and no frame would ever end it
            } else if (view->Advance(seconds)) {
                next = now;
            }
            if (const Optional<double> bar = view->AdvanceBar(now)) {
                next = next ? std::min(*next, *bar) : *bar;
            }
        }
        return next;
    }

    void UICanvasLayout::StopScrolls() {
        for (const auto& view : _scrollViews) {
            view->StopUserMotion();
        }
    }

    Pair<float, float> UICanvasLayout::OutputToCanvas(float outputX, float outputY) const {
        return {_resolved.transform.ToViewX(outputX), _resolved.transform.ToViewY(outputY)};
    }

    void UICanvasLayout::ForEachOpenPopup(FunctionRef<void(UIElement&)> visit) const {
        if (root) {
            VisitOpenPopups(*root, visit);
        }
    }

    bool UICanvasLayout::HasOpenPopup() const {
        return root && AnyOpenPopup(*root);
    }

    Vector<UIElement*> UICanvasLayout::OpenPopups() const {
        Vector<UIElement*> popups;
        ForEachOpenPopup([&popups](UIElement& popup) { popups.push_back(&popup); });
        return popups;
    }

    namespace {

        /// The walk of HitTest() and PickElement(): the open popups first, then the tree; they differ in what @p accept takes
        template <typename TAccept>
        UIElement* FindTopmost(const UICanvasLayout& layout, float x, float y, const TAccept& accept, bool entersLists) {
            if (!layout.HasLayout() || !layout.root) {
                return nullptr;
            }
            // The open popups are drawn above the whole tree, so they are tested first (FindInPopups)
            if (UIElement* hit = FindInPopups(*layout.root, x, y, accept, entersLists)) {
                return hit;
            }
            return FindIn(*layout.root, x, y, accept, entersLists);
        }

    }  // namespace

    UIElement* UICanvasLayout::HitTest(float canvasX, float canvasY) const {
        return FindTopmost(*this, canvasX, canvasY, [](const UIElement& element) { return element.IsHitTestable(); }, true);
    }

    UIElement* UICanvasLayout::PickElement(float canvasX, float canvasY) const {
        const UIElement* canvasRoot = root.Get();
        // The items of a list are no elements of the authored tree, so there is nothing to edit in one: the list is what is picked
        const auto picked = [canvasRoot](const UIElement& element) { return &element != canvasRoot && (element.IsHitTestable() || element.color.a > 0 || !element.components.empty()); };
        return FindTopmost(*this, canvasX, canvasY, picked, false);
    }

    Rect UICanvasLayout::CutRect(const Rect& rect, const Optional<Rect>& cut) {
        if (!cut) {
            return rect;
        }
        const float left = std::max(rect.x, cut->x);
        const float top = std::max(rect.y, cut->y);
        const float right = std::min(rect.x + rect.w, cut->x + cut->w);
        const float bottom = std::min(rect.y + rect.h, cut->y + cut->h);
        return right > left && bottom > top ? Rect{left, top, right - left, bottom - top} : Rect{};
    }

    Optional<Rect> UICanvasLayout::CutBelow(const UIElement& element, const Optional<Rect>& cut) {
        if (element.HasPopupChildren()) {
            return {};  // a popup is drawn over the whole tree
        }
        return element.ClipsChildren() ? Optional<Rect>{CutRect(element.rect, cut)} : cut;
    }

    Rect UICanvasLayout::VisibleRect(const UIElement& element) const {
        return root ? FindVisibleRect(*root, element, {}).value_or(Rect{}) : Rect{};
    }

    Vector<UILayoutIssue> UICanvasLayout::Validate(const UILayoutValidatorOptions& options) const {
        return UILayoutValidator::Validate(*root, _resolved, options, _regions);
    }

    Vector<UILayoutIssue> UICanvasLayout::ValidateStates(const UILayoutValidatorOptions& options) {
        Vector<UILayoutIssue> issues = Validate(options);
        if (!_hasContext || _variantStates.empty()) {
            return issues;
        }
        const Vector<PoolString> states = _variantStates;  // the layouts of the probe list them anew
        const UILayoutContext context = _context;
        Vector<Probe::SavedTransition> saved;
        Probe probe(*this, saved);
        for (const PoolString state : states) {
            if (root->IsStateOn(state)) {
                continue;
            }
            // On for the canvas is on for every element, the items of the lists too
            root->SetState(state, true);
            probe.Lay(context);
            for (UILayoutIssue& found : Validate(options)) {
                const bool known =
                    std::any_of(issues.begin(), issues.end(), [&found](const UILayoutIssue& issue) { return issue.kind == found.kind && issue.source == found.source && issue.other == found.other; });
                if (!known) {
                    found.state = state;
                    issues.push_back(found);
                }
            }
            root->SetState(state, false);  // before the probe gives the live layout back
        }
        return issues;
    }

}  // namespace BECore
