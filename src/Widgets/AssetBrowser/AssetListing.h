#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

/**
 * The content files by kind, for a client that cannot see the Asset Browser (`Widgets/AssetBrowser/CLAUDE.md`, "Import and listing"). No ImGui
 * and no `CoreManager`: every service is a parameter. Reads the file system through a fresh `AssetCatalog` and nothing else.
 */

namespace BECore {

    class FileSystem;
    class TextureLibrary;

    /// The most rows one listing returns
    inline constexpr uint32_t kMaxListedAssets = 500;

    /// The rows a listing returns when the query names no limit
    inline constexpr uint32_t kDefaultListedAssets = 200;

    /// What to list; an empty member is one not given
    struct AssetListQuery {
        String kind;              ///< an `AssetKind` name, ASCII case ignored; empty: every kind
        String folder;            ///< virtual, such as `assets/ui`: every file below it
        String name;              ///< a substring of the file name, ASCII case ignored
        Optional<int64_t> limit;  ///< 1 to `kMaxListedAssets`; none: `kDefaultListedAssets`
    };

    /// A row of `AssetListAnswer`. The texts are interned: they outlive the answer
    struct AssetListItem {
        BE_CLASS(AssetListItem)

        BE_REFLECT_FIELD AssetKind kind = AssetKind::None;
        BE_REFLECT_FIELD TextView path;
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> sprites;  ///< a picture's `TextureLibrary` entries; absent for a listing without a library
    };

    /// `asset_list`
    struct AssetListAnswer {
        BE_CLASS(AssetListAnswer)

        BE_REFLECT_FIELD ArenaVector<AssetListItem> assets;
        BE_REFLECT_FIELD uint32_t total = 0;  ///< every match, however many rows are returned
        BE_REFLECT_FIELD bool truncated = false;
    };

    /**
     * @brief The files of the asset mounts that match @p query, sorted by path, at most the limit of them
     *
     * @p library (null: none) adds to each picture the names of the entries that use it. The answer holds arena containers: make it inside a
     * `ScratchScope`. An unknown kind or a limit out of range is the sentence that says what is allowed.
     */
    [[nodiscard]] std::expected<AssetListAnswer, String> ListAssets(const FileSystem& fileSystem, const TextureLibrary* library, const AssetListQuery& query);

}  // namespace BECore
