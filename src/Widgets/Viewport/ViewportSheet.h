#pragma once

#include <BECore/Renderer/IRenderer.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// Pictures in a row of a sheet
    inline constexpr uint32_t kSheetColumns = 4;

    /**
     * @brief One picture of @p pictures, left to right and top to bottom, at most kSheetColumns a row
     *
     * A cell has the size of the largest picture; a smaller one stands at the top left of its cell, and what no picture covers is zero. Empty for no pictures.
     */
    [[nodiscard]] PixelBuffer MakeSheet(Span<const PixelBuffer> pictures);

}  // namespace BECore
