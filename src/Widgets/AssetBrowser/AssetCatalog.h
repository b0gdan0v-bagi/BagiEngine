#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class ContentRootRegistry;
    class FileSystem;

    /// What the browser's type filter lets through: every kind, or one. The values after `All` are those of `AssetKind`
    CORE_ENUM(AssetTypeFilter, uint8_t, All, Texture, Font, Sound, Scene, Node, UiDocument, Config, Model, Material, Other, HeightMap)

    /// A listed content file
    struct AssetFile {
        PoolString path;  ///< virtual, such as `assets/fonts/lucide.ttf`
        AssetKind kind = AssetKind::None;
    };

    /// A folder that holds a listed file at some depth
    struct AssetFolder {
        PoolString path;     ///< virtual, such as `assets/fonts`
        uint32_t depth = 0;  ///< 0 for a mount point
    };

    /// The mount points the browser shows
    [[nodiscard]] Span<const PoolString> GetAssetMounts();

    /// The extensions, with the dot, of the files `AssetKindOfName` calls a texture
    [[nodiscard]] Span<const StringView> GetTextureExtensions();

    /**
     * @brief Lists the files of @p extension (with the dot, ASCII case ignored) as `Other` from the next `Rebuild` on; an extension already listed stays
     * what it is
     *
     * For a kind of file only a game knows. Main thread only, and safe from a static initializer.
     */
    void AddAssetExtension(StringView extension);

    /**
     * @brief The kind the name of a file says, or `None` for a file the browser does not list
     *
     * A `.xml` under `config` reads as `Config` here: whether it is a scene or a node file is decided by `AssetCatalog::Rebuild`. A source document
     * of a content root is `Config` on any mount.
     */
    [[nodiscard]] AssetKind AssetKindOfName(StringView virtualPath);

    /// As above, with the content roots of @p roots and not the process's
    [[nodiscard]] AssetKind AssetKindOfName(StringView virtualPath, const ContentRootRegistry& roots);

    /// The kind of a `.xml` under `config`, from its name and its document element (empty for a file that does not parse)
    [[nodiscard]] AssetKind AssetKindOfConfigXml(StringView virtualPath, StringView rootElementName);

    /// Whether the file is a record beside a content file, the Generate panel's `<name>.artgen.json` or a published model's `<stem>.blendsource.json`:
    /// part of that file, not an asset of its own
    [[nodiscard]] bool IsAssetSidecar(StringView virtualPath);

    /// The kind of the listed file at @p virtualPath: what `AssetKindOfName` says, and for a `.xml` under `config` what the file of the top layer holds (read here)
    [[nodiscard]] AssetKind AssetKindOfFile(const FileSystem& fileSystem, StringView virtualPath);

    /**
     * @brief The content files of the asset mounts, their kinds and their folder tree, as of the last `Rebuild`
     *
     * The rules of what is listed and shown: `Widgets/AssetBrowser/CLAUDE.md`.
     */
    class AssetCatalog {
    public:
        /// Lists every layer of the asset mounts again, then the config files of the store in `ConfigDocumentStoreRegistry`; reads the `.xml` files under `config` to tell their kinds
        void Rebuild(const FileSystem& fileSystem);

        /// The mounts in the order of `GetAssetMounts`, each in the order of `FileSystem::EnumerateFiles`, then the config files that listing misses
        [[nodiscard]] Span<const AssetFile> GetFiles() const {
            return {_files.data(), _files.size()};
        }

        /// A parent before its children, siblings in path order
        [[nodiscard]] Span<const AssetFolder> GetFolders() const {
            return {_folders.data(), _folders.size()};
        }

        /// The file of @p path, or null; valid until the next `Rebuild`
        [[nodiscard]] const AssetFile* Find(StringView path) const;

        [[nodiscard]] bool HasFolder(StringView path) const;

        /**
         * @brief Fills @p out with the indices into `GetFiles()` of the files to show, in catalog order
         *
         * With no @p search and the filter `All` they are the files directly in @p folder. Otherwise they are the files at any depth below it whose
         * name holds @p search (ASCII case ignored) and whose kind passes @p filter. An empty @p folder is the root above the mounts.
         */
        void CollectShown(StringView folder, StringView search, AssetTypeFilter filter, Vector<uint32_t>& out) const;

    private:
        /// Makes a `Config` of each registered config file: an `Other` one is retagged, a file no mount or extension lists is added
        void AppendConfigFiles(const FileSystem& fileSystem);
        /// Adds the folders above @p path; the repeats are dropped by the sort of `Rebuild`
        void AppendFoldersOf(StringView path);

        Vector<AssetFile> _files;
        Vector<AssetFolder> _folders;
    };

}  // namespace BECore
