#include "ViewportColliderGizmos.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Physics/Components/ColliderComponent.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr int kLeftButton = 0;
        constexpr ImU32 kColliderColor = IM_COL32(120, 240, 150, 255);
        constexpr float kColliderThickness = 1.5f;  // in screen units
        constexpr float kQuarterTurn = std::numbers::pi_v<float> * 0.5f;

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

    bool ViewportColliderGizmos::Update(const ViewportGizmoContext& context) {
        const bool chosen = context.settings.tool == Gizmo::Tool::Collider;
        if (!context.scene || !context.frame) {
            _session.Abort(context.scene);
            return false;
        }
        const ImGuiIO& io = ImGui::GetIO();

        if (_session.IsActive()) {
            if (!chosen || !context.editMode || !_session.CanContinue(context.scene) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                _session.Abort(context.scene);
                return false;
            }
            _session.Update(*context.scene, ScenePointOf(context, io.MousePos), io.KeyShift);
            if (!io.MouseDown[kLeftButton]) {
                _session.Finish(*context.scene);
            }
            if (_session.IsActive()) {
                CollectColliderOutlines(*_dragNode, _shown);
                DrawColliders(context, {_shown.data(), _shown.size()}, _session.GetCollider(), _session.GetHandle());
            }
            return false;
        }

        if (!chosen || !context.enabled || context.selection.empty() || context.selection.back()->HasEditorFlag(EditorFlags::Locked)) {
            return false;
        }
        SceneNode* const node = context.selection.back();
        CollectColliderOutlines(*node, _shown);
        const Vec2 point = ScenePointOf(context, io.MousePos);
        const Optional<ColliderHandlePick> hover =
            context.hovered ? PickColliderHandle({_shown.data(), _shown.size()}, point, Gizmo::kHandleHitRadius * UnitsPerScreenPixel(context)) : Optional<ColliderHandlePick>{};
        DrawColliders(context, {_shown.data(), _shown.size()}, hover ? hover->collider : nullptr, hover ? hover->handle : ColliderHandleId{});

        if (!hover || !ImGui::IsMouseClicked(kLeftButton)) {
            return false;
        }
        const Gizmo::SnapSettings snap = Gizmo::WithSnapModifier(context.settings.snap, io.KeyCtrl);
        _dragNode = node;
        return _session.Begin(*context.scene, *hover->collider, hover->handle, point, snap.position ? snap.positionStep : 0.0f);
    }

    void ViewportColliderGizmos::AbortDrag(Scene* activeScene) {
        _session.Abort(activeScene);
    }

}  // namespace BECore
