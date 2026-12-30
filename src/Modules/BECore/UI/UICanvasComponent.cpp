#include "UICanvasComponent.h"

#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/PointerId.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/RunStateNotes.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIDocument.h>
#include <BECore/UI/UIElementDefaults.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UITransitionComponent.h>
#include <BECore/UI/UITransitionDraw.h>
#include <BECore/UI/UITreeView.h>
#include <BECore/UI/UIWindows.h>
#include <EASTL/algorithm.h>
#include <Events/SceneEvents.h>
#include <Generated/UICanvasComponent.gen.hpp>
#include <SDL3/SDL_keyboard.h>

namespace BECore {

    namespace {

        template <typename TEvent>
        bool IsTouch(const TEvent& event) {
            return IsTouchPointer(event.which);
        }

        bool SetVisibleIn(SceneNode& node, PoolString nodeName, bool visible) {
            bool found = false;
            if (node.GetName() == nodeName) {
                if (auto canvas = node.GetComponent<UICanvasComponent>()) {
                    canvas->_visible = visible;
                    found = true;
                }
            }
            for (const auto& child : node.GetChildren()) {
                found |= SetVisibleIn(*child, nodeName, visible);
            }
            return found;
        }

        bool SetElementVisibleIn(SceneNode& node, PoolString elementName, bool visible) {
            bool found = false;
            if (auto canvas = node.GetComponent<UICanvasComponent>()) {
                found = canvas->SetElementVisible(elementName, visible);
            }
            for (const auto& child : node.GetChildren()) {
                found |= SetElementVisibleIn(*child, elementName, visible);
            }
            return found;
        }

        bool SetElementStateIn(SceneNode& node, PoolString elementName, PoolString state, bool on) {
            bool found = false;
            if (auto canvas = node.GetComponent<UICanvasComponent>()) {
                found = canvas->SetElementState(elementName, state, on);
            }
            for (const auto& child : node.GetChildren()) {
                found |= SetElementStateIn(*child, elementName, state, on);
            }
            return found;
        }

        /// The element of @p root's subtree that shows @p searched as its own child (`GetShownChildren`); null for @p root itself and for one that is not below it
        UIElement* FindShownParent(UIElement& root, const UIElement& searched) {
            for (const auto& child : root.GetShownChildren()) {
                if (child.Get() == &searched) {
                    return &root;
                }
                if (UIElement* found = FindShownParent(*child, searched)) {
                    return found;
                }
            }
            return nullptr;
        }

    }  // namespace

    UICanvasComponent::~UICanvasComponent() {
        _input.Unregister();
        _holds.EndAll();
    }

    void UICanvasComponent::CollectAssets(Vector<PoolString>& assets) const {
        assets.push_back(_source);
    }

    void UICanvasComponent::AdoptDocument(size_t position) {
        _builtSource = _source;
        _document.Reset();
        if (_source.Empty()) {
            return;
        }
        const auto document = CoreManager::GetResourceManager().Load<UIDocument>(_source.ToStringView());
        if (!document || document->GetState() != ResourceState::Loaded) {
            LOG_ERROR("UICanvasComponent: cannot load the screen '{}'", _source.ToStringView());
            return;
        }
        _document = IntrusivePtr<UIDocument>(document.Get());
        InsertDocument(position);
    }

    void UICanvasComponent::InsertDocument(size_t position) {
        // Errors in the file are logged by Instantiate(); what could be read is used
        UIScreenContent content;
        _document->Instantiate(content);
        Vector<IntrusivePtr<UIElement>>& shown = _layout.root->children;
        shown.insert(shown.begin() + static_cast<ptrdiff_t>(position), content.elements.begin(), content.elements.end());
        _layout.variants.insert(_layout.variants.begin(), content.variants.begin(), content.variants.end());
        _documentRoots = std::move(content.elements);
        _documentVariants = content.variants.size();
    }

    size_t UICanvasComponent::RemoveDocument() {
        CloseAllPopups();
        ClearPointerState();  // the buttons the canvas took stay taken, so their release does not reach the app

        Vector<IntrusivePtr<UIElement>>& shown = _layout.root->children;
        const auto isOfDocument = [this](const IntrusivePtr<UIElement>& element) { return eastl::find(_documentRoots.begin(), _documentRoots.end(), element) != _documentRoots.end(); };
        const auto first = eastl::find_if(shown.begin(), shown.end(), isOfDocument);
        const size_t position = first == shown.end() ? 0 : static_cast<size_t>(first - shown.begin());
        shown.erase(eastl::remove_if(shown.begin(), shown.end(), isOfDocument), shown.end());
        const size_t oldVariants = eastl::min(_documentVariants, static_cast<size_t>(_layout.variants.size()));
        _layout.variants.erase(_layout.variants.begin(), _layout.variants.begin() + static_cast<ptrdiff_t>(oldVariants));
        _documentRoots.clear();
        _documentVariants = 0;
        return position;
    }

    void UICanvasComponent::OnDocumentSwapped() {
        _layout.Invalidate();
        _textFocus.Check();  // after Invalidate(), so the field is searched in the new tree
        CoreManager::GetFrameDemand().Request();
    }

    bool UICanvasComponent::ReplaceDocument(IntrusivePtr<UIDocument> document, PassKey<UIDocumentHotReload>) {
        if (!_authoredAdopted || !document) {
            return false;
        }
        const bool same = _document && _document->HasSameContent(*document);
        _document = std::move(document);  // also when the content is the same: the new one may link a sheet the old one did not
        _builtSource = _source;
        if (same) {
            return false;
        }

        InsertDocument(RemoveDocument());
        OnDocumentSwapped();
        return true;
    }

    void UICanvasComponent::DropNestedDefaults(pugi::xml_node fields) const {
        for (const pugi::xml_node element : fields.child("elements").children()) {
            DropDefaultElementFields(element);
        }
    }

    void UICanvasComponent::Initialize() {
        // Called after loading and again by AddComponent: the written elements are handed over once
        if (_authoredAdopted) {
            return;
        }
        _authoredAdopted = true;
        AdoptDocument(_layout.root->children.size());
        for (const auto& element : _elements) {
            _layout.root->children.push_back(element);
        }
        _adopted = _elements;
        _layout.variants.insert(_layout.variants.end(), _variants.begin(), _variants.end());
        _layout.Invalidate();
    }

    void UICanvasComponent::OnAttached() {
        // The scene attaches its nodes one by one while it fills its tree, so this rank may be provisional: OnDraw() settles it
        _input.Register(*this, GetScene().GetInputOrder(*this));
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &UICanvasComponent::OnUpdate>(this);
    }

    void UICanvasComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        if (!GetNode().IsVisibleInTree()) {
            ClearPointerState();
        }
    }

    void UICanvasComponent::SaveRunState(ISerializer& /*serializer*/, RunStateNotes& notes) {
        if (!_source.Empty()) {
            notes.CannotSave("the elements of its source file", "a load takes them from the file again, so what was changed in them since is lost");
        }
    }

    void UICanvasComponent::OnPropertyWritten(StringView field) {
        if ((field.empty() || field == "source") && _authoredAdopted && _source != _builtSource) {
            AdoptDocument(RemoveDocument());
            OnDocumentSwapped();
        }
        // The layout shares the authored elements, so it has to be told of an edit of one; the settings of the canvas it notices by itself
        if (field.empty() || field == "elements") {
            if (_authoredAdopted && _elements != _adopted) {
                AlignAuthoredElements();
            }
            _layout.Invalidate();
        }
    }

    void UICanvasComponent::AlignAuthoredElements() {
        Vector<IntrusivePtr<UIElement>>& shown = _layout.root->children;
        for (const IntrusivePtr<UIElement>& old : _adopted) {
            if (eastl::find(_elements.begin(), _elements.end(), old) == _elements.end()) {
                shown.erase(eastl::remove(shown.begin(), shown.end(), old), shown.end());
            }
        }
        // A new element goes behind the authored one ahead of it, or behind the elements of the source. One that code took out of the root stays out
        size_t next = eastl::min(static_cast<size_t>(_documentRoots.size()), static_cast<size_t>(shown.size()));
        for (const IntrusivePtr<UIElement>& element : _elements) {
            const auto found = eastl::find(shown.begin(), shown.end(), element);
            if (found != shown.end()) {
                next = static_cast<size_t>(found - shown.begin()) + 1;
            } else if (element && eastl::find(_adopted.begin(), _adopted.end(), element) == _adopted.end()) {
                shown.insert(shown.begin() + static_cast<ptrdiff_t>(next), element);
                ++next;
            }
        }
        _adopted = _elements;
    }

    void UICanvasComponent::OnEnabledChanged() {
        if (IsEnabled()) {
            return;
        }
        _input.ForgetButtons();
        CloseAllPopups();  // also a popup that code opened since the last draw
        ClearPointerState();
        _textFocus.Check();
    }

    void UICanvasComponent::SyncParams() {
        _layout.params = MakeCanvasScaleParams(*this);
        WarnIgnoredExtendToOutput(_layout.params, _extendWarned, "UICanvasComponent", "canvas");
    }

    void UICanvasComponent::UpdateLayout(float outputWidth, float outputHeight) {
        BE_PROFILE_SCOPE("UICanvas::UpdateLayout");
        BE_MEM_TAG(UI);
        if (outputWidth <= 0.0f || outputHeight <= 0.0f) {
            return;
        }
        SyncParams();
        const double now = CoreManager::GetTime().GetTotalTime();
        _layout.time = now;
        _layout.AdvanceTransitions(now);  // a run that ended lays out again, so a hidden element goes and a shown one unlocks
        const UILayoutContext context = MakeCanvasContext(TryGetScene(), TryGetNode(), _space, outputWidth, outputHeight);
        NoteWindow(context);
        _layout.Update(context);
    }

    void UICanvasComponent::ProbeLayout(const UILayoutContext& context, FunctionRef<void()> visit) {
        BE_MEM_TAG(UI);
        SyncParams();
        _layout.time = CoreManager::GetTime().GetTotalTime();
        Vector<UICanvasLayout::Probe::SavedTransition> saved;
        UICanvasLayout::Probe probe(_layout, saved);
        probe.Lay(context);
        visit();
    }

    UILayoutValidatorOptions UICanvasComponent::MakeValidatorOptions() const {
        UILayoutValidatorOptions options;
        options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
        options.pixelDensity = _layout.GetContext().pixelDensity;
        return options;
    }

    Vector<UILayoutIssue> UICanvasComponent::ValidateLayout() const {
        if (!_layout.HasLayout()) {
            return {};
        }
        return _layout.Validate(MakeValidatorOptions());
    }

    Vector<UILayoutIssue> UICanvasComponent::ValidateLayoutStates() {
        if (!_layout.HasLayout()) {
            return {};
        }
        BE_MEM_TAG(UI);
        return _layout.ValidateStates(MakeValidatorOptions());
    }

    void UICanvasComponent::NoteWindow(const UILayoutContext& context) {
        if (_layout.HasLayout() && context == _layout.GetContext()) {
            return;
        }
        _windowView.outputWidth = context.outputWidth;
        _windowView.outputHeight = context.outputHeight;
        _windowView.pixelDensity = context.pixelDensity;
        _windowView.displayScale = context.displayScale;
        _windowView.userScale = context.userScale;
        _windowView.safeArea = context.safeArea;
        ++_windowVersion;
    }

    bool UICanvasComponent::NeedsDrawListRebuild() const {
        // Every edit that changes the list reaches a layout run: a tree or component edit by Invalidate(), a popup by SyncPopups(), a transition by its Sync() or AdvanceTransitions()
        // A list of items binds and reorders its items in place with no layout run; it counts what changes the list
        return _drawListBuilds == 0 || _drawListRoot != _layout.root.Get() || _drawListLayoutRuns != _layout.GetLayoutRuns() || _drawListListRevision != _layout.GetListRevision();
    }

    void UICanvasComponent::UpdateTooltip(UIElement* under, bool touch) {
        _pointerOver = under ? IntrusivePtr<UIElement>(under) : IntrusivePtr<UIElement>{};
        _pointerTouch = touch;
        _pointerStamp = under ? under->recycleStamp : 0;
        RefreshTooltip();
    }

    void UICanvasComponent::RefreshTooltip() {
        if (_pointerOver && _pointerOver->recycleStamp != _pointerStamp) {
            _tooltip.Reset();  // the element is another item of a list now, and the pointer has not moved to it
            _pointerOver.Reset();
        }
        const UIElement* target = _pointerOver.Get();
        const bool hasTooltip = target && !target->GetTooltipText().empty() && target->active.visible && !target->rect.IsEmpty();
        // A mouse hides the tooltip for a press of any button on this canvas; a finger only counts the press that began on the element it is on
        const bool pressed = _pointerTouch ? (_pressed && _pressed == _pointerOver) : _input.HoldsAnyButton(_hoverPointer);
        _tooltip.Update(hasTooltip ? target : nullptr, _pointerTouch, pressed, CoreManager::GetTime().GetTotalTime());
        if (const Optional<double> change = _tooltip.GetNextChangeTime()) {
            CoreManager::GetFrameDemand().WakeAtGameTime(*change);  // the plate comes and goes with no event
        }
    }

    void UICanvasComponent::DrawTooltip(IRenderer& renderer) {
        const UIElement* target = _pointerOver.Get();
        if (!target || !_tooltip.IsShown(target)) {
            return;
        }
        const String& tooltipText = target->GetTooltipText();
        if (!_tooltipPlate) {
            _tooltipPlate = New<UIElement>();
            _tooltipPlate->active.fontSize = UITooltip::kFontSize;
            _tooltipPlate->AddComponent<UITextComponent>().textColor = UITooltip::kTextColor;
        }
        UITextComponent& tooltipLabel = *_tooltipPlate->GetComponent<UITextComponent>();
        if (tooltipLabel.text != tooltipText) {
            tooltipLabel.text = tooltipText;
        }
        const float scale = renderer.GetViewTransform().scale;
        const Vec2 text = tooltipLabel.MeasureText(*_tooltipPlate, UITooltip::kMaxWidth, scale);
        if (text.x <= 0.0f || text.y <= 0.0f) {
            return;
        }
        const Rect plate = UITooltip::Place(target->rect, {text.x + 2.0f * UITooltip::kPadding, text.y + 2.0f * UITooltip::kPadding}, _layout.GetResolved().contentBounds);
        renderer.DrawFilledRect(plate.x, plate.y, plate.w, plate.h, UITooltip::kPlateColor);
        // The text is laid out against the width it was measured with, so it wraps where the measure did; the plate (its left edge and its size) is what shows
        _tooltipPlate->rect = {plate.x + UITooltip::kPadding, plate.y + UITooltip::kPadding, UITooltip::kMaxWidth, text.y};
        tooltipLabel.DrawSelf(renderer, *_tooltipPlate);
    }

    bool UICanvasComponent::SyncPopups() {
        // The list knows the popup owners of the tree it was made of, so while no edit is pending (no Invalidate() since the last layout run, the list is of that run) a frame asks
        // the owners and walks nothing; with an edit pending the walk finds a popup the list does not know
        const bool fromList = _layout.IsValid() && !NeedsDrawListRebuild();
        const auto forEachOpen = [&](FunctionRef<void(UIElement&)> visit) {
            if (fromList) {
                _drawList.ForEachOpenPopupOwner(visit);
            } else {
                _layout.ForEachOpenPopup(visit);
            }
        };
        // Pass 1: which popup stays (the one opened since the last look, the last in tree order; else the one we know) and whether the known one is still open
        UIElement* const known = _popup.Get();
        UIElement* keep = nullptr;
        bool knownIsOpen = false;
        bool anyOpen = false;
        forEachOpen([&](UIElement& popup) {
            anyOpen = true;
            if (&popup == known) {
                knownIsOpen = true;
            } else {
                keep = &popup;
            }
        });
        if (!keep && anyOpen) {
            keep = known;
        }
        bool changed = keep != known;
        if (known && known->IsPopupOpen() && !knownIsOpen) {
            known->ClosePopup();  // it left the list of open popups without being closed: it (or an ancestor) was hidden
        }
        forEachOpen([&](UIElement& popup) {
            if (&popup != keep) {
                popup.ClosePopup();
                changed = true;
            }
        });
        _popup = keep ? IntrusivePtr<UIElement>(keep) : IntrusivePtr<UIElement>{};
        if (changed) {
            _layout.Invalidate();
        }
        return changed;
    }

    void UICanvasComponent::CloseAllPopups() {
        bool changed = static_cast<bool>(_popup);
        _layout.ForEachOpenPopup([&](UIElement& popup) {
            popup.ClosePopup();
            changed = true;
        });
        _popup.Reset();
        if (changed) {
            _layout.Invalidate();
        }
    }

    UIElement* UICanvasComponent::FindPopupOf(const UIElement& element, UIElement*& child) const {
        UIElement* found = nullptr;
        // The last popup in tree order that holds the element wins; inside it the first child that does
        _layout.ForEachOpenPopup([&](UIElement& popup) {
            for (const auto& candidate : popup.children) {
                if (candidate->HasInSubtree(element)) {
                    child = candidate.Get();
                    found = &popup;
                    return;
                }
            }
        });
        return found;
    }

    bool UICanvasComponent::IsInOpenPopup(const UIElement* element) const {
        if (!element) {
            return false;
        }
        bool inside = false;
        _layout.ForEachOpenPopup([&](UIElement& popup) { inside = inside || popup.HasInSubtree(*element); });
        return inside;
    }

    UITransitionSpec UICanvasComponent::MakeTransitionSpec() const {
        return UITransitionSpec::Of(_transitionFade, _transitionScaleFrom, _transitionSlideX, _transitionSlideY, _transitionDuration, _transitionHideDuration, _transitionEase, _transitionInput);
    }

    bool UICanvasComponent::IsLeavingWithInput() const {
        return _transitionInput && !IsShown() && _transition.IsLeaving(CoreManager::GetTime().GetTotalTime());
    }

    bool UICanvasComponent::IsInputLockedByTransition() const {
        return IsShown() && !_transitionInput && _transition.IsShowing(CoreManager::GetTime().GetTotalTime());
    }

    void UICanvasComponent::AdvanceScrolls(double now) {
        // Only the time of frames counts: what game time skipped while the loop slept is no motion
        const double elapsed = std::min(now - _scrollTime, static_cast<double>(CoreManager::GetTime().GetDeltaTime()));
        _scrollTime = now;
        if (!TakesInput() || IsInputLockedByTransition()) {
            _scroll.Cancel();
            _layout.StopScrolls();
        }
        if (const Optional<double> next = _layout.AdvanceScrolls(static_cast<float>(elapsed), now)) {
            CoreManager::GetFrameDemand().WakeAtGameTime(*next);
        }
    }

    void UICanvasComponent::OnDraw() {
        BE_PROFILE_SCOPE("UICanvas::OnDraw");
        BE_MEM_TAG(UI);
        if (_space != CanvasSpace::World && GetScene().GetShotOverride().hideScreenUI) {
            return;
        }
        // The draw order can change after attaching (a node added, a layer edited) and the input order follows it, also while hidden, so a canvas that is shown later (a modal dialog) already
        // has its place
        _input.Reorder(GetScene().GetInputOrder(*this));

        const auto& renderer = CoreManager::GetRenderer();
        const double now = CoreManager::GetTime().GetTotalTime();
        const UITransitionSpec spec = MakeTransitionSpec();
        // Decided here and kept for the events: the editor viewport says what device it previews for the time of its scene pass only
        _deviceShows = _showOn == CanvasShowOn::Touch && (CoreManager::GetPlaySession().IsEditing() || CoreManager::GetUIEnvironment().IsTouchDevice(CoreManager::GetMainWindow().Get()));
        const bool shown = IsShown();
        _transition.Sync(shown, now, spec);  // also while hidden: that is how a change of `_visible` or of the device is found
        const bool leaving = _transition.IsLeaving(now);
        if (!shown && !IsLeavingWithInput()) {
            ClearPointerState();  // a hidden screen keeps no hover and no press
        }
        if (!TakesInput()) {
            _holds.EndAll();  // `inputEnabled` off comes with no event, and a finger that rests sends none
        }
        if (!renderer || (!shown && !leaving)) {
            _textFocus.Check();
            return;
        }
        if (!TakesInput() || _transition.IsTransitioning(now)) {
            _tooltip.Reset();  // a screen that takes no input (turned off while the pointer rested on it) or is on its way in or out shows no tooltip
            _pointerOver.Reset();
        }
        SyncPopups();  // a popup opened or closed by code since the last draw gets its rects now
        UpdateLayout(renderer->GetOutputWidth(), renderer->GetOutputHeight());
        if (!_layout.HasLayout()) {
            return;
        }
        if (DropCovered()) {
            UpdateLayout(renderer->GetOutputWidth(), renderer->GetOutputHeight());
        }
        AdvanceScrolls(now);
        _textFocus.Check();  // the layout or a scroll of a list may have hidden the field, taken it out of the tree or given it another item
        if (UITreeView* tree = _layout.FindRenameWaiting()) {
            _textFocus.FocusRename(*tree);
        }
        if (_transition.IsTransitioning(now) || _layout.IsTransitioning(now)) {
            // The next frame in which game time moves, until the runs are seen to their end: the frame after one lays a leaving element or screen out of the picture
            CoreManager::GetFrameDemand().WakeAtGameTime(now);
        }

        // The scene's own transform is in effect here; the canvas sets its own and gives the scene's back
        const ViewTransform sceneTransform = renderer->GetViewTransform();
        renderer->SetViewTransform(_layout.GetResolved().transform);
        {
            const ScopedOpacity opacity(*renderer, _opacity);  // the tooltip plate stays outside
            Optional<ScopedTransitionDraw> transitionDraw;
            if (_transition.IsTransitioning(now)) {
                transitionDraw.emplace(*renderer, UITransition::Evaluate(spec, _transition.Progress(now)), CentreOf(_layout.GetResolved().bounds));
            }
            if (NeedsDrawListRebuild()) {
                _drawList.Rebuild(*_layout.root);
                // Here and not at a dispatch: a control also acts with no pointer of this canvas (`ui_click` of a tree, a rename committed by Enter)
                for (const UIDrawList::Entry& entry : _drawList.Entries()) {
                    entry.element->canvasNode = GetNode().GetNodeId();
                }
                _drawListRoot = _layout.root.Get();
                _drawListLayoutRuns = _layout.GetLayoutRuns();
                _drawListListRevision = _layout.GetListRevision();
                ++_drawListBuilds;
            }
            EndLostHolds();
            DropHiddenPress();
            _drawList.Draw(*renderer, now, CoreManager::GetUIThemes());
        }
        RefreshTooltip();
        DrawTooltip(*renderer);
        renderer->SetViewTransform(sceneTransform);
    }

    bool UICanvasComponent::TakesInput() const {
        return IsEnabled() && (IsShown() || IsLeavingWithInput()) && _inputEnabled && IsSceneActive() && GetNode().IsVisibleInTree();
    }

    UIElement* UICanvasComponent::HitTestOutput(float outputX, float outputY) const {
        if (!_layout.HasLayout()) {
            return nullptr;
        }
        const auto [x, y] = _layout.OutputToCanvas(outputX, outputY);
        return _layout.HitTest(x, y);
    }

    void UICanvasComponent::SetHovered(UIElement* element) {
        if (element == _hovered.Get() && (!element || element->hovered)) {
            return;  // an element a list gave another item lost its flag and takes it again
        }
        const IntrusivePtr<UIElement> left = _hovered;
        if (left) {
            left->hovered = false;
        }
        _hovered = element ? IntrusivePtr<UIElement>(element) : IntrusivePtr<UIElement>{};
        if (element) {
            element->hovered = true;
        }
        if (left && left.Get() != element) {
            left->OnPointerOut();
        }
    }

    void UICanvasComponent::ClearPointerState() {
        if (_popup) {
            CloseAllPopups();  // a canvas that cannot take input keeps no open list; one that has seen none (SyncPopups) has nothing to close, so no walk of the tree
        }
        SetHovered(nullptr);
        _tooltip.Reset();
        _pointerOver.Reset();
        LetPressGo();
        _holds.EndAll();
        _scroll.Cancel();
        _layout.StopScrolls();
    }

    void UICanvasComponent::PressHold(UIElement& element, const SDL_MouseButtonEvent& event) {
        if (_pointerOver.Get() == &element) {
            _tooltip.Reset();  // the mouse rested here before it pressed: no plate over a control in use
            _pointerOver.Reset();
        }
        const bool takes = !IsInputLockedByTransition() && !element.inputLocked && !element.IsDisabled() && !_holds.IsHeld(element);
        if (_holds.Add(event.which, takes ? &element : nullptr, CoreManager::GetInputMap().GetPointerReleaseCount())) {
            // Last, as OnPress(): what the component feeds may run a handler that does anything
            const IntrusivePtr<UIElement> keep(&element);
            if (takes) {
                _reachedByPress = &element;
            }
            const auto [x, y] = _layout.OutputToCanvas(event.x, event.y);
            keep->OnHold(event.which, x, y);
        }
    }

    void UICanvasComponent::MoveHold(const SDL_MouseMotionEvent& event) {
        const IntrusivePtr<UIElement> element = _holds.Find(event.which);
        if (!element) {
            return;
        }
        if (IsInputLockedByTransition() || element->inputLocked || element->IsDisabled()) {
            _holds.End(event.which);
            return;
        }
        const auto [x, y] = _layout.OutputToCanvas(event.x, event.y);
        element->OnHold(event.which, x, y);
    }

    void UICanvasComponent::EndStaleHolds() {
        _holds.EndStale(CoreManager::GetInputMap().GetPointerReleaseCount());
    }

    void UICanvasComponent::EndLostHolds() {
        if (_holds.Empty()) {
            return;
        }
        EndStaleHolds();
        _holds.EndIf([this](const UIElement& element) {
            const Vector<UIDrawList::Entry>& drawn = _drawList.Entries();
            const bool listed = eastl::any_of(drawn.begin(), drawn.end(), [&element](const UIDrawList::Entry& entry) { return entry.element.Get() == &element; });
            // A closed popup keeps its children in the list, with no rect
            return !listed || element.rect.IsEmpty() || element.inputLocked || element.IsDisabled();
        });
    }

    void UICanvasComponent::ForgetPointerForScroll(const UIScrollView& view) {
        SetHovered(nullptr);
        _tooltip.Reset();
        _pointerOver.Reset();
        if (_popup && !_popup->HasInSubtree(view)) {
            CloseAllPopups();
        }
    }

    void UICanvasComponent::YieldPressToScroll(const UIScrollView& view) {
        LetPressGo();
        ForgetPointerForScroll(view);
    }

    bool UICanvasComponent::DropCovered() {
        if (!_layout.HasWindowLayers() || _layout.GetLayoutRuns() == _coveredLayoutRuns) {
            return false;
        }
        _coveredLayoutRuns = _layout.GetLayoutRuns();
        const auto covered = [this](const IntrusivePtr<UIElement>& element) { return element && _layout.IsCovered(*element); };
        _holds.EndIf([this](const UIElement& element) { return _layout.IsCovered(element); });
        if (covered(_pressed)) {
            LetPressGo();
        }
        if (covered(_hovered)) {
            SetHovered(nullptr);
        }
        if (covered(_pointerOver)) {
            _tooltip.Reset();
            _pointerOver.Reset();
        }
        if (_scroll.HoldsViewThat([this](const UIElement& view) { return _layout.IsCovered(view); })) {
            _scroll.Cancel();
        }
        bool closed = false;
        const auto close = [this, &closed](UIElement& popup) {
            if (popup.IsPopupOpen() && _layout.IsCovered(popup)) {
                popup.ClosePopup();
                closed = true;
            }
        };
        _layout.ForEachOpenPopup(close);
        if (_popup) {
            close(*_popup);  // the walk passes over a hidden one, and a window with no transition is hidden at once
        }
        if (closed) {
            if (_popup && !_popup->IsPopupOpen()) {
                _popup.Reset();
            }
            _layout.Invalidate();
        }
        return closed;
    }

    void UICanvasComponent::LetPressGo() {
        if (_pressed) {
            _pressed->pressed = false;
            _pressed.Reset();
        }
    }

    void UICanvasComponent::DropHiddenPress() {
        if (!_pressed) {
            return;
        }
        const Vector<UIDrawList::Entry>& drawn = _drawList.Entries();
        const bool listed = eastl::any_of(drawn.begin(), drawn.end(), [this](const UIDrawList::Entry& entry) { return entry.element == _pressed; });
        if (!listed || _pressed->rect.IsEmpty()) {
            LetPressGo();
        }
    }

    void UICanvasComponent::DropStalePress() {
        if (_pressed && (_pressed->recycleStamp != _pressedStamp || _pressReleaseCount != CoreManager::GetInputMap().GetPointerReleaseCount())) {
            LetPressGo();
        }
    }

    IntrusivePtr<UIElement> UICanvasComponent::TakeClick(const SDL_MouseButtonEvent& event) {
        if (event.button != SDL_BUTTON_LEFT || !_pressed) {
            return {};
        }
        IntrusivePtr<UIElement> element = _pressed;
        _pressed.Reset();
        element->pressed = false;
        // Letting go anywhere else cancels the click, and so does a transition that locked the element since the press
        const bool locked = element->inputLocked || IsInputLockedByTransition();
        return !locked && HitTestOutput(event.x, event.y) == element.Get() ? element : IntrusivePtr<UIElement>{};
    }

    bool UICanvasComponent::ClickTreeRow(UIElement& clicked, const SDL_MouseButtonEvent& event) {
        UIElement* parent = FindShownParent(*_layout.root, clicked);
        UITreeView* tree = parent ? parent->AsTreeView() : nullptr;
        if (!tree) {
            return false;
        }
        const IntrusivePtr<UIElement> keep(tree);  // the handlers of the click may destroy the screen
        tree->ClickRow(clicked, _layout.OutputToCanvas(event.x, event.y).first, SDL_GetModState(), event.clicks, {});
        return true;
    }

    bool UICanvasComponent::OnMouseButtonDown(const SDL_MouseButtonEvent& event) {
        BE_PROFILE_SCOPE("UICanvas::OnMouseButtonDown");
        // A button that goes down again had a release that never arrived: what this pointer's last press left is forgotten
        if (event.button == SDL_BUTTON_LEFT) {
            _reachedByPress = nullptr;
            _holds.Remove(event.which);
            if (event.which == _pressPointer) {
                LetPressGo();
            }
        }
        _input.ReleaseButton(event.which, event.button);
        if (!TakesInput()) {
            ClearPointerState();
            return false;
        }
        DropStalePress();
        UIElement* hit = HitTestOutput(event.x, event.y);
        if (event.button == SDL_BUTTON_LEFT) {
            EndStaleHolds();
            // Ahead of the scroll and the press, which are one per canvas. A press outside an open list only closes it, a control or not
            if (hit && hit->HoldsPointer() && (!_layout.HasOpenPopup() || IsInOpenPopup(hit))) {
                _scroll.Release(event.which);
                PressHold(*hit, event);
                return true;
            }
        }
        const bool consumed = _modal || hit != nullptr;
        if (IsAnotherPointer(event.which)) {
            if (consumed) {
                _input.TakeButton(event.which, event.button);
            }
            return consumed;
        }
        _hoverPointer = event.which;
        if (event.button == SDL_BUTTON_LEFT) {
            _scroll.Release(event.which);  // a release that never arrived
        }
        if (event.button == SDL_BUTTON_LEFT && !IsInOpenPopup(hit) && _layout.HasOpenPopup()) {
            // A press outside the open list only closes it: it is no click on what is below, and its release is ours too
            CloseAllPopups();
            _input.TakeButton(event.which, event.button);
            UpdateTooltip(hit, IsTouch(event));
            return true;
        }
        if (consumed) {
            _input.TakeButton(event.which, event.button);
        }
        // An element that is showing or hiding without input shields what is below it and gets nothing
        const bool locked = IsInputLockedByTransition() || (hit && hit->inputLocked);
        // A press that stopped a list in flight or took the thumb of a bar is only that: nothing under the finger was aimed at
        const bool takenByScroll = !locked && hit && event.button == SDL_BUTTON_LEFT && _scroll.Press(_layout, *hit, event.which, {event.x, event.y});
        IntrusivePtr<UIElement> toPress;
        if (!locked && !takenByScroll && hit && hit->IsInteractive() && event.button == SDL_BUTTON_LEFT) {
            _pressed = IntrusivePtr<UIElement>(hit);
            _pressedStamp = hit->recycleStamp;
            _pressPointer = event.which;
            _pressReleaseCount = CoreManager::GetInputMap().GetPointerReleaseCount();
            hit->pressed = true;
            _reachedByPress = hit;
            toPress = _pressed;
        }
        UpdateTooltip(locked || takenByScroll ? nullptr : hit, IsTouch(event));
        if (toPress) {
            // Last, like OnClick: the handler may do anything, and this canvas is done with the event by then. The copy keeps the element alive through it
            const auto [x, y] = _layout.OutputToCanvas(event.x, event.y);
            _textFocus.OnPress(*toPress, x);
            toPress->OnPress(x, y);
        }
        return consumed;
    }

    bool UICanvasComponent::ConsumeButtonUp(const SDL_MouseButtonEvent& event) {
        // A press that this canvas took is followed to its release wherever the pointer is
        return _input.ReleaseButton(event.which, event.button) || _modal || HitTestOutput(event.x, event.y) != nullptr;
    }

    bool UICanvasComponent::OnMouseButtonUp(const SDL_MouseButtonEvent& event) {
        BE_PROFILE_SCOPE("UICanvas::OnMouseButtonUp");
        if (!TakesInput()) {
            _input.ForgetButtons();
            if (event.button == SDL_BUTTON_LEFT) {
                _holds.Remove(event.which);
            }
            ClearPointerState();
            return false;
        }
        DropStalePress();
        if (event.button == SDL_BUTTON_LEFT && _holds.Remove(event.which)) {
            return true;
        }
        if (IsAnotherPointer(event.which)) {
            return ConsumeButtonUp(event);
        }
        if (event.button == SDL_BUTTON_LEFT) {
            _scroll.Release(event.which);
        }
        _hoverPointer = event.which;
        // The click runs last: its handlers may do anything, and this canvas is done with the event by then
        IntrusivePtr<UIElement> clicked = TakeClick(event);
        const bool consumed = ConsumeButtonUp(event);
        UIElement* under = HitTestOutput(event.x, event.y);
        UpdateTooltip(IsInputLockedByTransition() || (under && under->inputLocked) ? nullptr : under, IsTouch(event));
        if (clicked && _tooltip.IsLongPress()) {
            clicked.Reset();  // a finger held long enough showed the tooltip: the release is no click
        }
        if (clicked) {
            _textFocus.OnClick(*clicked, _layout.OutputToCanvas(event.x, event.y).first);
            UIElement* choice = nullptr;
            if (UIElement* popup = FindPopupOf(*clicked, choice)) {
                const IntrusivePtr<UIElement> keep(popup);
                popup->OnPopupChoice(*choice);
            } else if (!ClickTreeRow(*clicked, event)) {
                clicked->OnClick();
            }
            SyncPopups();  // the click may have opened or closed a list
        }
        return consumed;
    }

    bool UICanvasComponent::OnMouseMotion(const SDL_MouseMotionEvent& event) {
        BE_PROFILE_SCOPE("UICanvas::OnMouseMotion");
        if (!TakesInput()) {
            ClearPointerState();
            return false;
        }
        DropStalePress();
        EndStaleHolds();
        if (_holds.Owns(event.which)) {
            if ((event.state & SDL_BUTTON_LMASK) != 0) {
                MoveHold(event);  // last: what the component feeds may run a handler that does anything
                return true;
            }
            _holds.Remove(event.which);  // a release that never arrived
        }
        if ((event.state & SDL_BUTTON_LMASK) == 0) {
            // A release that never arrived: what the press took would otherwise consume the pointer's motions, and until then every other pointer is ignored
            _input.ReleaseButton(event.which, SDL_BUTTON_LEFT);
            _scroll.Release(event.which);
            if (event.which == _pressPointer) {
                LetPressGo();
            }
        }
        if (IsAnotherPointer(event.which)) {
            // Its drag of the game passes over the elements
            return _modal || _input.HoldsAnyButton(event.which) || (event.state == 0 && HitTestOutput(event.x, event.y) != nullptr);
        }
        if ((event.state & SDL_BUTTON_LMASK) != 0) {
            const UIScrollMove move = _scroll.Move(_layout, event.which, {event.x, event.y}, _pressed.Get());
            if (move == UIScrollMove::Started) {
                YieldPressToScroll(*_scroll.GetDragged());
            }
            if (move != UIScrollMove::None) {
                return true;
            }
        }
        UIElement* hit = HitTestOutput(event.x, event.y);
        if (hit && event.state == 0 && IsTouch(event) && hit->HoldsPointer()) {
            return true;  // a finger arrives only to press, and a held control leaves the hover to the pointer that has it
        }
        _hoverPointer = event.which;
        // A button is held and this canvas did not take its press: a drag of the game, which passing over the UI does not interrupt or light up
        const bool gameDrag = event.state != 0 && !_input.HoldsAnyButton(event.which);
        const bool locked = IsInputLockedByTransition() || (hit && hit->inputLocked);  // consumed below like any hit, but it gets no hover and no tooltip
        SetHovered(gameDrag || locked ? nullptr : hit);
        if (const IntrusivePtr<UIElement> over = _hovered) {
            const auto [x, y] = _layout.OutputToCanvas(event.x, event.y);
            over->OnPointerOver(x, y);
        }
        UpdateTooltip(gameDrag || locked ? nullptr : hit, IsTouch(event));
        DropStalePress();  // the drag above may have scrolled a list
        // An empty rect: the layout hid the element after the last draw looked at the press
        if (_pressed && !_pressed->rect.IsEmpty() && !_pressed->inputLocked && !IsInputLockedByTransition() && (event.state & SDL_BUTTON_LMASK) != 0) {
            // The press that began on this element is held: the element follows the pointer wherever it goes. The copy keeps it alive through the handler
            const IntrusivePtr<UIElement> pressed = _pressed;
            const auto [x, y] = _layout.OutputToCanvas(event.x, event.y);
            _textFocus.OnDrag(*pressed, x);
            pressed->OnDrag(x, y);
        }
        if (_modal || _input.HoldsAnyButton(event.which)) {
            return true;
        }
        if (gameDrag) {
            return false;
        }
        return hit != nullptr;  // hovering over an element
    }

    void UICanvasComponent::OnPointerLeave(uint32_t which) {
        // A finger lifted past the gates, or a pointer whose capture was lost went elsewhere: no release may come
        _holds.End(which);
        if (IsTouchPointer(which)) {
            // A lifted finger gets its up first, so a press or a scroll it still has lost its release
            _input.ReleaseButton(which, SDL_BUTTON_LEFT);
            if (which == _pressPointer) {
                LetPressGo();
            }
            _scroll.Release(which);
        }
        if (which != _hoverPointer) {
            return;  // the lifted finger of a control is not the pointer on an ordinary element
        }
        // What a motion over nothing does, but a held press stays: its element keeps following the pointer until the release
        SetHovered(nullptr);
        _tooltip.Reset();
        _pointerOver.Reset();
    }

    bool UICanvasComponent::OnMouseWheel(const SDL_MouseWheelEvent& event) {
        if (!TakesInput()) {
            return false;
        }
        UIElement* hit = HitTestOutput(event.mouse_x, event.mouse_y);
        if (hit && !hit->inputLocked && !IsInputLockedByTransition()) {
            // What is under the pointer is innermost: it is asked before the views around it
            const IntrusivePtr<UIElement> target(hit);
            const auto [x, y] = _layout.OutputToCanvas(event.mouse_x, event.mouse_y);
            if (!target->OnWheel(x, y, event.x, event.y)) {
                if (const UIScrollView* moved = _scroll.Wheel(_layout, *target, event.x, event.y)) {
                    ForgetPointerForScroll(*moved);
                }
            }
        }
        return _modal || hit != nullptr;
    }

    bool UICanvasComponent::OnBack() {
        if (!TakesInput()) {
            return false;
        }
        UIWindows& windows = CoreManager::GetUIWindows();
        const PoolString window = _layout.FindTopWindow(windows);
        if (window.Empty()) {
            return false;
        }
        if (!IsInputLockedByTransition()) {
            windows.Close(window);  // last: a handler of the close may switch the scene and destroy this canvas
        }
        return true;
    }

    bool UICanvasComponent::BlocksBack() const {
        return _modal && TakesInput();
    }

    bool UICanvasComponent::SetVisibleByName(Scene& scene, PoolString nodeName, bool visible) {
        return SetVisibleIn(scene.GetRootNode(), nodeName, visible);
    }

    bool UICanvasComponent::SetElementVisible(PoolString elementName, bool visible) {
        UIElement* element = _layout.root->FindByName(elementName);
        if (!element) {
            return false;
        }
        element->style.visible = visible;
        Invalidate();
        return true;
    }

    bool UICanvasComponent::SetElementVisibleByName(Scene& scene, PoolString elementName, bool visible) {
        return SetElementVisibleIn(scene.GetRootNode(), elementName, visible);
    }

    bool UICanvasComponent::SetElementState(PoolString elementName, PoolString state, bool on) {
        UIElement* element = _layout.root->FindByName(elementName);
        if (!element) {
            return false;
        }
        element->SetState(state, on);
        return true;
    }

    bool UICanvasComponent::SetElementStateByName(Scene& scene, PoolString elementName, PoolString state, bool on) {
        return SetElementStateIn(scene.GetRootNode(), elementName, state, on);
    }

}  // namespace BECore
