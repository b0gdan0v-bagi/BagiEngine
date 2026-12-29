#pragma once

#include <BECore/Math/Rect.h>
#include <imgui.h>

namespace BECore {

    class IRenderTarget;
    class ITexture;

    [[nodiscard]] ImTextureID ToImTextureId(const ITexture& texture);
    [[nodiscard]] ImTextureID ToImTextureId(const IRenderTarget& target);

    /**
     * @brief The rect @p srcRect of @p texture (empty: all of it) fitted, upscaled too, and centred in the square of @p side at @p min, over a checker
     *
     * A picture that fits nothing leaves the checker alone. It adds no item: the room is the caller's to take.
     */
    void DrawTextureInSquare(ImDrawList& drawList, const ITexture& texture, const Rect& srcRect, ImVec2 min, float side, float checkerCell);

}  // namespace BECore
