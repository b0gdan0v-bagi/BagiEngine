#pragma once

#include <BECore/File/Path.h>
#include <BECore/Model/ModelCheckCommand.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>
#include <expected>

/**
 * The import of a file from anywhere on this machine into the game's `assets/`: the one place that decides whether it may happen and does
 * it (the rules: `Widgets/AssetBrowser/CLAUDE.md`, "Import and listing"). No ImGui and no `CoreManager`: every service is a parameter.
 * Every refusal is a code and one sentence and leaves the disk and the library as they were; an empty folder this call made stays.
 */

namespace BECore {

    class FileSystem;
    class TextureLibrary;

    /// The largest file an import reads and copies
    inline constexpr uint64_t kMaxImportBytes = uint64_t{64} * 1024 * 1024;

    /// The longest side of a picture an import decodes to learn its size
    inline constexpr uint32_t kMaxImportImageSide = 16384;

    /// The most folders below `assets` an import may name
    inline constexpr size_t kMaxImportFolderDepth = 8;

    /// The most files one call of `asset_import` takes
    inline constexpr size_t kMaxImportBatch = 200;

    /// The longest file name an import may give, extension not counted
    inline constexpr size_t kMaxImportNameLength = 100;

    /// What an import refused: a code for a client and a sentence for a person
    CORE_ENUM(AssetImportCode, uint8_t, InvalidParams, SourceNotFound, UnsupportedAsset, AssetExists, SpriteExists, AssetProtected, ImportFailed)

    struct AssetImportError {
        AssetImportCode code = AssetImportCode::InvalidParams;
        String message;
    };

    /// What to import; an empty member is one not given
    struct AssetImportRequest {
        String source;  ///< an absolute path of an existing file
        String folder;  ///< virtual, `assets` or `assets/<part>/...`; default by the kind of the file
        String name;    ///< the new file's name without the extension; default the source's
        String sprite;  ///< a `TextureLibrary` entry for the picture (a picture only)
        /// Turns a square grayscale PNG of 16 bits with a side of 2^m + 1 into a `.r16`, its top row the -Z edge; a `.r16` source is taken as it is
        bool heightMap = false;
        /// Writes over the app's own file of the same path. Whether the caller may do that is the caller's to decide
        bool replace = false;
    };

    /// What a plan knows of the file it writes over
    struct AssetReplacement {
        const FileSystem* fileSystem = nullptr;  ///< the one the plan was made over
        Vector<uint8_t> oldBytes;                ///< only for a plan with a sprite: put back when the entry is not saved
        Optional<uint32_t> oldWidth;             ///< of a picture that read
        Optional<uint32_t> oldHeight;
    };

    /// What `CheckAssetImport` decided: the whole import short of writing it
    struct AssetImportPlan {
        const FileSystem* fileSystem = nullptr;  ///< the one the plan was made over
        Path target;                             ///< real, in the top layer of the mount
        String path;                             ///< virtual
        AssetKind kind = AssetKind::None;
        Vector<uint8_t> bytes;     ///< what the source held when it was checked, so what is written is what was judged
        Optional<uint32_t> width;  ///< of a picture, or the samples a side of a height map
        Optional<uint32_t> height;
        Optional<String> sprite;
        Optional<ModelReport> model;          ///< a model only: what the engine's own import made of the bytes
        Optional<AssetReplacement> replaced;  ///< the target is there and is written over
    };

    /// What an import did
    struct AssetImported {
        String path;  ///< virtual: what a field of the content takes
        AssetKind kind = AssetKind::None;
        uint64_t bytes = 0;
        Optional<uint32_t> width;
        Optional<uint32_t> height;
        Optional<String> sprite;
        Optional<ModelReport> model;  ///< a model only
        bool savedLibrary = false;
        bool replaced = false;
        Vector<String> written;   ///< virtual: every file the call wrote, the asset first
        Vector<String> warnings;  ///< what a replacement did not carry over
    };

    /// What `ImportAsset` needs besides the file system. The callables are called only during the call
    struct AssetImportServices {
        TextureLibrary* library = nullptr;              ///< null: no entry can be made, a request with a `sprite` is `InvalidParams`
        FunctionRef<bool()> saveLibrary;                ///< `TextureLibrary::Save` of the game's library
        FunctionRef<void(StringView)> evict;            ///< drops a virtual path from the resource cache or reads it again, so a failed earlier load of the name is not remembered
        FunctionRef<void(PoolString)> reloadHeightMap;  ///< has the ground built from a virtual `.r16` path read it again
        /// Has every holder of a virtual path take in the file written over it (`ReloadAsset`); none: it is evicted
        Optional<FunctionRef<void(PoolString)>> takeIn;
    };

    /// The folder an import of @p kind uses when none is named: `assets/textures`, `assets/fonts`, `assets/sounds`, `assets/models`, `assets/terrain`; empty for a kind that is not imported
    [[nodiscard]] StringView DefaultImportFolder(AssetKind kind);

    /**
     * @brief The whole file at the absolute @p source, within `kMaxImportBytes`: the read of an import and of a model check
     *
     * A file that is none, or a folder, is `SourceNotFound`; one over the limit is `InvalidParams` and is not read; a read that fails is `ImportFailed`.
     */
    [[nodiscard]] std::expected<Vector<uint8_t>, AssetImportError> ReadImportSource(StringView source);

    /// The names of a new file of `assets/`, judged by themselves: what an import and a make check before they look at the disk
    struct AssetNames {
        AssetKind kind = AssetKind::None;
        String folder;    ///< virtual
        String fileName;  ///< with its extension
        Optional<String> sprite;
    };

    /**
     * @brief The names of a file of @p kind: @p folder (empty: the kind's), the file name @p stem with @p extension and, when not empty, the @p sprite entry of a picture
     *
     * Every refusal is `InvalidParams`. @p library is the one the sprite entry would join (null: none).
     */
    [[nodiscard]] std::expected<AssetNames, AssetImportError> CheckAssetNames(AssetKind kind, StringView folder, StringView stem, StringView extension, StringView sprite,
                                                                              const TextureLibrary* library);

    /// Where a write of the file @p path lands in the top layer of `assets`; refused, with the sentence, when it would leave that folder or go through a symbolic link
    [[nodiscard]] std::expected<Path, String> FindAssetWriteTarget(const FileSystem& fileSystem, StringView path);

    /**
     * @brief Where the file of @p names lands, writing nothing: refused when the content has a file of the name, the library has the sprite, or the write would leave the assets folder
     *
     * A folder the content has in another case is taken as the disk spells it, so `AssetImportPlan::path` may differ from the names in case.
     * With @p replace the app's own file of the very path is the target instead (`AssetImportPlan::replaced`), and one the app may not change is
     * `AssetProtected`. A name that differs in case alone stays `AssetExists`; in the extension alone, the file keeps its spelling. The plan holds no bytes yet.
     */
    [[nodiscard]] std::expected<AssetImportPlan, AssetImportError> PlaceAsset(const FileSystem& fileSystem, AssetNames names, const TextureLibrary* library, bool replace = false);

    /**
     * @brief Writes the plan's bytes into its target and, when it names a sprite (which needs its width and height), stores and saves the entry
     *
     * A height map is handed to `reloadHeightMap` once written: a tile may name the file before there is one. A replaced file is handed to `takeIn`
     * with every atlas written again for it, after the library's entries follow the new picture.
     */
    [[nodiscard]] std::expected<AssetImported, AssetImportError> WriteAsset(AssetImportPlan plan, const AssetImportServices& services);

    /// What a batch takes from a folder
    struct ImportFolderListing {
        Vector<String> sources;  ///< absolute, the files directly in the folder that an import takes, by name
        Vector<String> skipped;  ///< names of what stays out: other files, and folders with a `/` behind them
    };

    /// The listing of the folder at the absolute @p folder; more than `kMaxImportBatch` files to take are `InvalidParams`
    [[nodiscard]] std::expected<ImportFolderListing, AssetImportError> ListImportFolder(StringView folder);

    /// Whether an import with `heightMap` would make a height map of the picture at the absolute @p source; reads the file
    [[nodiscard]] bool IsHeightMapPicture(StringView source);

    /**
     * @brief Decides whether @p request may be imported and where it would land, reading the source and writing nothing
     *
     * Reads the source whole to judge it (a picture, a sound, a model and a height map are read by the engine's own reader, a font begins with its magic bytes).
     * @p library is the one a `sprite` entry would join (null: none).
     */
    [[nodiscard]] std::expected<AssetImportPlan, AssetImportError> CheckAssetImport(const FileSystem& fileSystem, const AssetImportRequest& request, const TextureLibrary* library);

    /// Copies the file into the top layer of `assets` when `CheckAssetImport` allows it, then stores and saves the sprite entry when one was asked for
    [[nodiscard]] std::expected<AssetImported, AssetImportError> ImportAsset(const FileSystem& fileSystem, const AssetImportRequest& request, const AssetImportServices& services);

}  // namespace BECore
