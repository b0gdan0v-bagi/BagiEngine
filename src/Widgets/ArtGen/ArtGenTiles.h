#pragma once

#include <BECore/Renderer/ITexture.h>
#include <BECore/Types/Types.h>
#include <imgui.h>

namespace BECore {

    /// A checkerboard over a square, so an image with a transparent background shows as transparent
    void DrawArtGenChecker(ImDrawList* drawList, ImVec2 origin, float size, ImU32 light, ImU32 dark);

    /**
     * @brief The picture of a tile: the checker and @p texture over the square at @p origin of side @p size, or the plain fill of a frame
     * @return whether the image was drawn: false when @p texture is null or not loaded
     */
    bool DrawArtGenPicture(ImDrawList* drawList, ImVec2 origin, float size, const ITexture* texture);

    /// The accent frame around the picked tile or wave row; drawn after what a panel lays over the picture
    void DrawArtGenPickFrame(ImDrawList* drawList, ImVec2 origin, ImVec2 size);

    /**
     * @brief The wave row of a sound at the cursor: the item `##wave` with the waveform and the pick frame over it
     * @return whether the row was clicked; the button stays the last item, so a tooltip of the caller follows it
     */
    [[nodiscard]] bool DrawArtGenWaveRow(const Vector<float>& waveform, bool playing, bool selected);

}  // namespace BECore
