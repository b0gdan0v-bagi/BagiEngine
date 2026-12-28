#include "ViewportWidget.h"

#include <BECore/Board/BoardPreview.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/CursorCapture.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UIPreviewOverlay.h>
#include <Events/SDLEvents.h>
#include <Generated/ViewportEvents.gen.hpp>
#include <Generated/ViewportWidget.gen.hpp>
#include <Physics/PhysicsDebugDraw.h>
#include <Widgets/AssetBrowser/AssetDrag.h>
#include <Widgets/EditorLayout/ComponentCategories.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/ImGuiTouchInput.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/SceneEditor/SceneAssetDrop.h>
#include <Widgets/Viewport/ViewportCapture.h>
#include <Widgets/Viewport/ViewportControl.h>
#include <Widgets/Viewport/ViewportGizmos.h>
#include <Widgets/Viewport/ViewportParticleGizmos.h>
#include <Widgets/Viewport/ViewportUIDebug.h>
#include <Widgets/Viewport/ViewportUIGizmos.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr float kPlayFrameThickness = 3.0f;         // the warning frame of the image during a play, in screen units
        constexpr float kSelectionOutlineThickness = 2.0f;  // the outline of the selected node, in screen units
        constexpr float kPercent = 100.0f;
        constexpr float kFrameMargin = 24.0f;  // the room around the selection that F leaves, in screen units
        constexpr const char* kAppClicksMark = ICON_LC_GAMEPAD_2 " Clicks: App";
        constexpr const char* kEditorClicksMark = ICON_LC_MOUSE_POINTER_2 " Clicks: Editor";
        // The toolbar over the image, the asset of ViewportToolbarModel
        constexpr StringView kToolbarAsset = "ViewportToolbarPanel";
        // The grid is not drawn when its lines would be closer than this on screen (a big target shown small)
        constexpr float kMinDrawnGridStep = 2.0f;
        constexpr ImU32 kGridColor = IM_COL32(255, 255, 255, 40);
        constexpr ImU32 kSafeAreaOutlineColor = IM_COL32(255, 200, 0, 200);
        constexpr ImU32 kViewOutlineColor = IM_COL32(80, 160, 255, 220);
        constexpr ImU32 kViewBarTint = IM_COL32(0, 0, 0, 110);
        constexpr ImU32 kCanvasBoundsColor = IM_COL32(190, 90, 255, 200);
        constexpr ImU32 kContentBoundsColor = IM_COL32(255, 130, 220, 200);
        constexpr ImU32 kTouchOkColor = IM_COL32(60, 220, 90, 230);
        constexpr ImU32 kTouchOkFill = IM_COL32(60, 220, 90, 40);
        constexpr ImU32 kTouchSmallColor = IM_COL32(255, 60, 60, 240);
        constexpr ImU32 kTouchSmallFill = IM_COL32(255, 60, 60, 70);
        constexpr ImU32 kRegionColor = IM_COL32(0, 215, 215, 230);
        constexpr ImU32 kRegionFill = IM_COL32(0, 215, 215, 30);
        constexpr float kRegionLabelInset = 3.0f;  // the gap between the outline of a region and its name, in screen units
        constexpr const char* kPausedMark = ICON_LC_PAUSE " Paused";
        constexpr const char* kPlayingMark = ICON_LC_PLAY " Playing: changes are discarded at Stop";
        constexpr const char* kCaptureCursorMark = ICON_LC_MOUSE " Click to capture the mouse";
        constexpr const char* kReleaseCursorMark = ICON_LC_MOUSE " Esc releases the mouse";
        // Bars thinner than this (output pixels) are not tinted
        constexpr float kMinBarSize = 0.5f;
        // Two bounds closer than this (output pixels) are the same rect
        constexpr float kSameRectTolerance = 0.5f;
        // The viewport pass runs at density 1: a window unit is an output pixel, what UISettings::minTouchSize is measured in
        constexpr float kViewportPixelDensity = 1.0f;
        constexpr float kTouchOutlineThickness = 3.0f;  // wider than the selection's, so a touched node that is selected shows
        constexpr const char* kImageHitArea = "##ViewportImage";
        constexpr float kMutedCategoryAlpha = 0.5f;  // a selected node that is not the primary one, outlined in its category's colour
        constexpr size_t kNoTargetTextSize = 96;     // the line shown in place of the image, with the longest size it can name

        // The device of a shape for the Device safe area; none for a custom or an aspect shape and for an index this build lacks
        const PreviewDevice* DeviceOf(const PreviewShape& shape) {
            const auto devices = UIPreview::GetDevices();
            if (shape.custom || shape.device < 0 || static_cast<size_t>(shape.device) >= devices.size()) {
                return nullptr;
            }
            return &devices[static_cast<size_t>(shape.device)];
        }

        UITextInput& TextInput() {
            return CoreManager::GetUIInput().GetTextInput();
        }

        // While the game has the cursor ImGui gets no mouse: the editor has nothing under a pointer that points at nothing. ImGui's capture stays claimed, else the
        // provider of the window events would hand a finger, and what comes right after a release, to the game in window coordinates
        void SetImGuiMouseTaken(bool taken) {
            if (ImGui::GetCurrentContext() == nullptr) {
                return;
            }
            ImGuiConfigFlags& flags = ImGui::GetIO().ConfigFlags;
            flags = taken ? flags | ImGuiConfigFlags_NoMouse : flags & ~ImGuiConfigFlags_NoMouse;
            if (taken) {
                ImGui::SetNextFrameWantCaptureMouse(true);
            }
        }

        // The game may not capture the cursor until the next click on the image
        void RevokeCursor() {
            CoreManager::GetCursorCapture().SetGranted(false);
            SetImGuiMouseTaken(false);
        }

        bool SameRect(const Rect& a, const Rect& b) {
            return std::abs(a.x - b.x) < kSameRectTolerance && std::abs(a.y - b.y) < kSameRectTolerance && std::abs(a.w - b.w) < kSameRectTolerance && std::abs(a.h - b.h) < kSameRectTolerance;
        }

        void DrawNodeOutlines(ImDrawList& drawList, const ViewportFrame& frame, const ScenePick::Outlines& outlines, ImU32 color, float thickness) {
            for (size_t i = 0; i < outlines.count; ++i) {
                Array<ImVec2, 4> corners;
                for (size_t corner = 0; corner < corners.size(); ++corner) {
                    corners[corner] = frame.ToScreen(outlines.quads[i][corner]);
                }
                drawList.AddPolyline(corners.data(), static_cast<int>(corners.size()), color, ImDrawFlags_Closed, thickness);
            }
        }

        // The colour of the outline of a selected node: that of its category, else the accent colour of the theme; a node that is not the primary one is muted
        ImU32 SelectionColor(const SceneNode& node, bool primary) {
            if (const Optional<Color> color = CategoryColorOfNode(node)) {
                const float alpha = static_cast<float>(color->a) * (primary ? 1.0f : kMutedCategoryAlpha);
                return IM_COL32(color->r, color->g, color->b, static_cast<int>(alpha));
            }
            const ImGuiPalette& palette = GetImGuiPalette();
            return ImGui::ColorConvertFloat4ToU32(primary ? palette.accent : palette.accentMuted);
        }

        // @p node and its descendants that flash, each as strong as its flash, or that have a pending change, in full
        void DrawTouchedSubtree(ImDrawList& drawList, const ViewportFrame& frame, const Scene& scene, const SceneNode& node) {
            const uint64_t id = node.GetRuntimeId();
            if (const float alpha = AgentChanges::GetInstance().HasNodeChange(id) ? 1.0f : TouchHighlights::GetInstance().NodeAlpha(id); alpha > 0.0f) {
                ImVec4 color = GetImGuiPalette().agent;
                color.w *= alpha;
                DrawNodeOutlines(drawList, frame, ScenePick::SelectionOutlines(scene, node), ImGui::GetColorU32(color), kTouchOutlineThickness);
            }
            for (const auto& child : node.GetChildren()) {
                DrawTouchedSubtree(drawList, frame, scene, *child);
            }
        }

        // The canvases lay out by the simulated environment while one of these lives, and by the window's own again after it
        class SimulatedEnvironment {
        public:
            SimulatedEnvironment(const Rect& safeArea, Optional<bool> touchDevice) : _uiEnvironment(CoreManager::GetUIEnvironment()) {
                _uiEnvironment.SetSafeAreaOverride(safeArea);
                _uiEnvironment.SetTouchDeviceOverride(touchDevice);
                // The target has one pixel per ImGui unit at zoom 1, so its pixel density is 1 even when the window runs in the
                // high-density mode, where canvases would otherwise lay out twice as big
                _uiEnvironment.SetPixelDensityOverride(1.0f);
            }
            ~SimulatedEnvironment() {
                _uiEnvironment.SetSafeAreaOverride(std::nullopt);
                _uiEnvironment.SetPixelDensityOverride(std::nullopt);
                _uiEnvironment.SetTouchDeviceOverride(std::nullopt);
            }
            SimulatedEnvironment(const SimulatedEnvironment&) = delete;
            SimulatedEnvironment& operator=(const SimulatedEnvironment&) = delete;

        private:
            UIEnvironment& _uiEnvironment;
        };

        // The corners on the screen of a rect in target pixels
        Pair<ImVec2, ImVec2> ScreenCorners(const ViewportFrame& frame, const Rect& rect) {
            return {frame.ToScreen({rect.x, rect.y}), frame.ToScreen({rect.x + rect.w, rect.y + rect.h})};
        }

        // Nothing for a sliver thinner than kMinBarSize
        void FillTargetRect(ImDrawList& drawList, const ViewportFrame& frame, const Rect& rect, ImU32 color) {
            if (rect.w > kMinBarSize && rect.h > kMinBarSize) {
                const auto [min, max] = ScreenCorners(frame, rect);
                drawList.AddRectFilled(min, max, color);
            }
        }

        void OutlineTargetRect(ImDrawList& drawList, const ViewportFrame& frame, const Rect& rect, ImU32 color) {
            const auto [min, max] = ScreenCorners(frame, rect);
            drawList.AddRect(min, max, color);
        }

        // The rect the scene's view takes of the target, outlined, and the bars around it tinted
        void DrawViewBounds(ImDrawList& drawList, const ViewportFrame& frame, const Scene& scene, const ImVec2& outputSize) {
            const ActiveSceneView view = scene.GetActiveView();
            const Rect viewRect = UIPreviewOverlay::ViewRect(view.width, view.height, outputSize.x, outputSize.y);
            const float right = viewRect.x + viewRect.w;
            const float bottom = viewRect.y + viewRect.h;
            FillTargetRect(drawList, frame, {0.0f, 0.0f, outputSize.x, viewRect.y}, kViewBarTint);
            FillTargetRect(drawList, frame, {0.0f, bottom, outputSize.x, outputSize.y - bottom}, kViewBarTint);
            FillTargetRect(drawList, frame, {0.0f, viewRect.y, viewRect.x, viewRect.h}, kViewBarTint);
            FillTargetRect(drawList, frame, {right, viewRect.y, outputSize.x - right, viewRect.h}, kViewBarTint);
            OutlineTargetRect(drawList, frame, viewRect, kViewOutlineColor);
        }

    }  // namespace

    ViewportWidget::~ViewportWidget() {
        if (_controlRegistered) {
            UnregisterViewportControl(*_control);
        }
        _capture.Refuse("the Viewport is gone");
        // Update() clears the overrides right after the scene pass; this is the guarantee that no canvas keeps a simulated safe
        // area or the density of the target in Play mode whatever state the widget dies in
        CoreManager::GetUIEnvironment().SetSafeAreaOverride(std::nullopt);
        CoreManager::GetUIEnvironment().SetPixelDensityOverride(std::nullopt);
        TextInput().SetOutputPlacement(std::nullopt);
        // Whoever shows the game next has no click to ask for
        CoreManager::GetCursorCapture().SetGranted(true);
        SetImGuiMouseTaken(false);
        // A drag in progress gives the nodes their start values back, so the scene is not left half moved
        _pointer.Abandon(CoreManager::GetInputMap());
        DropEditorInput();
        SceneManager* const sceneManager = CoreManager::FindSceneManager();
        if (Scene* const scene = sceneManager != nullptr ? sceneManager->GetActiveScene() : nullptr; scene != nullptr && _boardPreviews) {
            SyncBoardPreviews(*scene, false);
        }
        // The target's destructor waits for the GPU and gives back its ImGui texture. It needs the device and the ImGui context
        // alive: the widgets die last-first (the viewport before ImGuiWidget) and before the renderer's cleanup
        _renderTarget = {};
    }

    bool ViewportWidget::Initialize(IDeserializer& /*deserializer*/) {
        Subscribe<EditorPreferencesChangedEvent, &ViewportWidget::OnPreferencesChanged>(this);
        Subscribe<EditorCommandEvent, &ViewportWidget::OnCommand>(this);
        Subscribe<SceneSelectionChangedEvent, &ViewportWidget::OnSelectionChanged>(this);
        Subscribe<UIElementSelectedEvent, &ViewportWidget::OnUIElementSelected>(this);
        Subscribe<ViewportTextFitHighlightEvent, &ViewportWidget::OnTextFitHighlight>(this);
        Subscribe<ScenesWillRestoreEvent, &ViewportWidget::OnScenesWillRestore>(this);
        Subscribe<SDLEvents::SDLEventWrapper, &ViewportWidget::OnSDLEvent>(this);
        _panelHandle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kViewport, *this);
        CoreManager::GetCursorCapture().SetGranted(false);
        if (_control == nullptr) {
            _control = &CoreManager::GetControlService();
        }
        RegisterViewportControl(*_control, _capture);
        _controlRegistered = true;
        return true;
    }

    void ViewportWidget::OnTextFitHighlight(const ViewportTextFitHighlightEvent& event) {
        _highlightTextFit = event.enabled;
    }

    void ViewportWidget::OnUIElementSelected(const UIElementSelectedEvent& event) {
        _uiGizmos.OnSelected(event);
    }

    void ViewportWidget::OnSelectionChanged(const SceneSelectionChangedEvent& event) {
        _selectedScene = event.scene;
        _selectedNodes.assign(event.nodes.begin(), event.nodes.end());
    }

    void ViewportWidget::OnCommand(const EditorCommandEvent& event) {
        if (event.commandId == EditorCommandIds::kViewViewport) {
            _open = !_open;
        } else if (event.commandId == EditorCommandIds::kViewportFrameSelected) {
            _frameRequested = true;  // the panel size and the base zoom are known in Update
        } else if (event.commandId == EditorCommandIds::kViewportCameraReset) {
            _camera.Reset();
            _touchCamera.Reset();
        } else if (event.commandId == EditorCommandIds::kViewportCapture) {
            // A chord reaches the command also in a host that offers no button for it
            if (IsEditorCommandAvailable(event.commandId.ToStringView())) {
                const bool held = _capture.Request(&SaveViewportCapture, [](StringView reason) { EditorToastEvent::Emit(ToastLevel::Warning, "No image saved: {}"_format(reason)); });
                if (!held) {
                    EditorToastEvent::Emit(ToastLevel::Warning, "No image saved: another capture waits for the next frame");
                }
            }
        }
    }

    void ViewportWidget::OnSDLEvent(const SDLEvents::SDLEventWrapper& event) {
        if (event.event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            _fingers.Clear();
            RevokeCursor();
            return;
        }
        if (event.event.type == SDL_EVENT_KEY_DOWN && event.event.key.key == SDLK_ESCAPE) {
            RevokeCursor();
            return;
        }
        if (ImGui::GetCurrentContext() == nullptr) {
            return;
        }
        const ImGuiViewport& main = *ImGui::GetMainViewport();
        _fingers.OnEvent(event.event, {main.Pos.x, main.Pos.y}, {main.Size.x, main.Size.y});
    }

    void ViewportWidget::OnPreferencesChanged(const EditorPreferencesChangedEvent& event) {
        _gridEnabled = event.viewportGrid;
        _gridStep = event.viewportGridStep;
    }

    void ViewportWidget::Update() {
        BE_PROFILE_SCOPE("ViewportWidget::Update");
        RemoteSession* const remote = RemoteSessionRegistry::GetInstance().GetRemote();
        if (remote != nullptr) {
            DropLocalInput();
        } else {
            _remoteView.Release();
        }
        if (!_open) {
            DropLocalInput();
            _focusArrival.Reset();
            _capture.Refuse("the Viewport is closed");
            return;
        }
        if (remote != nullptr) {
            DrawRemoteWindow(*remote);
            _capture.Refuse("the Viewport shows an attached program");
            return;
        }
        DrawViewportWindow();
        _capture.Refuse("the Viewport is not on the screen");
        // Its own window, so it can be docked beside the viewport; drawn from the findings the viewport's pass just made
        IViewportToolbar& toolbar = ViewportToolbarRegistry::GetInstance().GetOrDefault();
        if (toolbar.GetPreview().overlays.findings && !_uiDebug.DrawFindingsWindow(_underToolbarRight)) {
            toolbar.ClearFindingsOverlay();
        }
    }

    void ViewportWidget::DropLocalInput() {
        RevokeCursor();
        DropEditorInput();
        _pointer.Release(CoreManager::GetUIInput());
    }

    void ViewportWidget::DropEditorInput() {
        SceneManager* const sceneManager = CoreManager::FindSceneManager();
        Scene* const scene = sceneManager != nullptr ? sceneManager->GetActiveScene() : nullptr;
        AbortEditDrags(scene);
        _cameraInput.Cancel();
        _touchCamera.Reset();
        _documentMode.Cancel();
        _frameRequested = false;
    }

    void ViewportWidget::AbortEditDrags(Scene* scene) {
        _gizmos.AbortDrag(scene);
        _colliderGizmos.AbortDrag(scene);
        _uiGizmos.AbortDrag(scene);
        _boxSelect.Cancel();
    }

    void ViewportWidget::OnScenesWillRestore() {
        // Only a Stop ends the game a held press belongs to: any other replacement leaves it running, and the press is followed to its release
        if (CoreManager::GetPlaySession().IsStopping()) {
            _pointer.Reset();
        }
        DropEditorInput();
        _selectedScene = nullptr;
        _selectedNodes.clear();
        _liveSelection.clear();
        _liveScratch.clear();
        _overlayCanvases.clear();
        _uiDebug.Release();
        _uiShapes.Release();
        _uiGizmos.OnSelected({});
    }

    void ViewportWidget::DrawRemoteWindow(RemoteSession& session) {
        bool drawn = false;
        if (!BeginViewportWindow(drawn, TextInput().HasFocus())) {
            return;
        }
        if (drawn) {
            _remoteView.Draw(session);
        }
        ImGui::End();
    }

    bool ViewportWidget::GameTakesKeys() {
        return TextInput().HasFocus() || !CoreManager::GetPlaySession().DropsGameInput();
    }

    bool ViewportWidget::BeginViewportWindow(bool& drawn, bool gameTakesKeys) {
        // Keys of the game must not move ImGui's navigation as well: a space would press the button the arrows reached
        ImGuiWindowFlags flags = gameTakesKeys ? ImGuiWindowFlags_NoNavInputs : ImGuiWindowFlags_None;
        // The Phone layout draws one page at a time: another page is on screen, so this window has no focus and no `End`
        if (!BeginPhonePage(EditorPanelIds::kViewport, PhoneWindowRole::Page, flags)) {
            _focusArrival.Reset();
            drawn = false;
            return false;
        }
        SetNextDesktopWindowSize({800.0f, 600.0f});
        drawn = ImGui::Begin("Viewport", &_open, flags);
        if (_focusArrival.Update() && !_documentMode.FocusUndoTarget()) {
            EditorUndoRegistry::GetInstance().FocusScene();
        }
        return true;
    }

    void ViewportWidget::DrawViewportWindow() {
        // Before the window's Begin, which gives the focus that arrives to the scene or to the document
        const bool editingScenes = CoreManager::GetPlaySession().IsEditing();
        _documentMode.Refresh(EffectiveInputMode(ViewportToolbarRegistry::GetInstance().GetOrDefault().GetInputMode(), editingScenes));

        // Without an image there is nothing to point at: a press or a drag left running would resume when it comes back
        bool drawn = false;
        if (!BeginViewportWindow(drawn, GameTakesKeys())) {
            DropLocalInput();
            return;
        }
        if (!drawn) {
            DropLocalInput();
            ImGui::End();
            return;
        }

        // The choices are read after the bar is drawn: its model takes what the controls wrote at the end of the draw, so a choice applies in this frame
        PanelBarsRegistry::Draw(kToolbarAsset);
        const ImVec2 underToolbar = ImGui::GetCursorScreenPos();
        _underToolbarRight = ImVec2(underToolbar.x + ImGui::GetContentRegionAvail().x, underToolbar.y);
        IViewportToolbar& toolbar = ViewportToolbarRegistry::GetInstance().GetOrDefault();
        const PreviewSettings preview = toolbar.GetPreview();
        const ViewportInputMode inputMode = EffectiveInputMode(toolbar.GetInputMode(), editingScenes);
        _documentMode.Refresh(inputMode);
        const bool documentMode = _documentMode.IsInForce();
        bool closeDocument = false;
        bool deleteSelection = false;

        // The target is the shape's size (the largest rect of a preset's ratio that fits what is left of the panel, or the exact size
        // of a device or custom size) and is shown at `zoom`, centered in the panel
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const PreviewTarget target = UIPreview::TargetFor(preview.shape, available.x, available.y);
        const uint32_t w = target.width;
        const uint32_t h = target.height;
        if (w == 0 || h == 0) {
            DropLocalInput();
            ImGui::End();
            return;
        }
        const ImVec2 size{static_cast<float>(w), static_cast<float>(h)};
        const float zoom = target.zoom;
        const ImVec2 shown{size.x * zoom, size.y * zoom};

        IRenderer* renderer = CoreManager::GetRenderer().Get();
        if (!renderer) {
            DropLocalInput();
            ImGui::End();
            return;
        }

        const bool resized = _lastWidth != w || _lastHeight != h;
        if (resized) {
            _camera.Reset();  // a camera over another shape of target would look at nothing in particular
            _touchCamera.Reset();
        }
        if (!_renderTarget || resized) {
            _renderTarget = renderer->CreateRenderTarget(w, h);
            _lastWidth = w;
            _lastHeight = h;
            // A target that cannot be made is asked for again every frame, so the log hears of a size once
            if (!_renderTarget && resized) {
                LOG_ERROR("ViewportWidget: no render target of {} x {}", w, h);
            }
        }

        if (_renderTarget) {
            const auto [activeScene, safeArea] = RenderScenePass(renderer, toolbar, preview, w, h, size, editingScenes);

            // The image is drawn by the draw list at the camera's rect, so the item the layout sees is the hit area over the un-zoomed rect, centered when the shape leaves
            // room on one side. It is an item with an id of its own: the press is always seen (an Image has no id, its hover is fragile) and never starts a window move
            const ImVec2 cursor = ImGui::GetCursorPos();
            ImGui::SetCursorPos({cursor.x + (available.x - shown.x) * 0.5f, cursor.y + (available.y - shown.y) * 0.5f});
            const ImVec2 imageMin = ImGui::GetCursorScreenPos();
            closeDocument = _documentMode.BeginBadge(imageMin, {imageMin.x + shown.x, imageMin.y + shown.y});
            ImGui::InvisibleButton(kImageHitArea, shown, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
            // A finger's drag on the image is the camera's or the game's, never a scroll of this window
            ImGuiTouchInput::KeepPress();
            const bool imageHovered = ImGui::IsItemHovered();
            const bool imageActive = ImGui::IsItemActive();
            // Taken while the hit area is the last item; sent once the frame of this pass is known. A node no outline would show is not added to the scene behind a document
            const Optional<AssetDragPayload> droppedAsset = documentMode ? Optional<AssetDragPayload>{} : AcceptAssetDrop(MakesSceneNode);

            // One walk of the tree confirms the whole selection; the outlines, the framing and the node gizmo take this list and never look a node up themselves.
            // It stays empty under a document, so nothing of the selection is outlined or framed
            if (!documentMode && activeScene && activeScene == _selectedScene) {
                HierarchyModel::ResolveLive(activeScene->GetRootNode(), {_selectedNodes.data(), _selectedNodes.size()}, _liveSelection, _liveScratch);
            } else {
                _liveSelection.clear();
            }

            const ImageItem image{imageMin, shown, size, zoom, imageHovered, imageActive};
            const InputRoute route = RouteInput(activeScene, toolbar, image, inputMode, editingScenes, documentMode);
            deleteSelection = route.deleteAsked;

            const ViewportFrame frame = MakeViewportFrame(route.editing ? _camera : ViewportCamera{}, imageMin, shown, size, zoom);
            // A field lays out in the target's pixels; the input method needs its place on the window, and ImGui's screen is the desktop's with platform windows on
            const ImVec2 windowMin = ImGui::GetMainViewport()->Pos;
            TextInput().SetOutputPlacement(TextOutputPlacement{{frame.origin.x - windowMin.x, frame.origin.y - windowMin.y}, frame.scale});
            toolbar.PublishCamera(frame.scale * kPercent, !_camera.IsIdentity());
            DrawImageOverlays(activeScene, frame, size, preview, safeArea, toolbar, imageHovered);

            if (droppedAsset) {
                const Vec2 at = frame.ToTarget(ImGui::GetIO().MousePos);
                ViewportAssetDropEvent::Emit(droppedAsset->kind, PoolString::Intern(StringView(droppedAsset->path)), at.x, at.y);
            }

            const bool gizmoTookPress = StepGizmos(activeScene, toolbar, frame, image, route, documentMode);

            // Hand the mouse to the scene with target-pixel coordinates, so it can map them to scene units (Scene::ScreenToSceneX/Y) with the fit of its last draw
            ForwardMouse(frame, inputMode, route.oneOffModifier, imageHovered, route.panTookPress || gizmoTookPress || documentMode, route.touchPointer, route.touch.tap);
            // A press a gizmo had taken and that never moved is a click after all
            const Optional<Vec2> uiStillClick = _uiGizmos.GetStillClick();
            if (const Optional<Vec2> still = uiStillClick ? uiStillClick : _gizmos.GetStillClick()) {
                SendEditClick(ViewportEditClickEvent(still->x, still->y, ImGuiMouseButton_Left), frame.scale);
            }
            DrawGameMarks(frame.imageMin, frame.imageMax, inputMode);
            // While the scenes are edited every click is the editor's, so there is nothing to tell
            if (!editingScenes) {
                DrawInputModeMark(frame.imageMin, frame.imageMax, ResolveTarget(inputMode, route.oneOffModifier));
            }
            _documentMode.EndBadge();
        } else {
            DropLocalInput();
            char text[kNoTargetTextSize];
            std::snprintf(text, sizeof(text), "The renderer could not make a %u x %u render target", w, h);
            EmptyState(ICON_LC_IMAGE_OFF, text);
        }

        YieldKeyboardToGame();
        ImGui::End();
        // After the window's end: the question about unsaved changes is a dialog of its own
        if (closeDocument) {
            EditorCommandEvent::Emit(EditorCommandIds::kDocumentClose);
        }
        // After the last use of _liveSelection: the nodes die in the handler
        if (deleteSelection) {
            ViewportDeleteRequestEvent::Emit();
        }
    }

    ViewportWidget::ScenePass ViewportWidget::RenderScenePass(IRenderer* renderer, IViewportToolbar& toolbar, const PreviewSettings& preview, uint32_t w, uint32_t h, const ImVec2& size,
                                                              bool editingScenes) {
        // The target is not the window, so its safe area is the simulated one (the whole target for "No safe area"), never the window's
        const PreviewDevice* device = DeviceOf(preview.shape);
        const Rect safeArea = UIPreview::SimulatedSafeArea(preview.safeArea, device, size.x, size.y);
        DrawViewportShot(*renderer, _capture, toolbar, {w, h, _clearColor, safeArea, device ? Optional<bool>(device->touch) : Optional<bool>(), editingScenes});
        renderer->Clear(_clearColor);
        renderer->SetRenderTarget(_renderTarget.Get());
        Scene* activeScene = nullptr;
        {
            const SimulatedEnvironment environment(safeArea, device ? Optional<bool>(device->touch) : Optional<bool>());
            // The forced view lives for this pass only: Update(), Play mode and the other scenes pick by their own output
            activeScene = CoreManager::GetSceneManager().GetActiveScene();
            // Once more when the editing ended, which takes the previews away
            if (activeScene && (editingScenes || _boardPreviews)) {
                SyncBoardPreviews(*activeScene, editingScenes);
            }
            _boardPreviews = editingScenes;
            if (activeScene) {
                activeScene->SetViewOverride(toolbar.GetForcedView(activeScene));
                // A gizmo drag of the camera node, or of a parent of it, would move the view under the pointer
                activeScene->SetCamera2DIgnored(editingScenes);
            }
            // A world paints the physics debug draw (the toolbar's Overlays) inside the pass, not over the image, so the pass a capture takes goes without it
            bool& physicsDebugDraw = PhysicsDebugDraw::GetInstance().GetOptions().enabled;
            const bool physicsDebugDrawWanted = physicsDebugDraw;
            physicsDebugDraw = physicsDebugDrawWanted && !_capture.IsWaiting();
            CoreManager::GetSceneManager().DrawAll();
            physicsDebugDraw = physicsDebugDrawWanted;
            if (activeScene) {
                activeScene->SetViewOverride(std::nullopt);
                activeScene->SetCamera2DIgnored(false);
            }
        }
        _documentMode.Draw(*renderer, activeScene);
        renderer->UnsetRenderTarget();
        if (CaptureCallback onImage = _capture.Take()) {
            renderer->RequestTargetCapture(_renderTarget, std::move(onImage));
        }
        return {activeScene, safeArea};
    }

    ViewportWidget::InputRoute ViewportWidget::RouteInput(Scene* activeScene, IViewportToolbar& toolbar, const ImageItem& image, ViewportInputMode inputMode, bool editingScenes, bool documentMode) {
        bool deleteSelection = false;
        // Where the pointer goes: the camera, the gizmo and the rubber band belong to the Edit input mode, and work while the Edit target owns the pointer (Alt flips it for one click,
        // but not while the scenes are edited: there is no game to hand the click to)
        const ImGuiIO& io = ImGui::GetIO();
        const bool oneOffModifier = io.KeyAlt && !editingScenes;
        const bool editing = inputMode == ViewportInputMode::Edit;
        const bool editorTarget = ResolveTarget(inputMode, oneOffModifier) == ViewportInputTarget::Editor;
        bool panTookPress = false;
        const bool touchPointer = editing && editorTarget && io.MouseSource == ImGuiMouseSource_TouchScreen;
        ViewportTouchResult touch;
        if (editing) {
            const Rect panel{image.min.x, image.min.y, image.shown.x, image.shown.y};
            if (touchPointer) {
                _cameraInput.Cancel();
                touch = StepTouchCamera(panel, image.zoom, image.active);
            } else {
                _touchCamera.Reset();
                // The tool is offered the wheel before the camera zooms by it, over the image as the camera shows it now
                const ViewportFrame wheelFrame = MakeViewportFrame(_camera, image.min, image.shown, image.size, image.zoom);
                const bool wheelTaken = _documentMode.OfferWheel(
                    {.frame = &wheelFrame, .targetSize = {image.size.x, image.size.y}, .scene = activeScene, .hovered = image.hovered, .allowPress = editorTarget && !_cameraInput.IsPanning()});
                panTookPress = _cameraInput.Update(_camera, panel, image.zoom, image.hovered, editorTarget, wheelTaken);
            }
            // A letter typed into a field of the game is no key of the viewport
            const bool typing = TextInput().HasFocus();
            if (!documentMode && !typing && !_colliderGizmos.IsDragging()) {  // the tool does not change under a drag
                _gizmos.ReadKeys(toolbar);
            }
            if ((!typing && ViewportKeyPressed(ImGuiKey_F)) || _frameRequested) {
                FrameSelection(activeScene, image.shown, image.zoom);
            }
            // The focus and not the hover, and no popup of the window: a destructive key goes only where it was aimed
            deleteSelection = !documentMode && !typing && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows | ImGuiFocusedFlags_NoPopupHierarchy) && DeleteKeyPressed();
        } else {
            _cameraInput.Cancel();
            _touchCamera.Reset();
        }
        _frameRequested = false;
        return {.oneOffModifier = oneOffModifier,
                .editing = editing,
                .editorTarget = editorTarget,
                .touchPointer = touchPointer,
                .panTookPress = panTookPress,
                .deleteAsked = deleteSelection,
                .touch = touch};
    }

    void ViewportWidget::DrawImageOverlays(Scene* activeScene, const ViewportFrame& frame, const ImVec2& size, const PreviewSettings& preview, const Rect& safeArea, IViewportToolbar& toolbar,
                                           bool imageHovered) {
        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
        drawList->AddImage(reinterpret_cast<ImTextureID>(_renderTarget->GetImGuiTextureId()), frame.origin, frame.end);
        drawList->PopClipRect();

        DrawGrid(frame);
        DrawOverlays(activeScene, frame, size, preview.overlays, toolbar, imageHovered);
        if (preview.overlays.safeArea && preview.safeArea != SafeAreaSimulation::None) {
            DrawSafeAreaOutline(frame, safeArea);
        }
        DrawSelectionOutlines(activeScene, frame);
        if (activeScene) {
            _zoneGizmos.Draw(*activeScene, {_liveSelection.data(), _liveSelection.size()}, frame);
            DrawEmitterOutlines(*activeScene, {_liveSelection.data(), _liveSelection.size()}, frame);
        }
        DrawTouchOutlines(activeScene, frame);
    }

    bool ViewportWidget::StepGizmos(Scene* activeScene, IViewportToolbar& toolbar, const ViewportFrame& frame, const ImageItem& image, const InputRoute& route, bool documentMode) {
        bool gizmoTookPress = false;
        const bool pointerFree = route.editing && route.editorTarget && !_cameraInput.IsPanning() && !route.touch.panning;
        if (documentMode) {
            AbortEditDrags(activeScene);
            _documentMode.Step({.frame = &frame,
                                .targetSize = {image.size.x, image.size.y},
                                .scene = activeScene,
                                .hovered = image.hovered,
                                .active = image.active,
                                .allowPress = pointerFree,
                                .fingerCount = _fingers.Count()});
        } else {
            // The gizmos go before the mouse is forwarded, so a press on a handle is consumed first. The UI element's handles come before the node and collider gizmos, which stay out of a
            // drag of theirs and of a pointer over one of them
            const SceneNode* const primary = activeScene && activeScene == _selectedScene && !_selectedNodes.empty() ? _selectedNodes.back() : nullptr;
            // A finger pans and taps: it drags no node by its body and owes no click (directPointer)
            const bool uiTookPress =
                _uiGizmos.Update({activeScene, primary, &frame, route.editing, pointerFree && !_gizmos.IsDragging() && !_colliderGizmos.IsDragging(), image.hovered, !route.touchPointer});
            const bool nodeGizmoFree = pointerFree && !_uiGizmos.IsDragging() && !_uiGizmos.IsOverHandle();
            const Vec2 pointerTarget = frame.ToTarget(ImGui::GetIO().MousePos);
            const ViewportGizmoContext gizmoContext{.scene = activeScene,
                                                    .selection = {_liveSelection.data(), _liveSelection.size()},
                                                    .frame = &frame,
                                                    .editMode = route.editing,
                                                    .enabled = nodeGizmoFree,
                                                    .hovered = image.hovered,
                                                    .settings = toolbar.GetGizmoSettings(),
                                                    .noticeRow = _uiGizmos.ShowsReason() ? 1 : 0,
                                                    .directPointer = !route.touchPointer,
                                                    .repeat = RepeatsLastClick(pointerTarget, frame.scale)};
            const bool nodeTookPress = _gizmos.Update(gizmoContext);
            const bool colliderTookPress = _colliderGizmos.Update(gizmoContext);
            gizmoTookPress = uiTookPress || nodeTookPress || colliderTookPress;
            // A finger's drag is the pan, so it draws no rubber band
            _boxSelect.Update(frame, activeScene, pointerFree && !route.touchPointer, image.hovered, gizmoTookPress);
        }
        return gizmoTookPress;
    }

    void ViewportWidget::Draw() {}

    void ViewportWidget::YieldKeyboardToGame() const {
        // ImGui's keyboard navigation claims the keyboard for a focused window, which would keep every key from the game. A text box of the editor keeps its own
        if (GameTakesKeys() && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput) {
            ImGui::SetNextFrameWantCaptureKeyboard(false);
            // ImGui's window switcher opens from a button of the pad in any window, NoNavInputs or not
            ImGui::SetKeyOwner(ImGuiKey_NavGamepadMenu, ImGui::GetID("GameGamepad"));
        }
    }

    void ViewportWidget::DrawGrid(const ViewportFrame& frame) const {
        if (!_gridEnabled || _gridStep <= 0) {
            return;
        }
        // A line every _gridStep target pixels from the top-left corner of the target, so it moves and scales with the camera
        const float step = static_cast<float>(_gridStep) * frame.scale;
        if (step < kMinDrawnGridStep) {
            return;
        }
        const float left = std::max(frame.origin.x, frame.imageMin.x);
        const float top = std::max(frame.origin.y, frame.imageMin.y);
        const float right = std::min(frame.end.x, frame.imageMax.x);
        const float bottom = std::min(frame.end.y, frame.imageMax.y);
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
        const float firstX = std::max(1.0f, std::ceil((left - frame.origin.x) / step));
        for (float x = frame.origin.x + firstX * step; x < right; x += step) {
            drawList->AddLine({x, top}, {x, bottom}, kGridColor);
        }
        const float firstY = std::max(1.0f, std::ceil((top - frame.origin.y) / step));
        for (float y = frame.origin.y + firstY * step; y < bottom; y += step) {
            drawList->AddLine({left, y}, {right, y}, kGridColor);
        }
        drawList->PopClipRect();
    }

    void ViewportWidget::DrawOverlays(Scene* scene, const ViewportFrame& frame, const ImVec2& outputSize, const PreviewOverlays& overlays, IViewportToolbar& toolbar, bool hovered) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(frame.imageMin, frame.imageMax, true);

        if (scene && overlays.viewBounds) {
            DrawViewBounds(*drawList, frame, *scene, outputSize);
        }
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const TouchMark* const hoveredMark = DrawCanvasOverlays(scene, drawList, frame, overlays, hovered, mouse);
        const bool uiDebug = DrawUIOverlays(scene, drawList, frame, outputSize, overlays, toolbar, hovered, mouse);
        ShowOverlayTooltip(frame, hoveredMark, uiDebug, hovered, mouse);

        drawList->PopClipRect();
    }

    const TouchMark* ViewportWidget::DrawCanvasOverlays(Scene* scene, ImDrawList* drawList, const ViewportFrame& frame, const PreviewOverlays& overlays, bool hovered, const ImVec2& mouse) {
        const TouchMark* hoveredMark = nullptr;
        // The vectors are members and keep their capacity, so a steady frame allocates nothing; the returned pointer points into _touchMarks until the next frame clears it
        _touchMarks.clear();
        _regionHits.clear();
        if (scene && (overlays.canvasBounds || overlays.touchTargets || overlays.regions)) {
            _overlayCanvases.clear();
            ViewportUIDebug::CollectCanvases(scene->GetRootNode(), _overlayCanvases);
            const float minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
            for (const auto& canvas : _overlayCanvases) {
                const UICanvasLayout& layout = canvas->GetLayout();
                if (!canvas->IsEnabled() || !canvas->IsShown() || !layout.HasLayout()) {
                    continue;
                }
                if (overlays.canvasBounds) {
                    const Rect bounds = UIPreviewOverlay::CanvasBounds(layout.GetResolved());
                    const Rect content = UIPreviewOverlay::ContentBounds(layout.GetResolved());
                    OutlineTargetRect(*drawList, frame, bounds, kCanvasBoundsColor);
                    if (!SameRect(bounds, content)) {
                        OutlineTargetRect(*drawList, frame, content, kContentBoundsColor);
                    }
                }
                // Regions go under the touch targets
                if (overlays.regions) {
                    UIPreviewOverlay::RegionMarks(layout, _canvasRegionMarks);
                    for (const RegionMark& mark : _canvasRegionMarks) {
                        const auto [min, max] = ScreenCorners(frame, mark.rect);
                        FillTargetRect(*drawList, frame, mark.rect, kRegionFill);
                        drawList->AddRect(min, max, kRegionColor);
                        const StringView name = mark.name.ToStringView();
                        const ImVec2 textSize = ImGui::CalcTextSize(name.data(), name.data() + name.size());
                        if (max.x - min.x >= textSize.x + kRegionLabelInset * 2.0f) {
                            drawList->AddText({min.x + kRegionLabelInset, min.y + kRegionLabelInset}, kRegionColor, name.data(), name.data() + name.size());
                        }
                        if (const Rect* canvasRect = layout.regions.Find(mark.name)) {
                            _regionHits.push_back({mark, *canvasRect});
                        }
                    }
                }
                if (overlays.touchTargets) {
                    UIPreviewOverlay::TouchTargets(layout, minTouchSize, kViewportPixelDensity, _canvasTouchMarks);
                    _touchMarks.insert(_touchMarks.end(), _canvasTouchMarks.begin(), _canvasTouchMarks.end());
                }
            }
            // The pointers are not kept past the frame: a canvas must not outlive its scene through the widget
            _overlayCanvases.clear();
            // The last mark under the pointer is the one drawn on top
            for (const TouchMark& mark : _touchMarks) {
                const auto [min, max] = ScreenCorners(frame, mark.rect);
                drawList->AddRectFilled(min, max, mark.tooSmall ? kTouchSmallFill : kTouchOkFill);
                drawList->AddRect(min, max, mark.tooSmall ? kTouchSmallColor : kTouchOkColor);
                if (hovered && mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y) {
                    hoveredMark = &mark;
                }
            }
        }
        return hoveredMark;
    }

    bool ViewportWidget::DrawUIOverlays(Scene* scene, ImDrawList* drawList, const ViewportFrame& frame, const ImVec2& outputSize, const PreviewOverlays& overlays, IViewportToolbar& toolbar,
                                        bool hovered, const ImVec2& mouse) {
        // The UI debug overlays go over the touch targets; nothing is collected or validated while all four and the text-fit highlight are off
        const bool anyOverlay = scene && ViewportUIDebug::AnyOn(overlays);
        const bool uiDebug = anyOverlay || (scene && _highlightTextFit);
        if (uiDebug) {
            // The canvas switches belong to the four overlays: with none on they are out of sight and switch nothing off
            _uiDebug.Collect(scene, [&toolbar, anyOverlay](const SceneNode* node) { return !anyOverlay || toolbar.IsCanvasEnabled(node); });
            _uiDebug.Draw(*drawList, frame, overlays, _highlightTextFit, hovered, mouse);
        } else {
            _uiDebug.Release();
        }
        // An empty list while the four are off: the Overlays popup lists the canvases only while one of them is on
        toolbar.PublishCanvases(scene, anyOverlay ? _uiDebug.GetCanvasRows() : Span<const CanvasSwitchRow>{});

        // The selected element in the shapes checked in the popup, nothing is probed while none is
        _uiShapes.SetShapes(toolbar.GetShapeMask(), toolbar.IsLandscapeShapes());
        const UISelectedElement selected = scene && _uiShapes.AnyChecked() ? _uiGizmos.FindSelected(scene) : UISelectedElement{};
        if (selected && selected.canvas->IsEnabled() && selected.canvas->IsShown()) {
            _uiShapes.Draw(*drawList, frame, {outputSize.x, outputSize.y}, selected.canvas->GetLayout(), *selected.element);
        } else {
            _uiShapes.Release();
        }
        return uiDebug;
    }

    void ViewportWidget::ShowOverlayTooltip(const ViewportFrame& frame, const TouchMark* hoveredMark, bool uiDebug, bool hovered, const ImVec2& mouse) {
        // One tooltip per frame: a finding, a touch target, the element under the pointer, an outline of another shape, a region
        bool tooltipShown = uiDebug && _uiDebug.ShowFindingTooltip();
        if (!tooltipShown && hoveredMark) {
            const StringView name = hoveredMark->name.ToStringView();
            ImGui::SetTooltip("%.*s", static_cast<int>(name.size()), name.data());
            tooltipShown = true;
        }
        if (!tooltipShown && uiDebug) {
            tooltipShown = _uiDebug.ShowElementTooltip();
        }
        if (!tooltipShown && hovered) {
            tooltipShown = _uiShapes.ShowTooltip(mouse);
        }
        if (!tooltipShown && hovered) {
            // The smallest region under the pointer, so a region inside another one stays reachable
            const HoverRegion* smallest = nullptr;
            for (const HoverRegion& hit : _regionHits) {
                const auto [min, max] = ScreenCorners(frame, hit.mark.rect);
                const bool under = mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y;
                if (under && (!smallest || hit.mark.rect.w * hit.mark.rect.h < smallest->mark.rect.w * smallest->mark.rect.h)) {
                    smallest = &hit;
                }
            }
            if (smallest) {
                const StringView name = smallest->mark.name.ToStringView();
                const Rect& rect = smallest->canvasRect;
                ImGui::SetTooltip("%.*s\nx %g  y %g  w %g  h %g", static_cast<int>(name.size()), name.data(), rect.x, rect.y, rect.w, rect.h);
            }
        }
    }

    void ViewportWidget::DrawSelectionOutlines(Scene* scene, const ViewportFrame& frame) const {
        // _liveSelection is this frame's confirmation of the selection: a deleted node or a replaced scene is never dereferenced
        if (!scene || scene != _selectedScene || _liveSelection.empty()) {
            return;
        }
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
        const SceneNode* const primary = _selectedNodes.back();
        for (const SceneNode* const node : _liveSelection) {
            DrawNodeOutlines(*drawList, frame, ScenePick::SelectionOutlines(*scene, *node), SelectionColor(*node, node == primary), kSelectionOutlineThickness);
        }
        drawList->PopClipRect();
    }

    void ViewportWidget::DrawTouchOutlines(Scene* scene, const ViewportFrame& frame) const {
        // The walk of the tree is paid only while something flashes or waits for the person to decide
        if (!scene || (!TouchHighlights::GetInstance().HasFlashes() && !AgentChanges::GetInstance().HasNodeChanges())) {
            return;
        }
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
        DrawTouchedSubtree(*drawList, frame, *scene, scene->GetRootNode());
        drawList->PopClipRect();
    }

    void ViewportWidget::FrameSelection(Scene* scene, const ImVec2& panelSize, float baseZoom) {
        Rect bounds;
        if (scene && scene == _selectedScene && SelectionBounds(*scene, {_liveSelection.data(), _liveSelection.size()}, bounds)) {
            _camera.FrameRect(bounds, {panelSize.x, panelSize.y}, baseZoom, kFrameMargin);
        } else {
            _camera.Reset();
            // Under a document nothing of the selection is framed by design, so there is nothing to explain
            if (!_documentMode.IsInForce()) {
                const StringView why = _liveSelection.empty() ? "Nothing is selected to frame: the camera was reset" : "The selection has nothing to frame: the camera was reset";
                EditorToastEvent::Emit(ToastLevel::Info, why);
                LOG_INFO("ViewportWidget: {}", why);
            }
        }
    }

    void ViewportWidget::DrawGameMarks(const ImVec2& imageMin, const ImVec2& imageMax, ViewportInputMode inputMode) const {
        const ImGuiPalette& palette = GetImGuiPalette();
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImVec2 pad = style.FramePadding;
        ImVec2 min(imageMin.x + style.WindowPadding.x, imageMin.y + style.WindowPadding.y);

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(imageMin, imageMax, true);
        if (!CoreManager::GetPlaySession().IsEditing()) {
            // Inside the image: the frame is half of its thickness in from the edge
            const float inset = kPlayFrameThickness * 0.5f;
            drawList->AddRect({imageMin.x + inset, imageMin.y + inset}, {imageMax.x - inset, imageMax.y - inset}, ImGui::ColorConvertFloat4ToU32(palette.warning), 0.0f, 0, kPlayFrameThickness);
        }
        const auto draw = [&](const char* mark) {
            const ImVec2 textSize = ImGui::CalcTextSize(mark);
            const ImVec2 max(min.x + textSize.x + pad.x * 2.0f, min.y + textSize.y + pad.y * 2.0f);
            drawList->AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(palette.panelBg), style.FrameRounding);
            drawList->AddText(ImVec2(min.x + pad.x, min.y + pad.y), ImGui::ColorConvertFloat4ToU32(palette.text), mark);
            min.y = max.y + style.ItemSpacing.y;
        };
        if (CoreManager::GetPause().IsPaused()) {
            draw(kPausedMark);
        }
        if (CoreManager::GetPlaySession().IsSaveBlocked()) {
            draw(kPlayingMark);
        }
        const CursorCapture& cursor = CoreManager::GetCursorCapture();
        if (cursor.IsInEffect()) {
            draw(kReleaseCursorMark);
        } else if (cursor.IsRequested() && !cursor.IsGranted() && inputMode == ViewportInputMode::Play && !CoreManager::GetPlaySession().DropsGameInput()) {
            draw(kCaptureCursorMark);
        }
        drawList->PopClipRect();
    }

    void ViewportWidget::DrawSafeAreaOutline(const ViewportFrame& frame, const Rect& safeArea) const {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
        drawList->AddRect(frame.ToScreen({safeArea.x, safeArea.y}), frame.ToScreen({safeArea.x + safeArea.w, safeArea.y + safeArea.h}), kSafeAreaOutlineColor);
        drawList->PopClipRect();
    }

    void ViewportWidget::DrawInputModeMark(const ImVec2& imageMin, const ImVec2& imageMax, ViewportInputTarget target) const {
        const bool edit = target == ViewportInputTarget::Editor;
        const char* mark = edit ? kEditorClicksMark : kAppClicksMark;
        const ImGuiPalette& palette = GetImGuiPalette();
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImVec2 textSize = ImGui::CalcTextSize(mark);
        const ImVec2 pad = style.FramePadding;
        const float width = textSize.x + pad.x * 2.0f;
        const ImVec2 min(imageMax.x - style.WindowPadding.x - width, imageMin.y + style.WindowPadding.y);
        const ImVec2 max(min.x + width, min.y + textSize.y + pad.y * 2.0f);

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(imageMin, imageMax, true);
        drawList->AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(palette.panelBg), style.FrameRounding);
        drawList->AddText(ImVec2(min.x + pad.x, min.y + pad.y), ImGui::ColorConvertFloat4ToU32(palette.text), mark);
        drawList->PopClipRect();
    }

    ViewportTouchResult ViewportWidget::StepTouchCamera(const Rect& panel, float baseZoom, bool pressOnImage) {
        const ImGuiIO& io = ImGui::GetIO();
        ViewportTouchInput input;
        input.finger = {.down = io.MouseDown[0], .touch = true, .x = io.MousePos.x, .y = io.MousePos.y, .seconds = io.DeltaTime};
        input.fingerCount = _fingers.Count();
        input.first = _fingers.Position(0);
        input.second = _fingers.Position(1);
        input.enabled = true;
        input.pressOnImage = pressOnImage;
        input.oneFingerPans = !_documentMode.IsInForce();
        // Measured before this frame's gizmos run, so a press a handle takes is busy from the next frame on
        input.busy = _gizmos.IsDragging() || _colliderGizmos.IsDragging() || _uiGizmos.IsDragging();

        const ViewportTouchResult result = _touchCamera.Step(input);
        if (result.pan.x != 0.0f || result.pan.y != 0.0f) {
            _camera.PanBy(result.pan, baseZoom);
        }
        if (result.zoomFactor != 1.0f) {
            _camera.ZoomAt(result.zoomFactor, result.zoomAt, panel, baseZoom);
        }
        return result;
    }

    void ViewportWidget::ForwardMouse(const ViewportFrame& frame, ViewportInputMode inputMode, bool oneOffModifier, bool hovered, bool pressTaken, bool touchOwnsClick, bool touchTap) {
        const ImGuiIO& io = ImGui::GetIO();
        const bool dropsGameInput = CoreManager::GetPlaySession().DropsGameInput();

        // The editor's rule of the cursor (`BECore/Input/CLAUDE.md`, "Cursor capture")
        CursorCapture& cursor = CoreManager::GetCursorCapture();
        // ImGui's Escape is also the one of `imgui_key`, which sends no SDL event
        if (dropsGameInput || inputMode == ViewportInputMode::Edit || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            cursor.SetGranted(false);
        }
        // A finger has no Escape to give the cursor back with, so its tap grants nothing
        const bool grants = !dropsGameInput && inputMode == ViewportInputMode::Play && !oneOffModifier && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                            io.MouseSource != ImGuiMouseSource_TouchScreen && cursor.IsRequested() && !cursor.IsGranted();
        if (grants) {
            cursor.SetGranted(true);
        }
        const bool captured = cursor.IsInEffect();
        SetImGuiMouseTaken(captured);
        // The provider of the window events feeds the game while the cursor is captured, and the press that captures it is the viewport's
        if (grants || captured) {
            _pointer.PointAtNothing(CoreManager::GetUIInput());
            // ImGui takes a click with nothing under the pointer for one on the void, which would take the focus, and the keys with it, from the game
            ImGui::SetHoveredID(ImGui::GetID(kImageHitArea));
            return;
        }

        // A game that is paused or not running gets no mouse: a press that began before is released off the image, so nothing is clicked and
        // nothing stays held. An edit click is the editor's, so it still goes through
        if (dropsGameInput) {
            _pointer.Release(CoreManager::GetUIInput());
            if (ResolveTarget(inputMode, oneOffModifier) == ViewportInputTarget::Game) {
                return;
            }
        }

        // The scene lives in target pixels, the image on screen is `scale` times that
        ViewportPointerFrame pointer;
        const Vec2 position = frame.ToTarget(io.MousePos);
        pointer.x = position.x;
        pointer.y = position.y;
        pointer.deltaX = io.MouseDelta.x / frame.scale;
        pointer.deltaY = io.MouseDelta.y / frame.scale;
        pointer.moveX = io.MouseDelta.x;
        pointer.moveY = io.MouseDelta.y;
        pointer.hovered = hovered;
        for (int i = 0; i < kViewportButtonCount; ++i) {
            pointer.down[i] = io.MouseDown[i];
            pointer.clicked[i] = ImGui::IsMouseClicked(i);
            pointer.released[i] = ImGui::IsMouseReleased(i);
            pointer.clicks[i] = static_cast<uint8_t>(io.MouseClickedCount[i]);
        }
        pointer.wheelX = io.MouseWheelH;
        pointer.wheelY = io.MouseWheel;
        pointer.modifiers = SelectionModifiersOf(io.KeyCtrl, io.KeyShift);
        switch (io.MouseSource) {
            case ImGuiMouseSource_TouchScreen:
                pointer.source = ViewportPointerSource::Touch;
                break;
            case ImGuiMouseSource_Pen:
                pointer.source = ViewportPointerSource::Pen;
                break;
            default:
                break;
        }
        if (touchOwnsClick) {
            HoldBackTouchClick(pointer, touchTap);
        }

        // A press that a pan or a gizmo took gets an empty sink: the press is still followed to its release, but no node is picked under the handle
        ViewportPointer::EditClickSink sink;
        if (!pressTaken) {
            sink = [this, scale = frame.scale](const ViewportEditClickEvent& click) { SendEditClick(click, scale); };
        }
        _pointer.Forward(pointer, inputMode, oneOffModifier, CoreManager::GetUIInput(), sink);
    }

    void ViewportWidget::SendEditClick(const ViewportEditClickEvent& click, float scale) {
        const bool plain = click.button == ImGuiMouseButton_Left && click.modifiers == 0;
        const bool repeat = plain && RepeatsLastClick({click.x, click.y}, scale);
        if (plain) {
            _lastClickPoint = Vec2{click.x, click.y};
        }
        ViewportEditClickEvent::Emit(click.x, click.y, click.button, click.modifiers, repeat);
    }

    bool ViewportWidget::RepeatsLastClick(const Vec2& point, float scale) const {
        return _lastClickPoint && !IsBoxSelectDrag(_lastClickPoint->x, _lastClickPoint->y, point.x, point.y, kBoxSelectMinDrag / scale);
    }

}  // namespace BECore
