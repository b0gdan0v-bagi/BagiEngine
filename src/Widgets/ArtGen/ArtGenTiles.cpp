#include "ArtGenTiles.h"

#include <Widgets/ArtGen/Inbox/ArtInboxWaveform.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {

        // Squares behind a picture, so a transparent background (a cut-out sprite) shows as transparent
        constexpr float kCheckerCell = 10.0f;
        constexpr float kSelectedBorder = 3.0f;
        constexpr float kWaveformWidth = 220.0f;
        constexpr float kWaveformHeight = 40.0f;

    }  // namespace

    void DrawArtGenChecker(ImDrawList* drawList, ImVec2 origin, float size, ImU32 light, ImU32 dark) {
        drawList->AddRectFilled(origin, ImVec2(origin.x + size, origin.y + size), light);
        const int cells = static_cast<int>(size / kCheckerCell);
        for (int y = 0; y < cells; ++y) {
            for (int x = (y % 2); x < cells; x += 2) {
                const ImVec2 min(origin.x + static_cast<float>(x) * kCheckerCell, origin.y + static_cast<float>(y) * kCheckerCell);
                drawList->AddRectFilled(min, ImVec2(min.x + kCheckerCell, min.y + kCheckerCell), dark);
            }
        }
    }

    bool DrawArtGenPicture(ImDrawList* drawList, ImVec2 origin, float size, const ITexture* texture) {
        const auto& palette = GetImGuiPalette();
        const ImVec2 corner(origin.x + size, origin.y + size);
        if (texture == nullptr || texture->GetState() != ResourceState::Loaded) {
            drawList->AddRectFilled(origin, corner, ImGui::GetColorU32(palette.frameBg));
            return false;
        }
        const auto id = static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture->GetNativeHandle()));
        DrawArtGenChecker(drawList, origin, size, ImGui::GetColorU32(palette.panelBg), ImGui::GetColorU32(palette.frameBg));
        drawList->AddImage(id, origin, corner);
        return true;
    }

    void DrawArtGenPickFrame(ImDrawList* drawList, ImVec2 origin, ImVec2 size) {
        drawList->AddRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), ImGui::GetColorU32(GetImGuiPalette().accent), 0.0f, 0, kSelectedBorder);
    }

    bool DrawArtGenWaveRow(const Vector<float>& waveform, bool playing, bool selected) {
        const auto& palette = GetImGuiPalette();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size(kWaveformWidth, kWaveformHeight);
        const bool clicked = ImGui::InvisibleButton("##wave", size);
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImU32 waveColor = ImGui::GetColorU32(playing ? palette.accent : palette.text);
        DrawArtGenWaveform(drawList, origin, size, waveform, ImGui::GetColorU32(palette.frameBg), waveColor);
        if (selected) {
            DrawArtGenPickFrame(drawList, origin, size);
        }
        return clicked;
    }

}  // namespace BECore
