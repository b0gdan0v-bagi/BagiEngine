#pragma once

#include <cstdint>

namespace BECore {

    constexpr uint32_t kMinLutSize = 2;   ///< the smallest N of a strip: one node per end of each axis
    constexpr uint32_t kMaxLutSize = 64;  ///< 64 x 64 x 64 is a 4096 x 64 strip, the widest texture of the weakest target

    /// Whether an image of @p width x @p height is a colour grading strip: N slices of N x N colours side by side, so its height is N, its
    /// width N * N and N is kMinLutSize to kMaxLutSize (the layout is in `config/shaders/ColorGrade.slang`)
    [[nodiscard]] bool IsLutStrip(uint32_t width, uint32_t height);

}  // namespace BECore
