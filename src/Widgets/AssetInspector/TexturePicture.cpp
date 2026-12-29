#include "TexturePicture.h"

#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/TextureEditor/SpriteLibraryPanel.h>
#include <Widgets/TextureEditor/SpriteLibraryView.h>

namespace BECore {

    ImTextureID ToImTextureId(const ITexture& texture) {
        return static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture.GetNativeHandle()));
    }

    ImTextureID ToImTextureId(const IRenderTarget& target) {
        return static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(target.GetImGuiTextureId()));
    }

    void DrawTextureInSquare(ImDrawList& drawList, const ITexture& texture, const Rect& srcRect, ImVec2 min, float side, float checkerCell) {
        const ImGuiPalette& palette = GetImGuiPalette();
        const ImVec2 max(min.x + side, min.y + side);
        DrawCheckerRect(&drawList, min, max, ImGui::GetColorU32(palette.panelBg), ImGui::GetColorU32(palette.frameBg), checkerCell);
        const ThumbnailUv uv = ComputeThumbnailUv(srcRect, texture.GetWidth(), texture.GetHeight());
        const FitSize fit = FitInside((uv.u1 - uv.u0) * texture.GetWidth(), (uv.v1 - uv.v0) * texture.GetHeight(), side, side, true);
        if (fit.w <= 0.0f || fit.h <= 0.0f) {
            return;
        }
        const ImVec2 imageMin(min.x + (side - fit.w) * 0.5f, min.y + (side - fit.h) * 0.5f);
        const ImVec2 imageMax(imageMin.x + fit.w, imageMin.y + fit.h);
        drawList.AddImage(ToImTextureId(texture), imageMin, imageMax, ImVec2(uv.u0, uv.v0), ImVec2(uv.u1, uv.v1));
    }

}  // namespace BECore
