#pragma once

#include <BECore/Input/UIInput.h>
#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIAmbient.h>
#include <BECore/UI/UICanvasHolds.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UICanvasSeam.h>
#include <BECore/UI/UICanvasTextFocus.h>
#include <BECore/UI/UIDocument.h>
#include <BECore/UI/UIDrawList.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIScrollGesture.h>
#include <BECore/UI/UITooltip.h>
#include <BECore/UI/UITransition.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/PassKey.h>
#include <cstdint>

namespace BECore {

    class IRenderer;
    class Scene;
    class UIDocumentHotReload;

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

    /// Where a canvas shows: everywhere, or on a touch device alone (`UIEnvironment::IsTouchDevice`) and while the scenes are edited
    CORE_ENUM(CanvasShowOn, uint8_t, Always, Touch)

    /**
     * @brief A canvas of in-game UI on a scene node: the unit that owns a coordinate space, a scale and an input order. A scene may have many.
     *
     * The reflected fields choose the space and the scaler (UICanvasScaler); the element tree, the variants and the cached layout are a UICanvasLayout, which
     * the component feeds with the context of each frame (output size, window metrics, the scene's view size, the node's box for a World canvas).
     * `OnDraw()` runs in the scene's draw order (node layer, then scene order), sets the canvas's own view transform for its elements and restores the scene's afterwards.
     * It draws from a flat list of the visible elements (`UIDrawList`), made again when the layout ran since: **after an edit of the tree or of the `components` of an element, call
     * `Invalidate()`** (an edit with no call leaves the old list, which draws a removed element once more but never a dangling one). `OnDraw()` itself adds or removes no nodes or components.
     * A theme switch and `UIElement::ResetTheme()` need no call: the draw reads the theme version once and resolves an element whose stamp is behind it.
     *
     * **Input** (the rules: `UI/CLAUDE.md`, "Canvases"). The canvas registers as a UIInput handler, with the draw rank of its node as the order, uses the layout of its
     * last draw, and follows a press that it consumed to the release. Its press of an element is one pointer's at a time. The press of an element that `IsInteractive()` and the motion while it is
     * held reach the element through `UIElement::OnPress` / `OnDrag` (a slider acts on them); the click on the release is still `OnClick`. An element that `HoldsPointer()` takes its pointer apart
     * from all of that (UICanvasHolds).
     *
     * **Scrolling.** The press, the motion and the wheel go through a UIScrollGesture to the scroll views under the pointer: a press that becomes a drag of a view is taken from its element (no
     * click). The hit element is asked about a wheel turn before the views (`UIElement::OnWheel`). The draw moves the views by the game time of the frame and asks the loop for the next one while one
     * moves.
     *
     * **Popups** (`UIElement::HasPopupChildren`, a dropdown's list). The children of an open popup are drawn after the whole tree and hit-tested before it. A click that ends inside an
     * open popup goes to `UIElement::OnPopupChoice` of the popup instead of the child's `OnClick`. The canvas invalidates its layout when the set of open popups changed (the layout
     * cache does not see element edits), at the latest on the next draw.
     *
     * **Tooltips.** The rules are `UITooltip::Tracker`, the time is `CoreManager::GetTime()`. The plate is drawn last, over the popups, by a text element the canvas owns: it is no element of
     * the tree, so it takes no input, is never hit, and the layout, `ui_tree` and the validator do not see it.
     *
     * **Windows.** What a `UIWindowLayer` covers with its dim loses its press, hover, popup, text focus and scroll gesture at the next draw (`DropCovered`).
     *
     * **Text.** A click on a field (`UITextFieldComponent`) gives it the keyboard through UICanvasTextFocus.
     *
     * **Regions.** The game publishes named rectangles with SetRegion() and an element places itself in one with `region="name"` (UIRectSpec::region).
     */
    class UICanvasComponent : public IComponent, public IUIInputHandler {
        BE_CLASS(UICanvasComponent, ICON = layout - dashboard, CATEGORY = ui)
    public:
        UICanvasComponent() = default;
        ~UICanvasComponent() override;

        BE_REFLECT_FIELD CanvasSpace _space = CanvasSpace::Screen;
        BE_REFLECT_FIELD CanvasScaleMode _scaleMode = CanvasScaleMode::ScaleWithScreen;
        BE_REFLECT_FIELD float _referenceWidth = 1280.0f;
        BE_REFLECT_FIELD float _referenceHeight = 720.0f;
        BE_REFLECT_FIELD float _match = 0.5f;
        BE_REFLECT_FIELD float _minScale = 0.25f;
        BE_REFLECT_FIELD float _maxScale = 8.0f;
        BE_REFLECT_FIELD bool _useSafeArea = false;
        BE_REFLECT_FIELD bool _extendToOutput = false;  ///< SceneView only: bounds are the whole output in scene units, so the canvas also reaches the bars around the view (UICanvasScaler)
        BE_REFLECT_FIELD bool _modal = false;           ///< while shown, no mouse event and no Back gets past this canvas
        BE_REFLECT_FIELD bool _visible = true;          ///< drawn and, with `inputEnabled`, takes input
        BE_REFLECT_FIELD CanvasShowOn _showOn = CanvasShowOn::Always;  ///< `Touch`: on any other device the canvas is as one that is not `visible`
        BE_REFLECT_FIELD bool _inputEnabled = true;
        BE_REFLECT_FIELD float _opacity = 1.0f;  ///< paint only: the tree and the popups are drawn at this alpha factor, 0..1; the tooltip plate is not faded

        /// Show / hide of the whole canvas, the data of a `UITransitionSpec` (`UITransitionComponent` has the same on an element); a duration of 0 or less: no animation, the change shows in the same
        /// frame. A change of `_visible` starts it; the canvas is drawn until a hide ends. A hidden canvas takes no input at once (a modal releases the screen when it starts to leave), unless
        /// `_transitionInput`: then it takes input as a shown one until the hide ends, and a canvas that is showing takes none (it consumes events, delivers nothing) unless `_transitionInput`
        BE_REFLECT_FIELD float _transitionDuration = 0.0f;       ///< seconds of a show
        BE_REFLECT_FIELD float _transitionHideDuration = -1.0f;  ///< seconds of a hide; negative: `_transitionDuration`
        BE_REFLECT_FIELD EaseType _transitionEase = EaseType::QuadOut;
        BE_REFLECT_FIELD bool _transitionFade = true;
        BE_REFLECT_FIELD float _transitionScaleFrom = 1.0f;  ///< about the centre of the canvas bounds
        BE_REFLECT_FIELD float _transitionSlideX = 0.0f;
        BE_REFLECT_FIELD float _transitionSlideY = 0.0f;
        BE_REFLECT_FIELD bool _transitionInput = false;

        /// A screen in a file of its own, a UIDocument such as `assets/ui/hud.ui.xml`. Its elements and variants come first, the inline ones below come after them
        /// (drawn on top, and a later variant wins). The elements of a file belong to the file: they are not saved back with the scene
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(UiDocument)) PoolString _source;

        /// The elements and variants written inline in the scene file (`<elements><element type="UIPanel" .../></elements>`, `<variants>`). Initialize() hands them to
        /// the layout; they stay here as the part of the screen that is saved back. Elements added in code are not in this list. A change of which elements
        /// this list holds reaches the layout through OnPropertyWritten("elements"); the variants are handed over once
        BE_REFLECT_FIELD Vector<IntrusivePtr<UIElement>> _elements;
        BE_REFLECT_FIELD Vector<UIVariant> _variants;

        void DropNestedDefaults(pugi::xml_node fields) const override;
        void Initialize() override;
        void OnAttached() override;
        void CollectAssets(Vector<PoolString>& assets) const override;
        void SaveRunState(ISerializer& serializer, RunStateNotes& notes) override;
        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        void OnDraw() override;

        bool OnMouseButtonDown(const SDL_MouseButtonEvent& event) override;
        bool OnMouseButtonUp(const SDL_MouseButtonEvent& event) override;
        bool OnMouseMotion(const SDL_MouseMotionEvent& event) override;
        bool OnMouseWheel(const SDL_MouseWheelEvent& event) override;
        /// Closes the topmost window that this canvas shows, while it takes input; during its show transition the Back is consumed and closes nothing
        bool OnBack() override;
        [[nodiscard]] bool BlocksBack() const override;
        /// Also ends the hold of @p which, and the press and scroll of a finger: a pointer that left is one the canvas cannot follow
        void OnPointerLeave(uint32_t which) override;

        /// The layout: the tree (`root`), the variants and the result of the last draw. After editing the tree or the variants call Invalidate()
        BE_CPP_ONLY("overloaded: BE_FUNCTION cannot name it") [[nodiscard]] UICanvasLayout& GetLayout() {
            return _layout;
        }
        BE_CPP_ONLY("overloaded: BE_FUNCTION cannot name it") [[nodiscard]] const UICanvasLayout& GetLayout() const {
            return _layout;
        }
        BE_CPP_ONLY("a call carries no UIElement") [[nodiscard]] UIElement& GetRoot() {
            return *_layout.root;
        }
        BE_CPP_ONLY("engine: code that edits the element tree") void Invalidate() {
            ++_editCount;
            _layout.Invalidate();
        }

        /// How many times `Invalidate()` told of an edit: what a gesture over the tree as it was ends with (a tree view's rename)
        BE_CPP_ONLY("engine: a tree view ends its rename by it") [[nodiscard]] uint32_t GetEditCount() const {
            return _editCount;
        }

        /**
         * @brief Publishes a named rectangle in canvas units for the elements whose `region` is @p name (for a SceneView canvas: scene units).
         *
         * An element in an anchor layout that names the region is laid out inside the rect instead of inside its parent. The rect replaces one of the same name;
         * the same rect again changes nothing. The next draw (or UpdateLayout) lays the canvas out again after a change, with no Invalidate(): the layout
         * compares the set. Regions are not reflected fields and are not saved with the scene, so the game publishes them again at every change of its own layout.
         */
        BE_FUNCTION void SetRegion(PoolString name, const Rect& rect) {
            _layout.regions.Set(name, rect);
        }

        /// Withdraws a region; the elements that name it fall back to their parent. @return whether it was published
        BE_FUNCTION bool RemoveRegion(PoolString name) {
            return _layout.regions.Remove(name);
        }

        /// Withdraws every region
        BE_FUNCTION void ClearRegions() {
            _layout.regions.Clear();
        }

        /// The regions published so far (the validator and `ui_tree` list them)
        BE_CPP_ONLY("a call carries no UIRegionSet") [[nodiscard]] const UIRegionSet& GetRegions() const {
            return _layout.regions;
        }

        /// Lays the canvas out for an output of this size now, as the next draw would. Draw() does it itself; this is for a caller that needs the rects before one
        BE_CPP_ONLY("engine: the draw and the tutorial overlay") void UpdateLayout(float outputWidth, float outputHeight);

        /**
         * @brief Lays the canvas out for @p context, calls @p visit while it stands so, and gives the live layout back (`UICanvasLayout::Probe`): for a check that must not depend on the window.
         *
         * It is no draw: the window view and its version stay, and a canvas that never had a layout has none again. @p visit reads the layout (GetLayout(), ValidateLayout(), ValidateLayoutStates())
         * and edits nothing.
         */
        BE_CPP_ONLY("a call carries no UILayoutContext") void ProbeLayout(const UILayoutContext& context, FunctionRef<void()> visit);

        /// The findings of UILayoutValidator for the layout the canvas has, with the options of the program (`UISettings::minTouchSize`, the density of
        /// the layout's context); none before the first layout
        BE_CPP_ONLY("tools and tests: the layout validator") [[nodiscard]] Vector<UILayoutIssue> ValidateLayout() const;

        /// The settings and the density the live layout is checked with
        BE_CPP_ONLY("engine: content_validate takes them") [[nodiscard]] UILayoutValidatorOptions MakeValidatorOptions() const;

        /// ValidateLayout() with what the named states add (`UICanvasLayout::ValidateStates`): it lays the canvas out again, which may bind the items of a list anew
        BE_CPP_ONLY("engine: content_validate and the UI control methods") [[nodiscard]] Vector<UILayoutIssue> ValidateLayoutStates();

        /// How many times the draw list was made: a steady canvas makes it once, a tree edit with `Invalidate()` once more (tests read it)
        BE_CPP_ONLY("tools and tests: the count of draw list builds") [[nodiscard]] uint32_t GetDrawListBuilds() const {
            return _drawListBuilds;
        }

        /// The window metrics of the last layout and the counter that moves exactly when its `UILayoutContext` changes (the first layout counts): the `window` level of a game's
        /// `Context` (`UIAmbient::Fill`). A steady frame touches neither
        BE_CPP_ONLY("engine: UIAmbient::Fill takes it") [[nodiscard]] const UIWindowView& GetWindowView() const {
            return _windowView;
        }
        BE_CPP_ONLY("engine: UIAmbient::Fill takes it") [[nodiscard]] const uint64_t& GetWindowVersion() const {
            return _windowVersion;
        }

        /// Events that land on this canvas are consumed and none is delivered: it is showing with `_transitionInput` off
        BE_CPP_ONLY("engine: the UI control methods") [[nodiscard]] bool IsInputLockedByTransition() const;

        /// Whether the last left press given to this canvas reached @p element: pressed it or took its hold. Not so for a press that a lock, a scroll view in flight or an open list swallowed
        BE_CPP_ONLY("engine: the UI control methods") [[nodiscard]] bool LastPressReached(const UIElement& element) const {
            return _reachedByPress == &element;
        }

        /// The place in the input order that this canvas has registered with (Scene::GetInputOrder(), see UIInput::Register)
        BE_CPP_ONLY("engine: the input order of the canvases") [[nodiscard]] int GetInputOrder() const {
            return _input.GetOrder();
        }

        /// `visible`, and the device is one that `showOn` names, as of the last draw: a `Touch` canvas is not shown before its first
        BE_CPP_ONLY("engine: the UI control methods") [[nodiscard]] bool IsShown() const {
            return _visible && (_showOn == CanvasShowOn::Always || _deviceShows);
        }

        /// True while the canvas is enabled and shown (IsShown()), has input on, its node is visible (SceneNode::IsVisibleInTree()) and its scene is the active one: the only time it consumes an
        /// event. A canvas that is hiding takes none, unless `_transitionInput`
        BE_CPP_ONLY("engine: the UI control methods") [[nodiscard]] bool TakesInput() const;

        /// The text field of this canvas that is typed into, null for none
        BE_CPP_ONLY("a call carries no UIElement") [[nodiscard]] UIElement* GetTextFocus() const {
            return _textFocus.GetFocused();
        }

        /// True between a press that this canvas took, of any pointer, and its release: the canvas keeps consuming that pointer's motion in between. The press of a held control is not counted
        BE_CPP_ONLY("tools and tests: whether a press is held") [[nodiscard]] bool HoldsPress() const {
            return _input.HoldsAnyButton();
        }

        /// The screen of `_source` the canvas was built from, null before Initialize() and after a load that failed
        BE_CPP_ONLY("a call carries no UIDocument") [[nodiscard]] const UIDocument* GetDocument() const {
            return _document.Get();
        }

        /**
         * @brief Takes the elements and variants of @p document in place of those of the screen file (`UI/CLAUDE.md`, "A changed screen file")
         *
         * @return false, with the elements left as they are, before Initialize() and when the content is the one the canvas was built from
         */
        bool ReplaceDocument(IntrusivePtr<UIDocument> document, PassKey<UIDocumentHotReload>);

        /// Shows or hides every canvas on a node with this name in @p scene; false when there is none
        static bool SetVisibleByName(Scene& scene, PoolString nodeName, bool visible);

        /// Shows or hides the first element of this canvas with this name (its authored `style.visible`; a variant that sets `visible` still wins); false when there is none
        BE_CPP_ONLY("engine: bindings and the tutorial; a script uses self:element") bool SetElementVisible(PoolString elementName, bool visible);

        /// The same in every canvas of @p scene; true when at least one element was found
        static bool SetElementVisibleByName(Scene& scene, PoolString elementName, bool visible);

        /// Turns the named state @p state of the first element of this canvas with this name on or off (`UIElement::SetState`); false when there is none
        BE_CPP_ONLY("engine: C++ that names an element; a script uses self:element") bool SetElementState(PoolString elementName, PoolString state, bool on);

        /// The same in every canvas of @p scene; true when at least one element was found
        static bool SetElementStateByName(Scene& scene, PoolString elementName, PoolString state, bool on);

    protected:
        /// A canvas that goes to sleep forgets its hover, press, popups, tooltip and the buttons it took
        void OnEnabledChanged() override;

    private:
        void SyncParams();
        /// A hidden node gets no OnDraw() and a resting finger sends no event, so only the update can end what a pointer holds on it
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        /// Takes the window metrics of @p context into the view and moves the counter when the layout is about to be made for another context than its last
        void NoteWindow(const UILayoutContext& context);
        void AdoptDocument();
        /// Puts the elements of `_document` into the root at @p position and its variants ahead of the others
        void InsertDocument(size_t position);
        /// Takes out of the layout what left `_elements` since it was handed over and puts in what is new, in its order; the rest of the root stays
        void AlignAuthoredElements();
        /// The list is of another layout run than the tree is now, or of another root, or was never made
        [[nodiscard]] bool NeedsDrawListRebuild() const;
        void DrawTooltip(IRenderer& renderer);

        [[nodiscard]] UITransitionSpec MakeTransitionSpec() const;
        /// The canvas is hidden but still drawn by its hide, and `_transitionInput` keeps its input
        [[nodiscard]] bool IsLeavingWithInput() const;

        /// The element under a point in output pixels, by the layout of the last draw
        [[nodiscard]] UIElement* HitTestOutput(float outputX, float outputY) const;
        // Pointer state of the interactive elements (UIElement::hovered, pressed, OnClick)
        void SetHovered(UIElement* element);
        void ClearPointerState();
        /// A left press on an element that `HoldsPointer()`
        void PressHold(UIElement& element, const SDL_MouseButtonEvent& event);
        /// A motion of a pointer of `_holds` with the left button down
        void MoveHold(const SDL_MouseMotionEvent& event);
        /// Ends the holds that InputMap dropped already and those of elements that show another item of a list
        void EndStaleHolds();
        /// At the draw, with the draw list of the tree as it is: ends the holds of elements that are no longer drawn or take no input
        void EndLostHolds();
        /// Tells the tooltip rule what the pointer is over (@p under, null for nothing) and whether it is a finger, from an event
        void UpdateTooltip(UIElement* under, bool touch);
        /// Feeds the rule again with the same pointer at the time now (every draw, so a delay runs out with no event)
        void RefreshTooltip();

        /// After a layout run with window layers: lets go of the press, hover, tooltip, scroll gesture and open popup of what is covered now or in a window that was closed (the text field gives
        /// itself up, `UICanvasTextFocus`). @return true when a popup was closed, so the canvas is to be laid out again
        [[nodiscard]] bool DropCovered();

        /// Lets the press go with no click
        void LetPressGo();
        /// At the draw, with the draw list of the tree as it is: lets go of the press whose element is no longer drawn
        void DropHiddenPress();
        /// Lets the press go when its element took another item of a list since (`UIElement::recycleStamp`), or InputMap released every pointer: neither a drag nor a click is for it
        void DropStalePress();
        /// Another pointer has the press of an element or a scroll view: what @p which does is consumed where it hits and does nothing
        [[nodiscard]] bool IsAnotherPointer(uint32_t which) const {
            return _scroll.Ignores(which) || (_pressed && which != _pressPointer);
        }

        /// The open popups changed since the last look (opened, closed, a second one opened): keeps the newest, closes the others, invalidates the layout. @return true on a change
        bool SyncPopups();
        void CloseAllPopups();
        /// The open popup whose children contain @p element (the element itself or something under it) and, in @p child, that child of the popup; null when there is none
        [[nodiscard]] UIElement* FindPopupOf(const UIElement& element, UIElement*& child) const;
        /// @p element is an open popup or lies inside one
        [[nodiscard]] bool IsInOpenPopup(const UIElement* element) const;
        /// Lets the pointer state go that a view that starts to move would leave wrong: hover, tooltip and a popup the view is not inside
        void ForgetPointerForScroll(const UIScrollView& view);
        /// The drag became the view's: the element that was pressed is let go with no click
        void YieldPressToScroll(const UIScrollView& view);
        /// Moves the scroll views by the frame time, or stops what the pointer left moving on a canvas that takes no input; asks for the next frame while one moves
        void AdvanceScrolls(double now);
        /// Ends the press of the left button: the element it began on when the release is on it too, else null
        [[nodiscard]] IntrusivePtr<UIElement> TakeClick(const SDL_MouseButtonEvent& event);
        /// Hands a click on a row of a tree view to the tree. @return false when @p clicked is no such row
        [[nodiscard]] bool ClickTreeRow(UIElement& clicked, const SDL_MouseButtonEvent& event);
        [[nodiscard]] bool ConsumeButtonUp(const SDL_MouseButtonEvent& event);

        UICanvasLayout _layout;
        UIDrawList _drawList;                      // what OnDraw draws; made again when `_layout` ran since (a layout run is the key of every edit that matters)
        const UIElement* _drawListRoot = nullptr;  // the root it was made for: the list holds it, so it stays alive and the address is not reused
        uint32_t _drawListLayoutRuns = 0;
        uint64_t _drawListListRevision = 0;  // of UICanvasLayout::GetListRevision(), when the list was made
        uint32_t _drawListBuilds = 0;
        uint32_t _coveredLayoutRuns = 0;  // the layout run DropCovered() last looked at
        uint32_t _editCount = 0;
        UIWindowView _windowView;     // the metrics of the context the layout was last made for; runtime, not saved
        uint64_t _windowVersion = 0;  // bumped with _windowView
        UICanvasInput _input;
        UICanvasTextFocus _textFocus{*this};
        UIScrollGesture _scroll;
        double _scrollTime = 0.0;                        // game time of the last AdvanceScrolls()
        IntrusivePtr<UIElement> _hovered;                // the element under the pointer; kept alive here so that a tree edit cannot leave a dangling flag
        IntrusivePtr<UIElement> _pressed;                // the interactive element the left button went down on and is not up yet
        uint32_t _pressedStamp = 0;                      // `recycleStamp` of `_pressed` at the press
        uint32_t _pressPointer = 0;                      // the pointer of `_pressed`, the only one that drives and ends the press
        uint32_t _pressReleaseCount = 0;                 // `InputMap::GetPointerReleaseCount()` at the press
        const UIElement* _reachedByPress = nullptr;      // LastPressReached(): compared by address only, it may be gone
        UICanvasHolds _holds;                            // the pointers of held elements
        uint32_t _hoverPointer = 0;                      // the pointer that `_hovered` and `_pointerOver` follow
        IntrusivePtr<UIElement> _popup;                  // the open popup the last SyncPopups() saw
        bool _extendWarned = false;                      // the ignored `extendToOutput` of a Screen or World canvas was reported
        bool _authoredAdopted = false;                   // Initialize() has handed `_elements` and `_variants` to the layout
        Vector<IntrusivePtr<UIElement>> _adopted;        // `_elements` as the layout got them last
        IntrusivePtr<UIDocument> _document;              // what `_source` was built from
        Vector<IntrusivePtr<UIElement>> _documentRoots;  // the children `_document` added to the root
        size_t _documentVariants = 0;                    // how many variants of `_document` lead the variants of the layout
        UITransitionRun _transition;                     // the show / hide of the canvas, synced with `_visible` at every draw; runtime, not saved
        bool _deviceShows = false;                       // of a `Touch` canvas, as of the last draw

        UITooltip::Tracker _tooltip;
        IntrusivePtr<UIElement> _pointerOver;   // what the last pointer event was over, for the tooltip (a hover the game's drag does not count)
        bool _pointerTouch = false;             // that event came from a finger
        uint32_t _pointerStamp = 0;             // `recycleStamp` of `_pointerOver` at that event
        IntrusivePtr<UIElement> _tooltipPlate;  // an element with a text component that draws the plate's text; made at the first tooltip, not in the tree
    };

}  // namespace BECore
