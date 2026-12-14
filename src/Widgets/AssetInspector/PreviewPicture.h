#pragma once

#include <BECore/Math/Vec2.h>

namespace BECore {

    class IRenderTarget;

    /**
     * @brief The picture of a preview's target, fitted into the width of the window and @p maxHeight, never above 100%
     *
     * It is an item that a left drag holds, so a drag on it never moves the window. ImGui only, called in a window.
     * @return how far the drag turns the view in this frame, in radians: x the yaw and y the pitch, zero without a drag
     */
    [[nodiscard]] Vec2 DrawPreviewPicture(const IRenderTarget& target, float maxHeight);

}  // namespace BECore
