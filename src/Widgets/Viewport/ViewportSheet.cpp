#include "ViewportSheet.h"


namespace BECore {

    PixelBuffer MakeSheet(Span<const PixelBuffer> pictures) {
        constexpr size_t kBytesPerPixel = 4;
        uint32_t cellWidth = 0;
        uint32_t cellHeight = 0;
        for (const PixelBuffer& picture : pictures) {
            cellWidth = std::max(cellWidth, picture.width);
            cellHeight = std::max(cellHeight, picture.height);
        }
        const uint32_t count = static_cast<uint32_t>(pictures.size());
        const uint32_t columns = std::min(count, kSheetColumns);
        const uint32_t rows = columns == 0 ? 0 : (count + columns - 1) / columns;

        PixelBuffer sheet{cellWidth * columns, cellHeight * rows, {}};
        sheet.rgba.resize(static_cast<size_t>(sheet.width) * sheet.height * kBytesPerPixel);
        for (uint32_t index = 0; index < count; ++index) {
            const PixelBuffer& picture = pictures[index];
            const size_t left = static_cast<size_t>(index % columns) * cellWidth;
            const size_t top = static_cast<size_t>(index / columns) * cellHeight;
            for (uint32_t row = 0; row < picture.height; ++row) {
                std::memcpy(sheet.rgba.data() + ((top + row) * sheet.width + left) * kBytesPerPixel, picture.rgba.data() + static_cast<size_t>(row) * picture.width * kBytesPerPixel,
                            static_cast<size_t>(picture.width) * kBytesPerPixel);
            }
        }
        return sheet;
    }

}  // namespace BECore
