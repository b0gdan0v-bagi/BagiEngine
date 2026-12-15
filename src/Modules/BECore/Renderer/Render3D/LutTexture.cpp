#include "LutTexture.h"

namespace BECore {

    bool IsLutStrip(uint32_t width, uint32_t height) {
        return height >= kMinLutSize && height <= kMaxLutSize && width == height * height;
    }

}  // namespace BECore
