#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <cstdint>
#include <expected>

/**
 * A simple picture, sound or flat height map made from a few numbers and written into the app's `assets/` as an import writes one
 * (`Widgets/AssetBrowser/CLAUDE.md`, "Making a file"). No ImGui and no `CoreManager`: every service is a parameter.
 */

namespace BECore {

    /// What can be made: the pictures first, then the sounds from `Beep` to `Coin`, then a flat height map
    CORE_ENUM(AssetMakeKind, uint8_t, Circle, Ring, Square, Rounded, Triangle, Star, Beep, Hit, Coin, HeightMap)

    inline constexpr uint32_t kMinMakeSize = 8;
    inline constexpr uint32_t kMaxMakeSize = 1024;
    inline constexpr uint32_t kDefaultMakeSize = 128;
    /// The samples a side of a made height map, which takes any side a height field has
    inline constexpr uint32_t kDefaultMakeSamples = 257;

    inline constexpr double kMinMakePitch = 40.0;
    inline constexpr double kMaxMakePitch = 8000.0;

    inline constexpr double kMinMakeSeconds = 0.02;
    inline constexpr double kMaxMakeSeconds = 5.0;

    inline constexpr uint32_t kMakeSampleRate = 44100;

    /// What to make; an empty or absent member is one not given, and a member that does not fit the kind is refused
    struct AssetMakeRequest {
        String kind;  ///< an `AssetMakeKind` name, ASCII case ignored
        String name;
        String folder;
        String sprite;             ///< a picture only
        String color;              ///< a picture only, any form of `UIText::ParseColor`; default white
        Optional<int64_t> size;    ///< a picture: the side in pixels; a height map: the samples a side
        Optional<double> pitch;    ///< a sound only: Hz, the default depends on the kind
        Optional<double> seconds;  ///< a sound only, the default depends on the kind
    };

    /// Whether @p kind is synthesized as a WAV
    [[nodiscard]] bool IsSoundMake(AssetMakeKind kind);

    /// The pitch and the length of a sound of @p kind when the request gives none
    [[nodiscard]] double GetDefaultMakePitch(AssetMakeKind kind);
    [[nodiscard]] double GetDefaultMakeSeconds(AssetMakeKind kind);

    /**
     * @brief Makes the file of @p request and writes it as an import writes its copy: the same names and refusals, never in place of a file
     *
     * The same request gives the same bytes.
     */
    [[nodiscard]] std::expected<AssetImported, AssetImportError> MakeAsset(const FileSystem& fileSystem, const AssetMakeRequest& request, const AssetImportServices& services);

}  // namespace BECore
