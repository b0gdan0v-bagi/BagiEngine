#pragma once

#include <BECore/Model/ModelCheckCommand.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Levels of a model count level 0, the model itself
    inline constexpr uint32_t kDefaultModelLodLevels = 3;
    inline constexpr uint32_t kMaxModelLodLevels = 6;
    /// Of the default triangles of each level to those of the level before it
    inline constexpr float kDefaultModelLodRatio = 0.4f;
    /// A mesh of fewer triangles is cheap as it is and gets no levels
    inline constexpr uint32_t kMinModelLodTriangles = 32;
    /// The most data the levels may add to a file: primitives and attributes can share their accessors, so its size does not bound what they stand for
    inline constexpr size_t kMaxModelLodBytes = size_t{1} << 28;

    /// What to make. An absent `levels` follows from the length of a list that is given, and lengths that disagree are refused
    struct ModelLodSettings {
        Optional<uint32_t> levels;  ///< 1 to kMaxModelLodLevels
        Vector<float> ratios;       ///< of level 0's triangles, one per level after it, each below the one before; empty: the defaults
        /// One per level from level 0, none above the one before: ModelLod::screenSizes. Empty: the engine's defaults, the last 0
        Vector<float> screenSizes;
        /// Levels that are not a valid record of ours are removed first; without it such a file is refused
        bool replace = false;
    };

    /// A model file with its levels
    struct ModelLodFile {
        Vector<uint8_t> bytes;
        Vector<ModelLevel> levels;  ///< what CountModelLevels() says of `bytes`
        Vector<String> warnings;    ///< what of the model the levels do not cover
    };

    /// Whether MakeModelLods takes these numbers for any file, so a caller can tell a wrong argument from a refused model; the error is its sentence
    [[nodiscard]] std::expected<void, String> CheckModelLodSettings(const ModelLodSettings& settings);

    /// Whether @p bytes, which ImportGlb reads, has levels of detail, or a record of them, that MakeModelLods takes only with `replace`
    [[nodiscard]] bool HasModelLodsMadeElsewhere(Span<const uint8_t> bytes);

    /**
     * @brief The `.glb` of @p bytes with levels of detail as `MSFT_lod`, or the sentence that says why there is none (`Model/CLAUDE.md`, "Making levels").
     *
     * Levels made here before are replaced, and one level removes them; levels of anyone else are refused unless `replace` is set, and then a
     * warning says what was removed.
     * Safe on any bytes, and pure as ImportGlb is: no file, no service. What it answers, ImportGlb reads.
     */
    [[nodiscard]] std::expected<ModelLodFile, String> MakeModelLods(Span<const uint8_t> bytes, const ModelLodSettings& settings);

}  // namespace BECore
