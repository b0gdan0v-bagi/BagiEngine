#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/Sha256.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <cstdint>
#include <expected>

/**
 * The rules of a file of art: what it is by its name, and how one of an order of "My GPU machine" is taken into a project. The order's client
 * and the Art Inbox both take files by them, so an order looks the same whichever of the two brought it.
 */
namespace BECore {

    inline constexpr StringView kArtGenGpuRecordSuffix = ".artgen.json";
    /// The generator's own file of a cleaned model (`RAW_SUFFIX` of artgen_service.py): no variant
    inline constexpr StringView kArtGenGpuRawModelSuffix = ".raw.glb";
    /// In the order a record looks for its file: a run that made a model gives the model, the picture beside it only shows it
    inline constexpr StringView kArtGenGpuVariantSuffixes[] = {".glb", ".flac", ".png", ".jpg", ".jpeg", ".webp"};

    /// "image", "audio" or "model"; none for a file that is no variant
    [[nodiscard]] Optional<StringView> ArtGenGpuKindOfFile(StringView name);

    /// The `seed` of a file's record; none for a text that holds no seed of 0 or more
    [[nodiscard]] Optional<int64_t> ArtGenGpuSeedOf(StringView provenance);

    [[nodiscard]] String ArtGenGpuHexOf(const Sha256Digest& digest);

    /**
     * @brief Moves out of @p order the files that are to be taken. A run that made models gives only those; a file of no known kind or with no
     * seed in its record is left out and handed to @p onSkipped with the reason. Rows the answer's reader refused are not handed over
     */
    [[nodiscard]] Vector<ArtGenGpuFile> SelectArtGenGpuFiles(ArtGenGpuOrder& order, FunctionRef<void(const ArtGenGpuFile&, StringView)> onSkipped);

    /// Whether the file at @p path is there with these bytes
    [[nodiscard]] bool ArtGenGpuFileHolds(const Path& path, uint64_t size, StringView sha256);

    /// Whether @p bytes are the file the server described
    [[nodiscard]] bool ArtGenGpuBytesMatch(const ArtGenGpuFile& file, Span<const uint8_t> bytes);

    /// Writes the bytes of @p file into @p folder, whole or not at all
    [[nodiscard]] std::expected<void, String> WriteArtGenGpuBytes(const Path& folder, const ArtGenGpuFile& file, Span<const uint8_t> bytes);

    /// Writes the `.artgen.json` beside @p file, which makes it a variant of the inbox
    [[nodiscard]] std::expected<void, String> WriteArtGenGpuRecord(const Path& folder, const ArtGenGpuFile& file);

}  // namespace BECore
