#include "ViewportParticleGizmos.h"

#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0f;
        constexpr float kHalf = 0.5f;
        constexpr float kLineThickness = 1.0f;
        constexpr float kCrossArm = 6.0f;     // screen pixels: a point has no size in the scene
        constexpr float kExtentAlpha = 0.6f;  // the worst case is a hint, so it stays behind the other two

        Vec2 ConeEdge(const Vec2& apex, float degrees) {
            const float radians = degrees * kDegreesToRadians;
            return {apex.x + kEmitterConeLength * std::cos(radians), apex.y + kEmitterConeLength * std::sin(radians)};
        }

        ImVec2 ToScreen(const ViewTransform& view, const ViewportFrame& frame, const Vec2& point) {
            const Rect pixel = view.ToOutput(point.x, point.y, 0.0f, 0.0f);
            return frame.ToScreen({pixel.x, pixel.y});
        }

        void DrawRect(ImDrawList& drawList, const ViewTransform& view, const ViewportFrame& frame, const Rect& rect, ImU32 color) {
            const Array<ImVec2, 2> corners{ToScreen(view, frame, {rect.x, rect.y}), ToScreen(view, frame, {rect.x + rect.w, rect.y + rect.h})};
            drawList.AddRect(corners[0], corners[1], color, 0.0f, 0, kLineThickness);
        }

        void DrawOutline(ImDrawList& drawList, const ViewTransform& view, const ViewportFrame& frame, const EmitterOutline& outline) {
            const ImGuiPalette& palette = GetImGuiPalette();
            const ImU32 areaColor = ImGui::GetColorU32(palette.accent);
            ImVec4 extentColor = palette.textDisabled;
            extentColor.w *= kExtentAlpha;
            DrawRect(drawList, view, frame, outline.extent, ImGui::GetColorU32(extentColor));

            const ImVec2 center = ToScreen(view, frame, outline.center);
            switch (outline.shape) {
                case ParticleShape::Rect:
                    DrawRect(drawList, view, frame, outline.area, areaColor);
                    break;
                case ParticleShape::Circle: {
                    const ImVec2 edge = ToScreen(view, frame, {outline.center.x + outline.radius, outline.center.y});
                    drawList.AddCircle(center, edge.x - center.x, areaColor, 0, kLineThickness);
                    break;
                }
                case ParticleShape::Point:
                default:
                    drawList.AddLine({center.x - kCrossArm, center.y}, {center.x + kCrossArm, center.y}, areaColor, kLineThickness);
                    drawList.AddLine({center.x, center.y - kCrossArm}, {center.x, center.y + kCrossArm}, areaColor, kLineThickness);
                    break;
            }
            if (outline.hasCone) {
                const ImU32 coneColor = ImGui::GetColorU32(palette.warning);
                for (const Vec2& end : outline.coneEnds) {
                    drawList.AddLine(center, ToScreen(view, frame, end), coneColor, kLineThickness);
                }
            }
        }

    }  // namespace

    EmitterOutline BuildEmitterOutline(const ParticleEffect& effect, const Rect& area) {
        const ParticleEffect safe = effect.Sanitized();
        EmitterOutline outline;
        outline.shape = safe.shape;
        outline.area = area;
        outline.center = {area.x + area.w * kHalf, area.y + area.h * kHalf};
        if (safe.shape == ParticleShape::Circle) {
            outline.radius = safe.shapeRadius;
        }

        if (safe.spread < ParticleLimits::kFullCircle) {
            outline.hasCone = true;
            outline.coneEnds = {ConeEdge(outline.center, safe.direction - safe.spread * kHalf), ConeEdge(outline.center, safe.direction + safe.spread * kHalf)};
        }

        Rect born = area;
        if (safe.shape == ParticleShape::Circle) {
            born = {outline.center.x - outline.radius, outline.center.y - outline.radius, outline.radius * 2.0f, outline.radius * 2.0f};
        } else if (safe.shape == ParticleShape::Point) {
            born = {outline.center.x, outline.center.y, 0.0f, 0.0f};
        }
        const float life = safe.lifetimeMax;
        const float gravity = std::max(std::abs(safe.gravityX), std::abs(safe.gravityY));
        const float reach = safe.speedMax * life + kHalf * gravity * life * life + std::max(safe.size.from, safe.size.to) * (1.0f + safe.sizeJitter);
        outline.extent = {born.x - reach, born.y - reach, born.w + reach * 2.0f, born.h + reach * 2.0f};
        return outline;
    }

    void DrawEmitterOutlines(const Scene& scene, Span<SceneNode* const> nodes, const ViewportFrame& frame) {
        ImDrawList* drawList = nullptr;
        for (const SceneNode* const node : nodes) {
            const IntrusivePtr<ParticleEmitterComponent> emitter = node->GetComponent<ParticleEmitterComponent>();
            if (!emitter) {
                continue;
            }
            const Optional<NodeBox> box = FindNodeBox(*node);
            const EmitterOutline outline = BuildEmitterOutline(emitter->_effect, box ? box->GetUprightRect() : Rect());
            if (drawList == nullptr) {
                drawList = ImGui::GetWindowDrawList();
                drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
            }
            DrawOutline(*drawList, scene.GetViewTransform(), frame, outline);
        }
        if (drawList != nullptr) {
            drawList->PopClipRect();
        }
    }

}  // namespace BECore
