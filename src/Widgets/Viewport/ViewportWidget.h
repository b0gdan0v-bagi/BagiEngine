#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIPreview.h>
#include <BECore/UI/UIPreviewOverlay.h>
#include <BECore/Widgets/IWidget.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/RemoteEditor/RemoteViewportView.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportColliderGizmos.h>
#include <Widgets/Viewport/ViewportDocumentMode.h>
#include <Widgets/Viewport/ViewportFingers.h>
#include <Widgets/Viewport/ViewportGizmos.h>
#include <Widgets/Viewport/ViewportInput.h>
#include <Widgets/Viewport/ViewportToolbarState.h>
#include <Widgets/Viewport/ViewportTouchCamera.h>
#include <Widgets/Viewport/ViewportUIDebug.h>
#include <Widgets/Viewport/ViewportUIGizmos.h>
#include <Widgets/Viewport/ViewportUIShapes.h>
#include <Widgets/Viewport/ViewportZoneGizmos.h>
#include <cstdint>

struct ImDrawList;

namespace BECore {

    class ControlService;
    class IDeserializer;
    class IRenderer;
    class Scene;
    class SceneNode;

    namespace SDLEvents {
        struct SDLEventWrapper;
    }

    // The "Viewport" window: the active scene drawn into an offscreen texture and shown in a dockable ImGui window, with the editor's camera, gizmos and overlays over it.
    // The offscreen pass must come before anything draws into the back buffer (Vulkan opens its swapchain pass at the first such draw), so this widget must be listed
    // before every widget that draws there.
    // The pass: a waiting shot, then into the target the item board previews, the scenes under the simulated environment and the forced view, and a document's tool
    // over them; the capture that waits is asked for last.
    // The toolbar's choices are IViewportToolbar's, the pointer ViewportInput.h's, the drags those of ViewportGizmos, ViewportColliderGizmos and ViewportUIGizmos,
    // a finger's ViewportTouchCamera, an app document's mode ViewportDocumentMode, an attached program's picture RemoteViewportView.
    // Input routing, the keyboard, the cursor capture and remote mode: Viewport/CLAUDE.md.
    class ViewportWidget : public IWidget, public IEditorPanel {
        BE_CLASS(ViewportWidget)
    public:
        ViewportWidget() = default;
        /// Gives back what the viewport set globally (the simulated safe area) and releases the render target, so the widget can
        /// die in the middle of the run when the mode switches. A mouse button pressed in the viewport and not yet released at
        /// that moment is lost: no button-up reaches the scene.
        ~ViewportWidget() override;

        bool Initialize(IDeserializer& deserializer) override;

        /// `viewport_screenshot` is registered on @p service in place of the program's, for a test that owns a `ControlService`; before Initialize, and it outlives the widget
        void SetControlService(ControlService& service) {
            _control = &service;
        }

        void Update() override;
        void Draw() override;

        [[nodiscard]] bool IsOpen() const override {
            return _open;
        }
        void SetOpen(bool open) override {
            _open = open;
        }

    private:
        bool _open = true;  // the window's close button and its `view.*` command; a closed panel is skipped like a hidden dock tab
        /// The "Viewport" window: toolbar, image, overlays and input
        void DrawViewportWindow();

        /// What the rest of a frame takes from its scene pass
        struct ScenePass {
            Scene* activeScene = nullptr;  ///< The scene the pass drew, which the frame goes on with
            Rect safeArea;                 ///< The simulated one, in target pixels
        };

        /// The image of this frame as the layout placed it, before the editor camera, and what its hit area answered
        struct ImageItem {
            ImVec2 min;
            ImVec2 shown;
            ImVec2 size;  ///< The target's, in its pixels
            float zoom = 1.0f;
            bool hovered = false;
            bool active = false;
        };

        /// Who has the pointer and the keys in this frame
        struct InputRoute {
            bool oneOffModifier = false;  ///< Alt flips the click target for one click
            bool editing = false;
            bool editorTarget = false;
            bool touchPointer = false;  ///< The pointer is a finger the camera follows
            bool panTookPress = false;
            bool deleteAsked = false;
            ViewportTouchResult touch;
        };

        /// The scene pass into the render target under the simulated environment, with a shot that waits before it and the capture that waits asked for after it.
        /// @p w and @p h are the target's size, as @p size is
        [[nodiscard]] ScenePass RenderScenePass(IRenderer* renderer, IViewportToolbar& toolbar, const PreviewSettings& preview, uint32_t w, uint32_t h, const ImVec2& size, bool editingScenes);

        /// Steps the camera and reads the viewport's keys, for whoever the pointer goes to; answers a waiting frame-selected request or drops it
        [[nodiscard]] InputRoute RouteInput(Scene* activeScene, IViewportToolbar& toolbar, const ImageItem& image, ViewportInputMode inputMode, bool editingScenes, bool documentMode);

        /// The target's picture through @p frame and every overlay and outline over it
        void DrawImageOverlays(Scene* activeScene, const ViewportFrame& frame, const ImVec2& size, const PreviewSettings& preview, const Rect& safeArea, IViewportToolbar& toolbar, bool imageHovered);

        /// The document's tool, or the gizmos and the rubber band. True when a gizmo took this frame's press
        [[nodiscard]] bool StepGizmos(Scene* activeScene, IViewportToolbar& toolbar, const ViewportFrame& frame, const ImageItem& image, const InputRoute& route, bool documentMode);

        /// Ends whatever of the pointer and the keys is going on over the local scene: the editor's part (DropEditorInput), held presses are released and the
        /// game's leave to capture the cursor is taken back
        void DropLocalInput();

        /// Cancels a gizmo, collider or UI drag, a box selection, a camera move and a document tool's drag
        void DropEditorInput();

        /// Ends the editor's drags and lets go of the selection and the canvases of the overlays, while the nodes are alive
        void OnScenesWillRestore();

        /// The "Viewport" window in remote mode
        void DrawRemoteWindow(RemoteSession& session);

        /// Whether the keys of a focused "Viewport" window are the game's and not ImGui's navigation: a field of the game holds the text focus, or the scenes play and are not paused
        [[nodiscard]] static bool GameTakesKeys();

        /// `Begin` of the "Viewport" window in either mode; the focus arriving at it makes the scene the undo target, or the document whose the Viewport is. False when the Phone layout shows another
        /// page: there is no window then and no `End`. Otherwise @p drawn is what `Begin` answered
        [[nodiscard]] bool BeginViewportWindow(bool& drawn, bool gameTakesKeys);

        /// Inside the focused "Viewport" window: gives the keys to the game (GameTakesKeys)
        void YieldKeyboardToGame() const;

        // The grid preference of the editor (EditorLayoutWidget sends it on its first frame and on every change)
        void OnPreferencesChanged(const EditorPreferencesChangedEvent& event);

        // The grid over the image: a line every _gridStep target pixels from its corner, clipped to the panel and to the target
        void DrawGrid(const ViewportFrame& frame) const;

        /// Every SDL event as it came: the fingers' places for a pinch, which ImGui's one pointer cannot give; a lost window focus forgets them, as their ups may never come.
        /// A lost focus and Escape give the cursor back
        void OnSDLEvent(const SDLEvents::SDLEventWrapper& event);

        // The commands of the window and of the camera (reset, frame the selection)
        void OnCommand(const EditorCommandEvent& event);

        /// A warning frame around the image while the scenes are not edited (PlaySession), and the marks in its top-left corner, one under the other: "Paused" while
        /// the game is paused (CoreManager::GetPause()) and "Playing" while it runs on scenes that a Stop brings back (PlaySession::IsSaveBlocked); then how to
        /// capture the cursor the game asks for, or how to release it
        void DrawGameMarks(const ImVec2& imageMin, const ImVec2& imageMax, ViewportInputMode inputMode) const;

        // The overlays over the image, in target pixels through @p frame and clipped to the panel: the view bounds (bars tinted), the bounds of
        // every visible canvas, the regions (named outlines, under the touch targets; the name and the canvas-unit rect on hover), the touch targets
        // (red under UISettings::minTouchSize, the element name on hover, which wins over a region), the UI debug overlays (ViewportUIDebug: element rects, anchors and pivots, the design
        // rectangle, the findings; one tooltip per frame: a finding, a touch target, the element under the pointer, an outline of ViewportUIShapes, a region), the selected element in the checked
        // shapes of other devices (ViewportUIShapes). The canvases are the ones the pass just laid out for this target; their list goes to @p toolbar for the switches, whose
        // answers it takes. @p outputSize is the target's size, @p hovered the pointer is over the image
        void DrawOverlays(Scene* scene, const ViewportFrame& frame, const ImVec2& outputSize, const PreviewOverlays& overlays, IViewportToolbar& toolbar, bool hovered);

        /// The canvas bounds, the regions and the touch targets of DrawOverlays, whose lists it fills anew. The touch target under the pointer or null, valid until the next frame
        [[nodiscard]] const TouchMark* DrawCanvasOverlays(Scene* scene, ImDrawList* drawList, const ViewportFrame& frame, const PreviewOverlays& overlays, bool hovered, const ImVec2& mouse);

        /// The UI debug overlays, the text-fit highlight and the other shapes of DrawOverlays. True when the debug overlays were collected, so they have tooltips
        [[nodiscard]] bool DrawUIOverlays(Scene* scene, ImDrawList* drawList, const ViewportFrame& frame, const ImVec2& outputSize, const PreviewOverlays& overlays, IViewportToolbar& toolbar,
                                          bool hovered, const ImVec2& mouse);

        /// The one tooltip of the frame, in the order DrawOverlays names
        void ShowOverlayTooltip(const ViewportFrame& frame, const TouchMark* hoveredMark, bool uiDebug, bool hovered, const ImVec2& mouse);

        // The simulated safe area (in target pixels) as an outline over the image, so it is clear what the canvases were given
        void DrawSafeAreaOutline(const ViewportFrame& frame, const Rect& safeArea) const;

        // Keeps the nodes the scene editor selected (raw pointers, only compared until DrawSelectionOutlines finds each node alive)
        void OnSelectionChanged(const SceneSelectionChangedEvent& event);

        // The UI element the scene editor selected (UIElementSelectedEvent), for the handles and the anchor widget of ViewportUIGizmos
        void OnUIElementSelected(const UIElementSelectedEvent& event);
        void OnTextFitHighlight(const ViewportTextFitHighlightEvent& event);

        // The outline of every selected node (ScenePick::SelectionOutlines: its rect and, for a canvas, the canvas bounds) over the image, in the colour of the node's category or, without one, the
        // accent colour; the primary (the last) in full, the others muted; clipped to the panel. Nothing for no selection, another scene, or a node that is no longer in the tree of @p scene; a node
        // hidden by the editor flag is outlined too
        void DrawSelectionOutlines(Scene* scene, const ViewportFrame& frame) const;

        // An outline in the agent's colour round every node of @p scene that a client of the control API touched a moment ago (TouchHighlights, fading)
        // or whose change the person has not decided on (AgentChanges), in both input modes, clipped to the panel
        void DrawTouchOutlines(Scene* scene, const ViewportFrame& frame) const;

        // F and viewport.frameSelected: frame the selection, or reset the camera when there is nothing to frame and say so
        void FrameSelection(Scene* scene, const ImVec2& panelSize, float baseZoom);

        /// Feeds one frame of the first finger and ViewportFingers to _touchCamera and applies its pan (none of one finger while a document's tool has it) and zoom to _camera. @p panel is the
        /// un-zoomed image's rect, @p pressOnImage the image's hit area is active (read on the frame a press begins)
        ViewportTouchResult StepTouchCamera(const Rect& panel, float baseZoom, bool pressOnImage);
        /// Ends the drags of the gizmos and the rubber band; the nodes get their start values back
        void AbortEditDrags(Scene* scene);

        // Mouse input of the image as the scene's input, or an edit click (with the selection keys held): @p frame says where the image is, @p hovered is the hover of the
        // hit area, @p pressTaken that a pan, a gizmo or a document's tool took this frame's press, which then is no edit click. @p touchOwnsClick: the pointer is a finger the camera follows, so its
        // press is held back until the release and @p touchTap says this frame's release is a tap (HoldBackTouchClick)
        void ForwardMouse(const ViewportFrame& frame, ViewportInputMode inputMode, bool oneOffModifier, bool hovered, bool pressTaken, bool touchOwnsClick, bool touchTap);

        /// Sends an edit click of the image on, a plain left one marked as a repeat when RepeatsLastClick(). @p scale is that of the frame's image, screen units per target pixel
        void SendEditClick(const ViewportEditClickEvent& click, float scale);

        /// Whether a plain left click at @p point, in target pixels, lands where the one before it did: within kBoxSelectMinDrag screen units
        [[nodiscard]] bool RepeatsLastClick(const Vec2& point, float scale) const;

        // Who gets a click, in the top-right corner of the image; drawn only while the app plays
        void DrawInputModeMark(const ImVec2& imageMin, const ImVec2& imageMax, ViewportInputTarget target) const;

        BE_REFLECT_FIELD BECore::Color _clearColor{30, 30, 30, 255};
        IntrusivePtr<IRenderTarget> _renderTarget;
        uint32_t _lastWidth = 0;
        uint32_t _lastHeight = 0;
        // A region drawn this frame, with the rect as the game published it (canvas units) for the tooltip
        struct HoverRegion {
            RegionMark mark;
            Rect canvasRect;
        };
        // DrawOverlays' lists of one frame, kept for their capacity; _canvasRegionMarks and _canvasTouchMarks hold one canvas at a time
        Vector<IntrusivePtr<UICanvasComponent>> _overlayCanvases;
        Vector<TouchMark> _touchMarks;
        Vector<HoverRegion> _regionHits;
        Vector<RegionMark> _canvasRegionMarks;
        Vector<TouchMark> _canvasTouchMarks;
        ViewportUIDebug _uiDebug;             // element rects, anchors, design rectangle and findings (they keep their marks between frames)
        Optional<ImVec2> _underToolbarRight;  // the top right of the area under the toolbar as last drawn: where the findings window appears
        bool _highlightTextFit = false;
        bool _gridEnabled = false;
        int32_t _gridStep = 0;
        const Scene* _selectedScene = nullptr;  // the selection last told by SceneSelectionChangedEvent: a node is never dereferenced before it is found in the active scene
        Vector<SceneNode*> _selectedNodes;      // in selection order, the primary last
        Vector<SceneNode*> _liveSelection;      // the part of _selectedNodes found in the active scene this frame (ResolveLive), the nodes the frame may dereference
        HashSet<const SceneNode*> _liveScratch;
        ViewportCamera _camera;  // the editor camera; the image is drawn with it while the input mode is Edit
        ViewportCameraInput _cameraInput;
        ViewportFingers _fingers;          // where the first two fingers are, fed by SDL's finger events
        ViewportTouchCamera _touchCamera;  // what the fingers do to _camera
        ViewportGizmos _gizmos;
        ViewportColliderGizmos _colliderGizmos;  // the handles of the Collider tool
        ViewportUIShapes _uiShapes;              // the selected element in the shapes of the devices the toolbar checked
        ViewportUIGizmos _uiGizmos;              // handles and anchor petals of the selected canvas element; before the other two gizmos in a frame, which it disables while it drags or is pointed at
        bool _frameRequested = false;            // viewport.frameSelected, answered in the next Update (it needs the panel size)
        ControlService* _control = nullptr;      // null: the program's; where `viewport_screenshot` is registered
        bool _controlRegistered = false;
        ViewportCaptureSlot _capture;  // the hotkey's or a call's capture, taken by the next scene pass
        ViewportBoxSelect _boxSelect;
        ViewportPointer _pointer;        // the held presses and where each goes
        Optional<Vec2> _lastClickPoint;  // of the last plain left edit click, in target pixels
        RemoteViewportView _remoteView;
        EditorPanelHandle _panelHandle;
        FocusArrival _focusArrival;
        ViewportZoneGizmos _zoneGizmos;
        ViewportDocumentMode _documentMode;
        bool _boardPreviews = false;  // the scenes were edited at the last scene pass, so boards may stand in a preview
    };

}  // namespace BECore
