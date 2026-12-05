#include "ViewportZoneGizmos.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kOutlineThickness = 1.0f;
        constexpr float kFirstSlotThickness = 2.0f;
        constexpr float kFirstSlotFillAlpha = 0.25f;  // so the picture under the mark still reads

        void DrawQuad(ImDrawList& drawList, const ViewportFrame& frame, const ViewTransform& view, const BoardOutlineQuad& quad) {
            Array<ImVec2, 4> corners;
            for (size_t i = 0; i < corners.size(); ++i) {
                const Rect pixel = view.ToOutput(quad.corners[i].x, quad.corners[i].y, 0.0f, 0.0f);
                corners[i] = frame.ToScreen({pixel.x, pixel.y});
            }
            const ImGuiPalette& palette = GetImGuiPalette();
            ImVec4 color = palette.accent;
            float thickness = kOutlineThickness;
            if (quad.kind == BoardOutlineKind::Area) {
                color = palette.textDisabled;
            } else if (quad.kind == BoardOutlineKind::FirstSlot) {
                color = palette.warning;
                thickness = kFirstSlotThickness;
                ImVec4 fill = color;
                fill.w *= kFirstSlotFillAlpha;
                drawList.AddConvexPolyFilled(corners.data(), static_cast<int>(corners.size()), ImGui::GetColorU32(fill));
            }
            drawList.AddPolyline(corners.data(), static_cast<int>(corners.size()), ImGui::GetColorU32(color), ImDrawFlags_Closed, thickness);
        }

    }  // namespace

    void ViewportZoneGizmos::Draw(const Scene& scene, Span<SceneNode* const> nodes, const ViewportFrame& frame) {
        _quads.clear();
        for (const SceneNode* const node : nodes) {
            AppendBoardOutlines(*node, _zones, _quads);
        }
        if (_quads.empty()) {
            return;
        }
        ImDrawList* const drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(frame.imageMin, frame.imageMax, true);
        for (const BoardOutlineQuad& quad : _quads) {
            DrawQuad(*drawList, frame, scene.GetViewTransform(), quad);
        }
        drawList->PopClipRect();
    }

}  // namespace BECore
