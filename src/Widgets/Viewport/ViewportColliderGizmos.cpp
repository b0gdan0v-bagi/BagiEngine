#include "ViewportColliderGizmos.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/ColliderComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr int kLeftButton = 0;
        constexpr ImU32 kColliderColor = IM_COL32(120, 240, 150, 255);
        constexpr float kColliderThickness = 1.5f;  // in screen units
        constexpr float kQuarterTurn = std::numbers::pi_v<float> * 0.5f;
        constexpr const char* kNothingSelectedNotice = "Select a node to edit its colliders";
        constexpr const char* kLockedNotice = "The node is locked: its colliders are not edited";
        constexpr const char* kGeneratedNotice = "Made at run time: a Save does not write it";
        constexpr const char* kNoHandlesNotice = "The node has no collider or rope with handles";

        /// The outlines, then every handle over them; @p highlighted is the handle under the pointer or being dragged, of the collider @p of
        void DrawColliders(const ViewportGizmoContext& context, Span<const ShownCollider> shown, const ColliderComponent* of, ColliderHandleId highlighted) {
            const ViewportFrame& frame = *context.frame;
            const ViewTransform& view = context.scene->GetViewTransform();
            const auto toScreen = [&](Vec2 point) { return SceneToScreen(frame, view, point); };
            const float unitsPerScreenPixel = UnitsPerScreenPixel(context);

            ImDrawList* const drawList = ImGui::GetWindowDrawList();
            drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
            for (const ShownCollider& collider : shown) {
                const ColliderOutline& outline = collider.outline;
                const float radius = outline.radius / unitsPerScreenPixel;
                switch (outline.kind) {
                    case ColliderOutlineKind::Box: {
                        Array<ImVec2, 4> corners;
                        for (size_t i = 0; i < corners.size(); ++i) {
                            corners[i] = toScreen(outline.corners[i]);
                        }
                        drawList->AddPolyline(corners.data(), static_cast<int>(corners.size()), kColliderColor, ImDrawFlags_Closed, kColliderThickness);
                        break;
                    }
                    case ColliderOutlineKind::Circle:
                        drawList->AddCircle(toScreen(outline.center1), radius, kColliderColor, 0, kColliderThickness);
                        break;
                    case ColliderOutlineKind::Capsule: {
                        const ImVec2 first = toScreen(outline.center1);
                        const ImVec2 second = toScreen(outline.center2);
                        const float heading = std::atan2(second.y - first.y, second.x - first.x);
                        // The two round ends; closing the path draws the sides
                        drawList->PathArcTo(second, radius, heading - kQuarterTurn, heading + kQuarterTurn);
                        drawList->PathArcTo(first, radius, heading + kQuarterTurn, heading + 3.0f * kQuarterTurn);
                        drawList->PathStroke(kColliderColor, ImDrawFlags_Closed, kColliderThickness);
                        break;
                    }
                }
            }
            for (const ShownCollider& collider : shown) {
                for (const ColliderHandle& handle : collider.outline.handles) {
                    DrawGizmoHandle(*drawList, toScreen(handle.position), collider.collider == of && handle.id == highlighted);
                }
            }
            drawList->PopClipRect();
        }

        /// The handles of the pins; @p highlighted is the end under the pointer or being dragged, of the rope @p of
        void DrawRopePins(const ViewportGizmoContext& context, Span<const ShownRopePin> shown, const RopeComponent* of, RopeEnd highlighted) {
            const ViewportFrame& frame = *context.frame;
            const ViewTransform& view = context.scene->GetViewTransform();
            ImDrawList* const drawList = ImGui::GetWindowDrawList();
            drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
            for (const ShownRopePin& pin : shown) {
                DrawGizmoHandle(*drawList, SceneToScreen(frame, view, pin.handle.position), pin.rope == of && pin.handle.end == highlighted);
            }
            drawList->PopClipRect();
        }

    }  // namespace

    void CollectColliderOutlines(const SceneNode& node, Vector<ShownCollider>& shown) {
        shown.clear();
        for (const auto& component : node.GetComponents()) {
            // Not Cast<>(), which knows only the exact class
            if (auto* const collider = dynamic_cast<ColliderComponent*>(component.Get())) {
                if (const Optional<ColliderOutline> outline = OutlineCollider(*collider)) {
                    shown.push_back({collider, *outline});
                }
            }
        }
    }

    Optional<ColliderHandlePick> PickColliderHandle(Span<const ShownCollider> shown, Vec2 point, float radius) {
        Optional<ColliderHandlePick> nearest;
        float best = radius * radius;
        for (const ShownCollider& collider : shown) {
            for (const ColliderHandle& handle : collider.outline.handles) {
                const Vec2 away = handle.position - point;
                const float distance = away.x * away.x + away.y * away.y;
                if (distance <= best) {
                    nearest = ColliderHandlePick{collider.collider, handle.id};
                    best = distance;
                }
            }
        }
        return nearest;
    }

    void CollectRopePins(const SceneNode& node, Vector<ShownRopePin>& shown, String& pathBuffer) {
        shown.clear();
        for (const auto& component : node.GetComponents()) {
            if (auto* const rope = dynamic_cast<RopeComponent*>(component.Get())) {
                for (const RopeHandle& handle : FindRopeHandles(*rope, pathBuffer)) {
                    shown.push_back({rope, handle});
                }
            }
        }
    }

    Optional<ShownRopePin> PickRopePin(Span<const ShownRopePin> shown, Vec2 point, float radius) {
        Optional<ShownRopePin> nearest;
        float best = radius * radius;
        for (const ShownRopePin& pin : shown) {
            const Vec2 away = pin.handle.position - point;
            const float distance = away.x * away.x + away.y * away.y;
            if (distance <= best) {
                nearest = pin;
                best = distance;
            }
        }
        return nearest;
    }

    void ViewportColliderGizmos::Draw(const ViewportGizmoContext& context, const SceneNode& node, const ColliderComponent* collider, ColliderHandleId handle, const RopeComponent* rope, RopeEnd end) {
        CollectColliderOutlines(node, _shown);
        DrawColliders(context, {_shown.data(), _shown.size()}, collider, handle);
        CollectRopePins(node, _pins, _pathBuffer);
        DrawRopePins(context, {_pins.data(), _pins.size()}, rope, end);
    }

    bool ViewportColliderGizmos::Update(const ViewportGizmoContext& context) {
        const bool chosen = context.settings.tool == Gizmo::Tool::Collider;
        _notice = {};
        if (!context.scene || !context.frame) {
            AbortDrag(context.scene);
            return false;
        }
        const ImGuiIO& io = ImGui::GetIO();

        if (_session.IsActive()) {
            if (!chosen || !context.editMode || !_session.CanContinue(context.scene) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                _session.Abort(context.scene);
                return false;
            }
            if (FollowPointer(_latch)) {
                _session.Update(*context.scene, ScenePointOf(context, io.MousePos), io.KeyShift);
            }
            if (!io.MouseDown[kLeftButton]) {
                _session.Finish(*context.scene);
            }
            if (_session.IsActive()) {
                Draw(context, *_dragNode, _session.GetCollider(), _session.GetHandle(), nullptr, RopeEnd::Start);
            }
            return false;
        }

        if (_ropeSession.IsActive()) {
            if (!chosen || !context.editMode || !_ropeSession.CanContinue(context.scene) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                _ropeSession.Abort(context.scene);
                return false;
            }
            if (FollowPointer(_latch)) {
                _ropeSession.Update(*context.scene, ScenePointOf(context, io.MousePos));
            }
            if (!io.MouseDown[kLeftButton]) {
                _ropeSession.Finish(*context.scene);
            }
            if (_ropeSession.IsActive()) {
                Draw(context, *_dragNode, nullptr, ColliderHandleId{}, _ropeSession.GetRope(), _ropeSession.GetEnd());
            }
            return false;
        }

        if (!chosen || !context.editMode) {
            return false;
        }
        SceneNode* const node = context.selection.empty() ? nullptr : context.selection.back();
        const char* notice = nullptr;
        if (node == nullptr) {
            notice = kNothingSelectedNotice;
        } else if (HierarchyModel::IsRefusedAsGenerated(*node)) {
            notice = kGeneratedNotice;
        } else if (node->HasEditorFlag(EditorFlags::Locked)) {
            notice = kLockedNotice;
        } else {
            CollectColliderOutlines(*node, _shown);
            CollectRopePins(*node, _pins, _pathBuffer);
            if (_shown.empty() && _pins.empty()) {
                notice = kNoHandlesNotice;
            }
        }
        // Drawn also while a pan or a UI element has the pointer, so the line does not blink
        if (notice != nullptr) {
            _notice = notice;
            DrawViewportNotice(*context.frame, notice, context.noticeRow);
            return false;
        }
        if (!context.enabled) {
            return false;
        }
        const Vec2 point = ScenePointOf(context, io.MousePos);
        const float reach = Gizmo::kHandleHitRadius * UnitsPerScreenPixel(context);
        const Optional<ShownRopePin> pin = context.hovered ? PickRopePin({_pins.data(), _pins.size()}, point, reach) : Optional<ShownRopePin>{};
        const Optional<ColliderHandlePick> hover = context.hovered && !pin ? PickColliderHandle({_shown.data(), _shown.size()}, point, reach) : Optional<ColliderHandlePick>{};
        DrawColliders(context, {_shown.data(), _shown.size()}, hover ? hover->collider : nullptr, hover ? hover->handle : ColliderHandleId{});
        DrawRopePins(context, {_pins.data(), _pins.size()}, pin ? pin->rope : nullptr, pin ? pin->handle.end : RopeEnd::Start);

        if ((!hover && !pin) || !ImGui::IsMouseClicked(kLeftButton)) {
            return false;
        }
        _dragNode = node;
        _latch.Press({io.MousePos.x, io.MousePos.y});
        if (pin) {
            return _ropeSession.Begin(*context.scene, *pin->rope, pin->handle.end, point);
        }
        const Gizmo::SnapSettings snap = Gizmo::WithSnapModifier(context.settings.snap, io.KeyCtrl);
        return _session.Begin(*context.scene, *hover->collider, hover->handle, point, snap.position ? snap.positionStep : 0.0f);
    }

    void ViewportColliderGizmos::AbortDrag(Scene* activeScene) {
        _session.Abort(activeScene);
        _ropeSession.Abort(activeScene);
    }

}  // namespace BECore
