#include "ViewportGizmos.h"

#include <BECore/Board/BoardPreview.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Events/SceneEvents.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/SceneEditor/InspectorNumbers.h>
#include <Widgets/SceneEditor/SceneSelection.h>
#include <Widgets/Viewport/ViewportDragScene.h>
#include <Widgets/Viewport/ViewportInput.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr int kLeftButton = 0;
        constexpr int kMiddleButton = 2;

        // The gizmo, in screen units (the geometry's sizes are in screen pixels too: GizmoGeometry.h)
        constexpr float kGizmoLineThickness = 2.0f;
        constexpr float kArrowHeadLength = 12.0f;
        constexpr float kArrowHeadHalfWidth = 5.0f;
        constexpr float kHandleDrawHalfSize = 4.5f;
        constexpr ImU32 kFreeColor = IM_COL32(235, 235, 235, 200);
        constexpr ImU32 kRingColor = IM_COL32(90, 170, 255, 255);
        constexpr ImU32 kHandleColor = IM_COL32(255, 255, 255, 255);
        constexpr ImU32 kScaleBoxColor = IM_COL32(255, 255, 255, 160);
        constexpr float kScaleBoxThickness = 1.0f;
        constexpr ImU32 kHandleOutlineColor = IM_COL32(0, 0, 0, 200);
        constexpr ImU32 kHighlightColor = IM_COL32(255, 220, 70, 255);
        constexpr float kRubberBandFillAlpha = 0.18f;
        constexpr float kRubberBandThickness = 1.0f;

        ImVec2 ToImVec(Vec2 point) {
            return {point.x, point.y};
        }

        ImVec2 Along(const ImVec2& origin, Vec2 direction, float length) {
            return {origin.x + direction.x * length, origin.y + direction.y * length};
        }

        /// True when @p map turns a clockwise turn into a counter-clockwise one
        bool IsMirroring(const Affine2D& map) {
            return map.axisX.x * map.axisY.y - map.axisY.x * map.axisX.y < 0.0f;
        }

        /// Where the pivot of the box is in the parent's box space, counted from the position: the point the node's own turn and scale leave in place
        Vec2 PivotOffset(const NodeGeometry& geometry) {
            return {geometry.pivot.x * geometry.size.x, geometry.pivot.y * geometry.size.y};
        }

        /// A node whose values are the scene's own: nothing above it moves them, and it is neither scaled nor turned off the Z axis
        bool StoresSceneValues(const TransformComponent& transform, const TransformComponent* above) {
            const Quat& rotation = transform.GetRotation();
            return above == nullptr && transform.GetScale2D() == Vec2{1.0f, 1.0f} && rotation.x == 0.0f && rotation.y == 0.0f;
        }

        /// Drops the nodes of @p nodes that stand below another one of them. The second half of the vector is the sorted copy they are looked up in, so a
        /// call that repeats allocates nothing
        void KeepOutermost(Vector<SceneNode*>& nodes) {
            const size_t count = nodes.size();
            if (count < 2) {
                return;
            }
            nodes.resize(count * 2);
            const auto sorted = nodes.begin() + count;
            eastl::copy(nodes.begin(), sorted, sorted);
            eastl::sort(sorted, nodes.end());
            size_t kept = 0;
            for (size_t i = 0; i < count; ++i) {
                SceneNode* const node = nodes[i];
                bool below = false;
                for (SceneNode* above = node->GetParent(); above != nullptr && !below; above = above->GetParent()) {
                    below = eastl::binary_search(sorted, nodes.end(), above);
                }
                if (!below) {
                    nodes[kept++] = node;
                }
            }
            nodes.resize(kept);
        }

        bool AllHaveTransforms(Span<SceneNode* const> nodes) {
            return eastl::all_of(nodes.begin(), nodes.end(), [](const SceneNode* node) { return node->GetComponent<TransformComponent>() != nullptr; });
        }

        void DrawArrow(ImDrawList& drawList, const ImVec2& origin, Vec2 direction, ImU32 color) {
            const Vec2 normal{-direction.y, direction.x};
            const ImVec2 tip = Along(origin, direction, Gizmo::kArrowLength);
            const ImVec2 neck = Along(origin, direction, Gizmo::kArrowLength - kArrowHeadLength);
            drawList.AddLine(origin, neck, color, kGizmoLineThickness);
            drawList.AddTriangleFilled(tip, Along(neck, normal, kArrowHeadHalfWidth), Along(neck, normal, -kArrowHeadHalfWidth), color);
        }

        // A pick in the viewport leaves the focus on the Scene Editor. The root window: a popup opened from the editor is its own
        bool IsSceneEditorFocused() {
            const ImGuiWindow* const focused = ImGui::GetCurrentContext()->NavWindow;
            return focused != nullptr && focused->RootWindow == ImGui::FindWindowByName(kSceneEditorWindowName);
        }

    }  // namespace

    Vec2 ScenePointOf(const ViewportGizmoContext& context, const ImVec2& screen) {
        const Vec2 output = context.frame->ToTarget(screen);
        return {context.scene->ScreenToSceneX(output.x), context.scene->ScreenToSceneY(output.y)};
    }

    float UnitsPerScreenPixel(const ViewportGizmoContext& context) {
        const float screenPerUnit = context.frame->scale * context.scene->GetViewTransform().scale;
        return screenPerUnit > 0.0f ? 1.0f / screenPerUnit : 1.0f;
    }

    ImVec2 SceneToScreen(const ViewportFrame& frame, const ViewTransform& view, Vec2 point) {
        const Rect output = view.ToOutput(point.x, point.y, 0.0f, 0.0f);
        return frame.ToScreen({output.x, output.y});
    }

    void DrawGizmoHandle(ImDrawList& drawList, const ImVec2& screen, bool highlighted) {
        const ImVec2 low{screen.x - kHandleDrawHalfSize, screen.y - kHandleDrawHalfSize};
        const ImVec2 high{screen.x + kHandleDrawHalfSize, screen.y + kHandleDrawHalfSize};
        drawList.AddRectFilled(low, high, highlighted ? kHighlightColor : kHandleColor);
        drawList.AddRect(low, high, kHandleOutlineColor);
    }

    ViewportFrame MakeViewportFrame(const ViewportCamera& camera, const ImVec2& panelMin, const ImVec2& panelSize, const ImVec2& targetSize, float baseZoom) {
        const Rect panel{panelMin.x, panelMin.y, panelSize.x, panelSize.y};
        const Vec2 origin = camera.ToScreen({0.0f, 0.0f}, panel, baseZoom);
        ViewportFrame frame;
        frame.imageMin = panelMin;
        frame.imageMax = {panelMin.x + panelSize.x, panelMin.y + panelSize.y};
        frame.scale = camera.Scale(baseZoom);
        frame.origin = ToImVec(origin);
        frame.end = {origin.x + targetSize.x * frame.scale, origin.y + targetSize.y * frame.scale};
        return frame;
    }

    Gizmo::Item ItemOf(const SceneNode& node) {
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return {};
        }
        const RectComponent* const rect = node.FindRect();
        const NodeBoxValues box = ReadNodeBox(*transform, rect);
        return {box.rect.x, box.rect.y, box.rect.w, box.rect.h, box.rotationDegrees, box.pivot.x, box.pivot.y, rect != nullptr && !box.flat};
    }

    NodeGeometry GeometryOf(const SceneNode& node) {
        const TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return {};
        }
        return {transform->GetPosition2D(), transform->GetRotation(), transform->GetRotationDegrees(), GetNodeSize(node).value_or(Vec2{}), GetNodePivot(node).value_or(Vec2{})};
    }

    void RestoreGeometry(SceneNode& node, const NodeGeometry& geometry) {
        TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return;
        }
        transform->SetPosition2D(geometry.position);
        if (transform->GetRotation() != geometry.rotation) {
            // The degrees first: the setter keeps them beside the quaternion it makes. One that degrees do not make is written as it is
            transform->SetRotationDegrees(geometry.degrees);
            if (transform->GetRotation() != geometry.rotation) {
                transform->SetRotation(geometry.rotation);
            }
        }
        SetNodeSize(node, geometry.size);
        SetNodePivot(node, geometry.pivot);
    }

    void ApplyItem(SceneNode& node, const Gizmo::Item& item) {
        TransformComponent* const transform = node.FindTransform();
        if (transform == nullptr) {
            return;
        }
        const Gizmo::Item current = ItemOf(node);
        if (item == current) {
            return;
        }
        // Only a drag that turns writes the turn: SetRotationDegrees() replaces a rotation off the Z axis, which the item's heading does not say
        const bool turns = item.rotation != current.rotation;
        const TransformComponent* const above = FindTransformAbove(node);
        if (StoresSceneValues(*transform, above)) {
            transform->SetPosition2D({item.x, item.y});
            if (turns) {
                transform->SetRotationDegrees(item.rotation);
            }
            SetNodeSize(node, {item.width, item.height});
            SetNodePivot(node, {item.pivotX, item.pivotY});
            return;
        }
        const Affine2D parentToScene = above != nullptr ? above->GetWorld2D() : Affine2D::Identity();
        const Optional<Affine2D> sceneToParent = parentToScene.Inverse();
        if (!sceneToParent) {
            return;
        }
        const TransformPlacement place = transform->GetWorldPlacement();
        const NodeGeometry stored = GeometryOf(node);
        NodeGeometry next = stored;
        if (node.FindRect() != nullptr) {
            if (item.width != current.width && place.scale.x != 0.0f) {
                next.size.x = item.width / place.scale.x;
            }
            if (item.height != current.height && place.scale.y != 0.0f) {
                next.size.y = item.height / place.scale.y;
            }
            if (item.pivotX != current.pivotX) {
                next.pivot.x = place.flipX ? 1.0f - item.pivotX : item.pivotX;
            }
            if (item.pivotY != current.pivotY) {
                next.pivot.y = place.flipY ? 1.0f - item.pivotY : item.pivotY;
            }
        }
        // The pivot is the one point whose place in the scene the node's own turn and scale have no part in
        const Vec2 moved = sceneToParent->TransformDirection(Gizmo::PivotPoint(item) - Gizmo::PivotPoint(current));
        transform->SetPosition2D(stored.position + moved - (PivotOffset(next) - PivotOffset(stored)));
        if (turns) {
            const float sweep = Gizmo::NormalizeAngle(item.rotation - current.rotation);
            transform->SetRotationDegrees(Gizmo::NormalizeAngle(stored.degrees + (IsMirroring(parentToScene) ? -sweep : sweep)));
        }
        SetNodeSize(node, next.size);
        SetNodePivot(node, next.pivot);
    }

    bool IsMovable(const SceneNode& node) {
        return !HierarchyModel::IsRefusedAsGenerated(node) && !node.HasEditorFlag(EditorFlags::Locked) && node.GetComponent<TransformComponent>() &&
               (node.FindRect() != nullptr || !HasSpatialComponent(node));
    }

    void CollectMovable(Span<SceneNode* const> live, Vector<SceneNode*>& nodes, Vector<Gizmo::Item>& items) {
        nodes.clear();
        items.clear();
        for (SceneNode* const node : live) {
            if (IsMovable(*node)) {
                nodes.push_back(node);
            }
        }
        KeepOutermost(nodes);
        for (const SceneNode* const node : nodes) {
            items.push_back(ItemOf(*node));
        }
    }

    bool WriteItems(Span<SceneNode* const> nodes, Span<const Gizmo::Item> items) {
        if (nodes.size() != items.size() || !AllHaveTransforms(nodes)) {
            return false;
        }
        for (size_t i = 0; i < nodes.size(); ++i) {
            ApplyItem(*nodes[i], items[i]);
        }
        return true;
    }

    bool SelectionBounds(Scene& scene, Span<SceneNode* const> live, Rect& bounds) {
        Vec2 low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        Vec2 high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
        bool any = false;
        for (const SceneNode* const node : live) {
            const ScenePick::Outlines outlines = ScenePick::SelectionOutlines(scene, *node);
            for (size_t i = 0; i < outlines.count; ++i) {
                for (const Vec2& corner : outlines.quads[i]) {
                    low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
                    high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
                    any = true;
                }
            }
        }
        if (any) {
            bounds = {low.x, low.y, high.x - low.x, high.y - low.y};
        }
        return any;
    }

    bool ViewportKeyPressed(ImGuiKey key) {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.WantTextInput || io.KeyCtrl || io.KeyAlt || io.KeyShift || io.KeySuper) {
            return false;
        }
        if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows) && !IsSceneEditorFocused()) {
            return false;
        }
        return ImGui::IsKeyPressed(key, false);
    }

    bool DeleteKeyPressed() {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.WantTextInput || io.KeyCtrl || io.KeyAlt || io.KeyShift || io.KeySuper || io.MouseDown[kLeftButton]) {
            return false;
        }
        return ImGui::IsKeyPressed(ImGuiKey_Delete, false) || ImGui::IsKeyPressed(ImGuiKey_Backspace, false);
    }

    void DrawViewportNotice(const ViewportFrame& frame, const char* text, int row) {
        const ImGuiPalette& palette = GetImGuiPalette();
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImVec2 textSize = ImGui::CalcTextSize(text);
        const ImVec2 pad = style.FramePadding;
        const float height = textSize.y + pad.y * 2.0f;
        const float bottom = frame.imageMax.y - style.WindowPadding.y - static_cast<float>(row) * (height + style.ItemSpacing.y);
        const ImVec2 min(frame.imageMin.x + style.WindowPadding.x, bottom - height);
        const ImVec2 max(min.x + textSize.x + pad.x * 2.0f, bottom);

        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
        drawList->AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(palette.panelBg), style.FrameRounding);
        drawList->AddText({min.x + pad.x, min.y + pad.y}, ImGui::ColorConvertFloat4ToU32(palette.textDisabled), text);
        drawList->PopClipRect();
    }

    bool FollowPointer(ViewportDragLatch& latch) {
        const ImGuiIO& io = ImGui::GetIO();
        return ImGui::IsMousePosValid() && latch.Follow({io.MousePos.x, io.MousePos.y});
    }

    bool ViewportCameraInput::Update(ViewportCamera& camera, const Rect& panel, float baseZoom, bool hovered, bool enabled, bool wheelTaken) {
        const ImGuiIO& io = ImGui::GetIO();
        if (_panning && (!enabled || !io.MouseDown[_button])) {
            _panning = false;
        }
        if (_panning) {
            camera.PanBy({io.MouseDelta.x, io.MouseDelta.y}, baseZoom);
            return false;
        }
        if (!enabled || !hovered) {
            return false;
        }
        if (ImGui::IsMouseClicked(kMiddleButton)) {
            _panning = true;
            _button = kMiddleButton;
            return true;
        }
        if (ImGui::IsMouseClicked(kLeftButton) && ImGui::IsKeyDown(ImGuiKey_Space)) {
            _panning = true;
            _button = kLeftButton;
            return true;
        }
        if (!wheelTaken && io.MouseWheel != 0.0f) {
            camera.ZoomAt(ViewportCamera::WheelFactor(io.MouseWheel), {io.MousePos.x, io.MousePos.y}, panel, baseZoom);
        }
        return false;
    }

    GizmoEditSession::GizmoEditSession() {
        Subscribe<SceneEvents::SceneStructureEditedEvent, &GizmoEditSession::OnSceneStructureEdited>(this);
        Subscribe<SceneEvents::SceneNodeRemovingEvent, &GizmoEditSession::OnSceneNodeRemoving>(this);
        Subscribe<SceneEvents::SceneComponentRemovingEvent, &GizmoEditSession::OnSceneComponentRemoving>(this);
        Subscribe<ScenesWillRestoreEvent, &GizmoEditSession::OnScenesWillRestore>(this);
        Subscribe<ScenesWillCaptureEvent, &GizmoEditSession::OnScenesWillCapture>(this);
        Subscribe<ViewportDragsHeldBackEvent, &GizmoEditSession::OnDragsHeldBack>(this);
    }

    void GizmoEditSession::OnDragsHeldBack(const ViewportDragsHeldBackEvent& event) {
        _heldBack = event.scene;
    }

    void GizmoEditSession::OnScenesWillCapture() {
        Abort(CoreManager::FindActiveScene());
    }

    void GizmoEditSession::OnScenesWillRestore() {
        Abort(CoreManager::FindActiveScene());
        _scene = nullptr;
        _nodes.clear();
        _edits.clear();
        _alive.clear();
        _missing.clear();
    }

    void GizmoEditSession::OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& /*event*/) {
        if (!_drag.IsActive()) {
            return;
        }
        Scene* const active = CoreManager::FindActiveScene();
        // Asked now: by the next frame a new node may have the address of one the drag lost
        if (active == nullptr || active != _scene || !ConfirmNodes(*active)) {
            Abort(active);
        }
    }

    void GizmoEditSession::OnSceneNodeRemoving(const SceneEvents::SceneNodeRemovingEvent& event) {
        if (!_drag.IsActive() || event.scene != _scene) {
            return;
        }
        // Looked for below the leaving node, so that no pointer of the drag is read
        const bool leaves = eastl::any_of(_nodes.begin(), _nodes.end(), [&event](const SceneNode* node) { return HierarchyModel::ContainsNode(*event.node, node); });
        if (leaves) {
            Abort(CoreManager::FindActiveScene());
        }
    }

    void GizmoEditSession::OnSceneComponentRemoving(const SceneEvents::SceneComponentRemovingEvent& event) {
        // The pointers are compared only, and the node of the event is one in the tree
        if (!_drag.IsActive() || event.scene != _scene || eastl::find(_nodes.begin(), _nodes.end(), event.node) == _nodes.end()) {
            return;
        }
        if (event.component == event.node->FindTransform() || event.component == event.node->FindRect()) {
            Abort(CoreManager::FindActiveScene());
        }
    }

    bool GizmoEditSession::Begin(Scene& scene, Span<SceneNode* const> nodes, Span<const Gizmo::Item> items, Gizmo::Tool tool, Gizmo::Space space, Gizmo::Handle handle, Vec2 point,
                                 const Gizmo::SnapSettings& snap) {
        if (nodes.size() != items.size()) {
            return false;
        }
        _drag.Begin(tool, space, handle, items, point, snap);
        if (!_drag.IsActive()) {
            return false;
        }
        _scene = &scene;
        _handle = handle;
        _nodes.assign(nodes.begin(), nodes.end());
        _confirmed = false;
        _edits.clear();
        for (size_t i = 0; i < nodes.size(); ++i) {
            const NodeGeometry stored = GeometryOf(*nodes[i]);
            _edits.push_back({nodes[i], items[i], items[i], stored, stored});
        }
        Emit(NodeTransformEditPhase::Begin);
        return true;
    }

    bool GizmoEditSession::ConfirmNodes(Scene& scene) {
        HierarchyModel::ResolveLive(scene.GetRootNode(), {_nodes.data(), _nodes.size()}, _alive, _missing);
        // A node that lost its TransformComponent has nothing to write to, so the drag ends as it does for a dead node
        return _alive.size() == _nodes.size() && AllHaveTransforms({_nodes.data(), _nodes.size()});
    }

    bool GizmoEditSession::CanContinue(Scene* activeScene) {
        _confirmed = activeScene != nullptr && activeScene == _scene && ConfirmNodes(*activeScene);
        return _confirmed;
    }

    void GizmoEditSession::Update(Scene& scene, Vec2 point, bool snapModifier, bool keepAspect) {
        if (!_drag.IsActive()) {
            return;
        }
        const Span<const Gizmo::Item> result = _drag.Update(point, snapModifier, keepAspect);
        bool changed = false;
        for (size_t i = 0; i < _edits.size() && i < result.size(); ++i) {
            if (!(_edits[i].after == result[i])) {
                changed = true;
                break;
            }
        }
        // Nothing is recorded or told when the write fails, so a Commit never carries values the nodes did not get
        const bool alive = changed && (_confirmed || ConfirmNodes(scene));
        _confirmed = false;
        if (!alive || !AllHaveTransforms({_nodes.data(), _nodes.size()})) {
            return;
        }
        // From the press again, so that what goes through the map of a parent never builds on what it rounded the last time
        for (const NodeTransformEdit& edit : _edits) {
            RestoreGeometry(*edit.node, edit.storedBefore);
        }
        if (WriteItems({_nodes.data(), _nodes.size()}, result)) {
            for (size_t i = 0; i < _edits.size() && i < result.size(); ++i) {
                _edits[i].after = result[i];
                _edits[i].storedAfter = GeometryOf(*_edits[i].node);
            }
            Emit(NodeTransformEditPhase::Change);
        }
    }

    void GizmoEditSession::Finish(Scene& scene) {
        if (!_drag.IsActive()) {
            return;
        }
        _confirmed = false;
        const bool moved = eastl::any_of(_edits.begin(), _edits.end(), [](const NodeTransformEdit& edit) { return !(edit.storedBefore == edit.storedAfter); });
        if (moved) {
            _drag.End();
            _handle = Gizmo::Handle::None;
            Emit(NodeTransformEditPhase::Commit);
        } else {
            Abort(&scene);
        }
    }

    void GizmoEditSession::Abort(Scene* activeScene) {
        if (!_drag.IsActive()) {
            return;
        }
        _drag.Cancel();
        _handle = Gizmo::Handle::None;
        // Only nodes still in the tree of the scene of the drag are written to or told; a scene that is no longer loaded has nothing left to give back
        Scene* const scene = FindDragScene(activeScene, _scene);
        const bool givenBack = _heldBack == _scene;
        size_t kept = 0;
        for (const NodeTransformEdit& edit : _edits) {
            if (scene != nullptr && HierarchyModel::FindNode(scene->GetRootNode(), edit.node)) {
                if (!givenBack) {
                    RestoreGeometry(*edit.node, edit.storedBefore);
                }
                _edits[kept++] = edit;
            }
        }
        _edits.resize(kept);
        Emit(NodeTransformEditPhase::Cancel);
    }

    void GizmoEditSession::Emit(NodeTransformEditPhase phase) const {
        NodeTransformEditEvent::Emit(phase, _scene, Span<const NodeTransformEdit>(_edits.data(), _edits.size()));
    }

    void ViewportGizmos::ReadKeys(IViewportToolbar& toolbar) const {
        if (_session.IsActive()) {
            return;  // the tool and the space of a drag in progress do not change under it
        }
        if (ViewportKeyPressed(ImGuiKey_W)) {
            toolbar.SetTool(Gizmo::Tool::Translate);
        } else if (ViewportKeyPressed(ImGuiKey_E)) {
            toolbar.SetTool(Gizmo::Tool::Rotate);
        } else if (ViewportKeyPressed(ImGuiKey_R)) {
            toolbar.SetTool(Gizmo::Tool::Scale);
        } else if (ViewportKeyPressed(ImGuiKey_C)) {
            toolbar.SetTool(Gizmo::Tool::Collider);
        } else if (ViewportKeyPressed(ImGuiKey_X)) {
            toolbar.ToggleSpace();
        }
    }

    bool ViewportGizmos::Update(const ViewportGizmoContext& context) {
        _hover = Gizmo::Handle::None;
        _stillClick.reset();
        if (!context.scene || !context.frame) {
            AbortDrag(context.scene);
            return false;
        }
        if (_session.IsActive()) {
            StepDrag(context);
            return false;
        }

        bool tookPress = false;
        if (context.enabled) {
            const ImGuiIO& io = ImGui::GetIO();
            CollectMovable(context.selection, _nodes, _items);
            if (!_items.empty()) {
                const Vec2 point = ScenePointOf(context, io.MousePos);
                const float unitsPerScreenPixel = UnitsPerScreenPixel(context);
                const Gizmo::Frame gizmoFrame = Gizmo::MakeFrame({_items.data(), _items.size()}, context.settings.space);
                if (context.hovered) {
                    _hover = Gizmo::HitTest(gizmoFrame, context.settings.tool, point, unitsPerScreenPixel);
                }
                Draw(context, gizmoFrame, unitsPerScreenPixel);

                if (_hover != Gizmo::Handle::None && ImGui::IsMouseClicked(kLeftButton)) {
                    if (!_session.Begin(*context.scene, {_nodes.data(), _nodes.size()}, {_items.data(), _items.size()}, context.settings.tool, context.settings.space, _hover, point,
                                        context.settings.snap)) {
                        return false;
                    }
                    // The handles sit where the click before was, so a press on one that never moves is still that click again
                    const bool owesClick = context.directPointer && context.repeat && !io.KeyCtrl && !io.KeyShift;
                    _press = Press{.scene = context.scene, .owesClick = owesClick, .target = context.frame->ToTarget(io.MousePos)};
                    _latch.Press({io.MousePos.x, io.MousePos.y});
                    return true;
                }
            }
            tookPress = PressBody(context);
        }
        StepPress(context);
        return tookPress;
    }

    bool ViewportGizmos::PressBody(const ViewportGizmoContext& context) {
        const ImGuiIO& io = ImGui::GetIO();
        if (!context.directPointer || !context.hovered || context.settings.tool != Gizmo::Tool::Translate || io.KeyCtrl || io.KeyShift || !ImGui::IsMouseClicked(kLeftButton)) {
            return false;
        }
        const Vec2 target = context.frame->ToTarget(io.MousePos);
        const auto [grabbed, onSelection] = FindGrabbed(context, target);
        if (grabbed == nullptr) {
            return false;
        }
        _press = Press{.scene = context.scene, .node = grabbed->GetRuntimeId(), .owesClick = onSelection, .target = target, .point = ScenePointOf(context, io.MousePos), .settings = context.settings};
        _latch.Press({io.MousePos.x, io.MousePos.y});
        return onSelection;
    }

    Pair<const SceneNode*, bool> ViewportGizmos::FindGrabbed(const ViewportGizmoContext& context, Vec2 press) {
        ScenePick::PickStack(*context.scene, press.x, press.y, _hits);
        // A preview item stands for its zone, as for a click
        for (ScenePick::Hit& hit : _hits) {
            if (SceneNode* const zone = FindPreviewZoneNode(*hit.node)) {
                hit = {.node = zone};
            }
        }
        const auto canDrag = [](const ScenePick::Hit& hit) { return hit.element == nullptr && IsMovable(*hit.node); };
        // A node that a repeated click reached lies under others: it is what is dragged, not the one over it
        if (context.repeat && !context.selection.empty()) {
            const SceneNode* const primary = context.selection.back();
            const auto found = eastl::find_if(_hits.begin(), _hits.end(), [primary](const ScenePick::Hit& hit) { return hit.node == primary; });
            if (found != _hits.end() && canDrag(*found)) {
                return {primary, true};
            }
        }
        if (_hits.empty() || !canDrag(_hits.front())) {
            return {nullptr, false};
        }
        const SceneNode* const top = _hits.front().node;
        return {top, eastl::find(context.selection.begin(), context.selection.end(), top) != context.selection.end()};
    }

    void ViewportGizmos::StepPress(const ViewportGizmoContext& context) {
        if (!_press) {
            return;
        }
        // No drag is going, so one that began from this press was called off and owes nothing
        if (_press->node == 0) {
            _press.reset();
            return;
        }
        if (!context.editMode || context.scene != _press->scene || !ImGui::IsMousePosValid() || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            _press.reset();
            return;
        }
        // The button and not the image's ActiveId, which the Scene Editor takes away when a pick gives it the focus
        const ImGuiIO& io = ImGui::GetIO();
        const bool moved = FollowPointer(_latch);
        const uint64_t id = _press->node;
        if (moved && eastl::any_of(context.selection.begin(), context.selection.end(), [id](const SceneNode* node) { return node->GetRuntimeId() == id; })) {
            CollectMovable(context.selection, _nodes, _items);
            if (_session.Begin(*context.scene, {_nodes.data(), _nodes.size()}, {_items.data(), _items.size()}, Gizmo::Tool::Translate, _press->settings.space, Gizmo::Handle::Free, _press->point,
                               _press->settings.snap)) {
                _press->node = 0;  // the drag is the session's now
                StepDrag(context);
            } else {
                _press.reset();
            }
            return;
        }
        if (!io.MouseDown[kLeftButton]) {
            if (!moved && _press->owesClick) {
                _stillClick = _press->target;
            }
            _press.reset();
        }
    }

    void ViewportGizmos::StepDrag(const ViewportGizmoContext& context) {
        const ImGuiIO& io = ImGui::GetIO();
        if (!context.editMode || !_session.CanContinue(context.scene) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            AbortDrag(context.scene);
            return;
        }
        if (FollowPointer(_latch)) {
            _session.Update(*context.scene, ScenePointOf(context, io.MousePos), io.KeyCtrl, io.KeyShift);
        }
        if (!io.MouseDown[kLeftButton]) {
            // A button that reads up with no pointer is no release by the person, so it is no click
            if (ImGui::IsMousePosValid() && !_latch.IsOpen() && _press && _press->owesClick) {
                _stillClick = _press->target;
            }
            _press.reset();
            _session.Finish(*context.scene);
        }
        if (_session.IsActive()) {
            Draw(context, Gizmo::MakeFrame(_session.Current(), context.settings.space), UnitsPerScreenPixel(context));
        }
    }

    void ViewportGizmos::AbortDrag(Scene* activeScene) {
        _press.reset();
        _stillClick.reset();
        _session.Abort(activeScene);
    }

    void ViewportGizmos::Draw(const ViewportGizmoContext& context, const Gizmo::Frame& gizmoFrame, float unitsPerScreenPixel) const {
        const ViewportFrame& frame = *context.frame;
        const ViewTransform& view = context.scene->GetViewTransform();
        const Gizmo::Handle shown = _session.IsActive() ? _session.GetHandle() : _hover;
        const auto colorOf = [shown](Gizmo::Handle handle, ImU32 color) { return shown == handle ? kHighlightColor : color; };
        const auto toScreen = [&](Vec2 point) { return SceneToScreen(frame, view, point); };

        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
        const ImVec2 origin = toScreen(gizmoFrame.origin);
        switch (context.settings.tool) {
            case Gizmo::Tool::Translate: {
                const Vec2 axisX = Gizmo::AxisX(gizmoFrame);
                const Vec2 axisY = Gizmo::AxisY(gizmoFrame);
                DrawArrow(*drawList, origin, axisX, colorOf(Gizmo::Handle::AxisX, ImGui::ColorConvertFloat4ToU32(GetImGuiPalette().axisX)));
                DrawArrow(*drawList, origin, axisY, colorOf(Gizmo::Handle::AxisY, ImGui::ColorConvertFloat4ToU32(GetImGuiPalette().axisY)));
                const Vec2 halfX = axisX * Gizmo::kCenterHalfSize;
                const Vec2 halfY = axisY * Gizmo::kCenterHalfSize;
                const ImVec2 corners[] = {{origin.x - halfX.x - halfY.x, origin.y - halfX.y - halfY.y},
                                          {origin.x + halfX.x - halfY.x, origin.y + halfX.y - halfY.y},
                                          {origin.x + halfX.x + halfY.x, origin.y + halfX.y + halfY.y},
                                          {origin.x - halfX.x + halfY.x, origin.y - halfX.y + halfY.y}};
                drawList->AddConvexPolyFilled(corners, static_cast<int>(std::size(corners)), colorOf(Gizmo::Handle::Free, kFreeColor));
                break;
            }
            case Gizmo::Tool::Rotate: {
                drawList->AddCircle(origin, Gizmo::kRingRadius, colorOf(Gizmo::Handle::Ring, kRingColor), 0, kGizmoLineThickness);
                if (_session.IsActive()) {
                    drawList->AddLine(origin, ImGui::GetIO().MousePos, kHighlightColor, kGizmoLineThickness);
                }
                break;
            }
            case Gizmo::Tool::Scale: {
                ImVec2 box[Gizmo::Quad{}.size()];
                for (size_t corner = 0; corner < std::size(box); ++corner) {
                    box[corner] = toScreen(gizmoFrame.box[corner]);
                }
                drawList->AddPolyline(box, static_cast<int>(std::size(box)), kScaleBoxColor, ImDrawFlags_Closed, kScaleBoxThickness);
                const size_t lastHandle = gizmoFrame.isGroup ? static_cast<size_t>(Gizmo::Handle::Corner3) : static_cast<size_t>(Gizmo::Handle::Edge3);
                for (size_t index = static_cast<size_t>(Gizmo::Handle::Corner0); index <= lastHandle; ++index) {
                    const auto handle = static_cast<Gizmo::Handle>(index);
                    DrawGizmoHandle(*drawList, toScreen(Gizmo::HandlePosition(gizmoFrame, handle, unitsPerScreenPixel)), shown == handle);
                }
                break;
            }
            case Gizmo::Tool::Collider:
                break;
        }
        drawList->PopClipRect();
    }

    void ViewportBoxSelect::Update(const ViewportFrame& frame, Scene* scene, bool enabled, bool hovered, bool pressTaken) {
        const ImGuiIO& io = ImGui::GetIO();
        if (_active) {
            if (!enabled || !ImGui::IsMousePosValid() || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                _active = false;
                return;
            }
            const bool isBox = IsBoxSelectDrag(_startScreen.x, _startScreen.y, io.MousePos.x, io.MousePos.y);
            if (!io.MouseDown[kLeftButton]) {
                _active = false;
                if (isBox) {
                    const Vec2 end = frame.ToTarget(io.MousePos);
                    ViewportBoxSelectEvent::Emit(_startTarget.x, _startTarget.y, end.x, end.y, SelectionModifiersOf(io.KeyCtrl, io.KeyShift));
                }
                return;
            }
            if (isBox) {
                const ImGuiPalette& palette = GetImGuiPalette();
                ImVec4 fill = palette.accent;
                fill.w = kRubberBandFillAlpha;
                ImDrawList* const drawList = ImGui::GetWindowDrawList();
                drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
                drawList->AddRectFilled(_startScreen, io.MousePos, ImGui::ColorConvertFloat4ToU32(fill));
                drawList->AddRect(_startScreen, io.MousePos, ImGui::ColorConvertFloat4ToU32(palette.accent), 0.0f, 0, kRubberBandThickness);
                drawList->PopClipRect();
            }
            return;
        }
        if (!enabled || !hovered || pressTaken || !scene || !ImGui::IsMouseClicked(kLeftButton)) {
            return;
        }
        // Only a press on empty ground starts a band: a press on a node is a click on it
        const Vec2 target = frame.ToTarget(io.MousePos);
        if (ScenePick::PickAt(*scene, target.x, target.y).node == nullptr) {
            _active = true;
            _startScreen = io.MousePos;
            _startTarget = target;
        }
    }

}  // namespace BECore
