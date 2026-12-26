#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Types/Types.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <cstdint>

namespace BECore {

    /// The part of the list a row belongs to. `All` is the tree; the others stand above it
    CORE_ENUM(AssetTreeSection, uint8_t, Changed, Recent, All)

    CORE_ENUM(AssetTreeRowKind, uint8_t, Header, Folder, File)

    /// A row of the flat list an `AssetTree` makes
    struct AssetTreeRow {
        AssetTreeSection section = AssetTreeSection::All;
        AssetTreeRowKind kind = AssetTreeRowKind::File;
        uint32_t depth = 0;  ///< 0 for a mount point, a header and a file of a section
        uint32_t index = 0;  ///< into `AssetCatalog::GetFolders` for a folder, into `GetFiles` for a file, nothing for a header
        uint32_t count = 0;  ///< a folder: the files below it that pass the search and the filter
        bool open = false;   ///< a folder: its rows follow
    };

    /// What the rows are made from, apart from the catalog and the open folders
    struct AssetTreeQuery {
        StringView search;
        AssetTypeFilter filter = AssetTypeFilter::All;
        Span<const PoolString> changed;  ///< the files an agent changed, newest first
        Span<const PoolString> recent;   ///< the files chosen last, newest first
    };

    /**
     * @brief The content files as one tree of folders, flattened into the rows a list can clip
     *
     * Holds which folders are open. The rows index into the catalog of the last `Rebuild`, so they are stale once it is made again. The rules of what
     * is listed: `Widgets/AssetBrowser/Tree/CLAUDE.md`.
     */
    class AssetTree {
    public:
        /// The most files of the Recent section
        static constexpr size_t kShownRecent = 3;

        /// Whether @p search holds a word: the rows are then those of a search, every listed folder open
        [[nodiscard]] static bool IsSearch(StringView search);

        /// The mounts start open, one a catalog brings later too
        AssetTree();

        /// Allocates nothing once it was called with a catalog and a result of this size
        void Rebuild(const AssetCatalog& catalog, const AssetTreeQuery& query);

        [[nodiscard]] Span<const AssetTreeRow> GetRows() const {
            return {_rows.data(), _rows.size()};
        }

        /// The files that pass the search and the filter, whatever folder is open: indices into the catalog, those of a folder together
        [[nodiscard]] Span<const uint32_t> GetMatches() const {
            return {_matches.data(), _matches.size()};
        }

        /// The files of the whole catalog that @p filter lets through, whatever is searched for
        [[nodiscard]] uint32_t GetKindCount(AssetTypeFilter filter) const {
            return _kindCounts[static_cast<size_t>(filter)];
        }

        [[nodiscard]] bool IsOpen(PoolString folder) const {
            return _open.count(folder) != 0;
        }

        void SetOpen(PoolString folder, bool open);

        /// Closes every folder, the mounts too
        void CollapseAll();

        /// Opens the folders above @p path, and @p path itself when it is a folder; none for a path the catalog does not list
        Optional<PoolString> Reveal(const AssetCatalog& catalog, StringView path);

        /// Moves with each change of the open folders: the rows are to be made again then
        [[nodiscard]] uint32_t GetOpenRevision() const {
            return _openRevision;
        }

        /// The path of a folder or file row
        [[nodiscard]] static PoolString GetPath(const AssetCatalog& catalog, const AssetTreeRow& row);

        /// The row of @p path in the tree below the sections, if it has one now
        [[nodiscard]] Optional<uint32_t> FindRow(const AssetCatalog& catalog, PoolString path) const;

        /// Fills @p out with the folders above a folder or file row, the mount first, as indices into `AssetCatalog::GetFolders`
        static void GetParentFolders(const AssetCatalog& catalog, const AssetTreeRow& row, Vector<uint32_t>& out);

    private:
        void CollectMatches(const AssetCatalog& catalog, const AssetTreeQuery& query);
        /// The rows of a section, header first; none when the catalog lists none of @p paths
        bool AppendSection(const AssetCatalog& catalog, AssetTreeSection section, Span<const PoolString> paths, size_t limit);
        void AppendFolders(const AssetCatalog& catalog, bool allOpen);
        void AppendFiles(const AssetCatalog& catalog, uint32_t folder);

        /// The mounts already met: each starts open, and stays as the person left it
        HashSet<PoolString> _mounts;
        HashSet<PoolString> _open;
        Vector<AssetTreeRow> _rows;
        Vector<uint32_t> _matches;
        Vector<uint32_t> _fileFolders;   ///< by file of the catalog: the folder it is directly in
        Vector<uint32_t> _parents;       ///< by folder
        Vector<uint32_t> _counts;        ///< by folder: the matches at any depth below it
        Vector<uint32_t> _firstMatches;  ///< by folder, and one past the last: where its own files start in `_matches`
        Vector<uint32_t> _filesDue;      ///< the open folders whose files follow their subfolders
        Vector<bool> _expanded;          ///< by folder: listed and open, its parents too
        Array<uint32_t, EnumUtils<AssetTypeFilter>::Count()> _kindCounts{};
        uint32_t _openRevision = 0;
    };

}  // namespace BECore
