#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <expected>

/**
 * Delete and rename of a content file: the one place that decides whether it may happen and does it (the rules:
 * `Widgets/AssetBrowser/CLAUDE.md`, "Delete and rename"). Every refusal is a sentence for the user and leaves the disk unchanged.
 * Nothing here asks who uses the file (`AssetReferences.h`) or rewrites what names it.
 */

namespace BECore {

    class FileSystem;

    /// The extension of a script of the content
    inline constexpr StringView kScriptExtension = ".luau";

    /// A file that may be deleted or renamed
    struct AssetFileTarget {
        Path file;  ///< real
        AssetKind kind = AssetKind::None;
        /// The old path still leads somewhere once this file is gone: a lower layer's file under the same name, or a cooked form of a node
        bool lowerLayerShows = false;
        /// A node whose cooked form lies in the content root's own layer: that layer is read first, so no lower file shows through, and no delete or rename takes the cooked one
        bool cookedFormStays = false;
    };

    /// A rename that may happen
    struct AssetRename {
        AssetFileTarget source;
        Path target;     ///< real, in the folder of the source
        String newPath;  ///< virtual
    };

    /// What a delete or a rename did
    struct AssetFileChange {
        String newPath;  ///< virtual; empty after a delete
        /// `AssetFileTarget::lowerLayerShows` of the file that is gone
        bool lowerLayerShows = false;
        /// `AssetFileTarget::cookedFormStays` of the file that is gone
        bool cookedFormStays = false;
    };

    /// The part of the file's name a rename replaces: all but the extension, which is `.ui.xml`, `.ui.html` or `.material.xml` for such a file; a view into @p virtualPath
    [[nodiscard]] StringView AssetRenameStem(StringView virtualPath);

    /// Whether @p stem is a file name a rename or an import may give: letters, digits, `_` and `-`; with @p allowDots also single dots between them; never a Windows device name
    [[nodiscard]] bool IsAssetStem(StringView stem, bool allowDots);

    /// Whether @p path is a file under `assets/` in the very letters its listing has, so that a change takes no other spelling of it
    [[nodiscard]] bool IsListedAsset(const FileSystem& fileSystem, StringView path);

    /// The listed file under `assets/` whose path is @p path, in the very letters or else in any case of them; nothing when there is none
    [[nodiscard]] Optional<String> FindListedAsset(const FileSystem& fileSystem, StringView path);

    /// Fails with the sentence when a layer of the mount @p mount holds, in its folder @p folder (below the mount, `/`-separated, empty for the mount itself),
    /// a name that is @p name on a file system that ignores case; a folder that does not exist in a layer holds none
    [[nodiscard]] std::expected<void, String> CheckAssetNameFree(const FileSystem& fileSystem, PoolString mount, StringView folder, StringView name);

    /// Whether a file of this kind may be deleted or renamed
    [[nodiscard]] bool IsChangeableAssetKind(AssetKind kind);

    /// The kind a delete or a rename goes by: a `Config` outside the mount `config` is a document of a content root, changed as any `Other` file is
    [[nodiscard]] AssetKind AssetChangeKind(StringView virtualPath, AssetKind kind);

    /**
     * @brief The real file of the asset when it is a file of the content root itself, the only files that are the root's to change
     *
     * Its top layer is the mount folder of `GetRootPath()` and no symbolic link leads there; else the sentence that says why not.
     */
    [[nodiscard]] std::expected<Path, String> ResolveContentRootFile(const FileSystem& fileSystem, StringView path);

    /// Whether the asset of the virtual path @p path may be deleted or renamed at all
    [[nodiscard]] std::expected<AssetFileTarget, String> CheckAssetChange(const FileSystem& fileSystem, StringView path);

    /// Whether the asset may be renamed to @p newStem (`AssetRenameStem`; the folder and the extension stay)
    [[nodiscard]] std::expected<AssetRename, String> CheckAssetRename(const FileSystem& fileSystem, StringView path, StringView newStem);

    /// Removes the file for good, when `CheckAssetChange` allows it
    [[nodiscard]] std::expected<AssetFileChange, String> DeleteAsset(const FileSystem& fileSystem, StringView path);

    /// Renames the file, when `CheckAssetRename` allows it
    [[nodiscard]] std::expected<AssetFileChange, String> RenameAsset(const FileSystem& fileSystem, StringView path, StringView newStem);

}  // namespace BECore
