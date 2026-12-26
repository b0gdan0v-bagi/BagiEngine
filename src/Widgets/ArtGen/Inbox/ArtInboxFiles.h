#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Sha256.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <cstdint>
#include <expected>

/**
 * The rules of a file of art: what it is by its name, and how one of an order of "My GPU machine" is taken into a project. Those of taking
 * repeat what `ArtGenGpuClient` keeps to itself (Inbox/CLAUDE.md, "The server's orders"): a change of one is a change of both.
 */
namespace BECore {

    inline constexpr StringView kArtInboxRecordSuffix = ".artgen.json";
    /// The generator's own file of a cleaned model (`RAW_SUFFIX` of artgen_service.py): no variant
    inline constexpr StringView kArtInboxRawModelSuffix = ".raw.glb";
    /// In the order a record looks for its file: a run that made a model gives the model, the picture beside it only shows it
    inline constexpr StringView kArtInboxVariantSuffixes[] = {".glb", ".flac", ".png", ".jpg", ".jpeg", ".webp"};

    /// "image", "audio" or "model"; none for a file that is no variant
    [[nodiscard]] Optional<StringView> ArtInboxKindOfFile(StringView name);

    /// The `seed` of a file's record; none for a text that holds no seed of 0 or more
    [[nodiscard]] Optional<int64_t> ArtInboxSeedOf(StringView provenance);

    [[nodiscard]] String ArtInboxHexOf(const Sha256Digest& digest);

    /// What of a done order is to be taken
    struct ArtInboxSelection {
        Vector<ArtGenGpuFile> files;
        /// Files that cannot be used, the refused rows of the answer among them
        uint32_t skipped = 0;
        /// Why the last of them cannot; empty when only rows were refused
        String reason;
    };

    /// A run that made models gives only those; a file of no known kind or with no seed in its record is left out
    [[nodiscard]] ArtInboxSelection SelectArtInboxFiles(ArtGenGpuOrder& order);

    /// Whether the file at @p path is there with these bytes
    [[nodiscard]] bool ArtInboxFileHolds(const Path& path, uint64_t size, StringView sha256);

    /// Whether @p bytes are the file the server described
    [[nodiscard]] bool ArtInboxBytesMatch(const ArtGenGpuFile& file, Span<const uint8_t> bytes);

    /// Writes the bytes of @p file into @p folder, whole or not at all
    [[nodiscard]] std::expected<void, String> WriteArtInboxBytes(const Path& folder, const ArtGenGpuFile& file, Span<const uint8_t> bytes);

    /// Writes the `.artgen.json` beside @p file, which makes it a variant of the inbox
    [[nodiscard]] std::expected<void, String> WriteArtInboxRecord(const Path& folder, const ArtGenGpuFile& file);

}  // namespace BECore
