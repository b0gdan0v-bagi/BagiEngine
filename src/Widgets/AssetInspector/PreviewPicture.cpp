#include "PreviewPicture.h"

#include <BECore/Renderer/IRenderTarget.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kRadiansPerPixel = 0.01f;

    }  // namespace

    FitSize PlaceCentredPicture(float width, float height, float maxHeight, bool allowUpscale) {
        const float freeWidth = ImGui::GetContentRegionAvail().x;
        const FitSize fit = FitInside(width, height, freeWidth, maxHeight, allowUpscale);
        if (fit.w <= 0.0f || fit.h <= 0.0f) {
            return {};
        }
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (freeWidth - fit.w) * 0.5f);
        return fit;
    }

    Vec2 DrawPreviewPicture(const IRenderTarget& target, float maxHeight) {
        const FitSize fit = PlaceCentredPicture(static_cast<float>(target.GetWidth()), static_cast<float>(target.GetHeight()), maxHeight, false);
        if (fit.w <= 0.0f) {
            return {};
        }
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        // An item with an id, so a drag on the picture turns the view and never moves the window
        ImGui::InvisibleButton("##view", ImVec2(fit.w, fit.h));
        Vec2 turn;
        // Not in the frame of the press: its delta is the way the pointer came here, a whole jump for a touch
        if (ImGui::IsItemActive() && !ImGui::IsItemActivated()) {
            // The side under the pointer follows it
            const ImVec2 delta = ImGui::GetIO().MouseDelta;
            turn = {-delta.x * kRadiansPerPixel, delta.y * kRadiansPerPixel};
        }
        ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(target.GetImGuiTextureId())), corner, ImVec2(corner.x + fit.w, corner.y + fit.h));
        return turn;
    }

}  // namespace BECore
