#pragma once

#include <BECore/Math/Vec2.h>
#include <Widgets/TextureEditor/SpriteLibraryView.h>

namespace BECore {

    class IRenderTarget;

    /**
     * @brief Where a picture of @p width x @p height goes: `FitInside` of the free width and @p maxHeight, centred in the width
     *
     * It moves the cursor there; the item is the caller's to submit. ImGui only, called in a window.
     * @return the fitted size; zero, with the cursor left where it is, when nothing fits
     */
    [[nodiscard]] FitSize PlaceCentredPicture(float width, float height, float maxHeight, bool allowUpscale);

    /**
     * @brief The picture of a preview's target, fitted into the width of the window and @p maxHeight, never above 100%
     *
     * It is an item that a left drag holds, so a drag on it never moves the window. ImGui only, called in a window.
     * @return how far the drag turns the view in this frame, in radians: x the yaw and y the pitch, zero without a drag
     */
    [[nodiscard]] Vec2 DrawPreviewPicture(const IRenderTarget& target, float maxHeight);

}  // namespace BECore
