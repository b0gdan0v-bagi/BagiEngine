#include "AssetTree.h"

#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr uint32_t kNoFolder = UINT32_MAX;
        constexpr char kWordSeparator = ' ';

        bool HoldsEveryWord(StringView path, StringView search) {
            for (size_t start = 0; start < search.size();) {
                const size_t end = eastl::min(search.find(kWordSeparator, start), search.size());
                if (!AsciiText::ContainsIgnoreCase(path, search.substr(start, end - start))) {
                    return false;
                }
                start = end + 1;
            }
            return true;
        }

        /// The folder of exactly @p path among the catalog's, which are in `PathCompare` order
        uint32_t FindFolder(Span<const AssetFolder> folders, StringView path) {
            const auto* found = eastl::lower_bound(folders.begin(), folders.end(), path, [](const AssetFolder& folder, StringView text) { return PathCompare(folder.path.ToStringView(), text) < 0; });
            return found != folders.end() && found->path.ToStringView() == path ? static_cast<uint32_t>(found - folders.begin()) : kNoFolder;
        }

    }  // namespace

    bool AssetTree::IsSearch(StringView search) {
        return eastl::any_of(search.begin(), search.end(), [](char symbol) { return symbol != kWordSeparator; });
    }

    AssetTree::AssetTree() {
        for (const PoolString mount : GetAssetMounts()) {
            _mounts.insert(mount);
            _open.insert(mount);
        }
    }

    void AssetTree::SetOpen(PoolString folder, bool open) {
        const bool changed = open ? _open.insert(folder).second : _open.erase(folder) != 0;
        _openRevision += changed ? 1 : 0;
    }

    void AssetTree::CollapseAll() {
        if (!_open.empty()) {
            _open.clear();
            ++_openRevision;
        }
    }

    Optional<PoolString> AssetTree::Reveal(const AssetCatalog& catalog, StringView path) {
        Optional<PoolString> listed;
        if (const AssetFile* file = catalog.Find(path)) {
            listed = file->path;
        }
        const Span<const AssetFolder> folders = catalog.GetFolders();
        // A folder opens itself too, a file only what is above it
        for (StringView folder = listed ? PathParent(path) : path; !folder.empty(); folder = PathParent(folder)) {
            const uint32_t index = FindFolder(folders, folder);
            if (index == kNoFolder) {
                return listed;
            }
            if (!listed) {
                listed = folders[index].path;
            }
            SetOpen(folders[index].path, true);
        }
        return listed;
    }

    PoolString AssetTree::GetPath(const AssetCatalog& catalog, const AssetTreeRow& row) {
        ASSERT(row.kind != AssetTreeRowKind::Header);
        return row.kind == AssetTreeRowKind::Folder ? catalog.GetFolders()[row.index].path : catalog.GetFiles()[row.index].path;
    }

    Optional<uint32_t> AssetTree::FindRow(const AssetCatalog& catalog, PoolString path) const {
        for (size_t i = 0; i < _rows.size(); ++i) {
            const AssetTreeRow& row = _rows[i];
            if (row.section == AssetTreeSection::All && row.kind != AssetTreeRowKind::Header && GetPath(catalog, row) == path) {
                return static_cast<uint32_t>(i);
            }
        }
        return {};
    }

    void AssetTree::GetParentFolders(const AssetCatalog& catalog, const AssetTreeRow& row, Vector<uint32_t>& out) {
        out.clear();
        if (row.kind == AssetTreeRowKind::Header) {
            return;
        }
        const PoolString path = GetPath(catalog, row);
        for (StringView folder = PathParent(path.ToStringView()); !folder.empty(); folder = PathParent(folder)) {
            out.push_back(FindFolder(catalog.GetFolders(), folder));
        }
        eastl::reverse(out.begin(), out.end());
    }

    void AssetTree::Rebuild(const AssetCatalog& catalog, const AssetTreeQuery& query) {
        CollectMatches(catalog, query);

        _rows.clear();
        const bool searching = IsSearch(query.search);
        if (!searching && query.filter == AssetTypeFilter::All) {
            const bool changed = AppendSection(catalog, AssetTreeSection::Changed, query.changed, query.changed.size());
            const bool recent = AppendSection(catalog, AssetTreeSection::Recent, query.recent, kShownRecent);
            if (changed || recent) {
                _rows.push_back({AssetTreeSection::All, AssetTreeRowKind::Header});
            }
        }
        AppendFolders(catalog, searching);
    }

    void AssetTree::CollectMatches(const AssetCatalog& catalog, const AssetTreeQuery& query) {
        const Span<const AssetFile> files = catalog.GetFiles();
        const Span<const AssetFolder> folders = catalog.GetFolders();

        _parents.resize(folders.size());
        for (size_t i = 0; i < folders.size(); ++i) {
            const StringView parent = PathParent(folders[i].path.ToStringView());
            _parents[i] = parent.empty() ? kNoFolder : FindFolder(folders, parent);
        }

        _kindCounts.fill(0);
        _counts.assign(folders.size(), 0);
        _fileFolders.resize(files.size());
        _matches.clear();
        for (size_t i = 0; i < files.size(); ++i) {
            const AssetFile& file = files[i];
            // The values of a filter after `All` are those of `AssetKind`
            ++_kindCounts[static_cast<size_t>(AssetTypeFilter::All)];
            ++_kindCounts[static_cast<size_t>(file.kind)];
            const StringView path = file.path.ToStringView();
            if ((query.filter != AssetTypeFilter::All && static_cast<size_t>(query.filter) != static_cast<size_t>(file.kind)) || !HoldsEveryWord(path, query.search)) {
                continue;
            }
            const uint32_t folder = FindFolder(folders, PathParent(path));
            _fileFolders[i] = folder;
            for (uint32_t above = folder; above != kNoFolder; above = _parents[above]) {
                ++_counts[above];
            }
            _matches.push_back(static_cast<uint32_t>(i));
        }

        eastl::sort(_matches.begin(), _matches.end(), [this, files](uint32_t left, uint32_t right) {
            if (_fileFolders[left] != _fileFolders[right]) {
                return _fileFolders[left] < _fileFolders[right];
            }
            return PathCompare(files[left].path.ToStringView(), files[right].path.ToStringView()) < 0;
        });

        _firstMatches.assign(folders.size() + 1, 0);
        for (const uint32_t file : _matches) {
            ++_firstMatches[_fileFolders[file] + 1];
        }
        for (size_t i = 1; i < _firstMatches.size(); ++i) {
            _firstMatches[i] += _firstMatches[i - 1];
        }
    }

    bool AssetTree::AppendSection(const AssetCatalog& catalog, AssetTreeSection section, Span<const PoolString> paths, size_t limit) {
        const Span<const AssetFile> files = catalog.GetFiles();
        const size_t header = _rows.size();
        _rows.push_back({section, AssetTreeRowKind::Header});
        size_t listed = 0;
        for (const PoolString path : paths) {
            if (listed == limit) {
                break;
            }
            const auto* found = eastl::find_if(files.begin(), files.end(), [path](const AssetFile& file) { return file.path == path; });
            if (found != files.end()) {
                _rows.push_back({section, AssetTreeRowKind::File, 0, static_cast<uint32_t>(found - files.begin())});
                ++listed;
            }
        }
        if (listed == 0) {
            _rows.resize(header);
        }
        return listed != 0;
    }

    void AssetTree::AppendFolders(const AssetCatalog& catalog, bool allOpen) {
        const Span<const AssetFolder> folders = catalog.GetFolders();
        _expanded.assign(folders.size(), false);
        _filesDue.clear();
        // The catalog has a folder before what is inside it, so the walk meets the subfolders of a folder before its own files are due
        for (uint32_t i = 0; i < folders.size(); ++i) {
            const uint32_t depth = folders[i].depth;
            while (!_filesDue.empty() && folders[_filesDue.back()].depth >= depth) {
                AppendFiles(catalog, _filesDue.back());
                _filesDue.pop_back();
            }
            if (depth == 0 && _mounts.insert(folders[i].path).second) {
                _open.insert(folders[i].path);
            }
            if (_counts[i] == 0 || (_parents[i] != kNoFolder && !_expanded[_parents[i]])) {
                continue;
            }
            const bool open = allOpen || IsOpen(folders[i].path);
            _rows.push_back({AssetTreeSection::All, AssetTreeRowKind::Folder, depth, i, _counts[i], open});
            _expanded[i] = open;
            if (open) {
                _filesDue.push_back(i);
            }
        }
        while (!_filesDue.empty()) {
            AppendFiles(catalog, _filesDue.back());
            _filesDue.pop_back();
        }
    }

    void AssetTree::AppendFiles(const AssetCatalog& catalog, uint32_t folder) {
        const uint32_t depth = catalog.GetFolders()[folder].depth + 1;
        for (uint32_t i = _firstMatches[folder]; i < _firstMatches[folder + 1]; ++i) {
            _rows.push_back({AssetTreeSection::All, AssetTreeRowKind::File, depth, _matches[i]});
        }
    }

}  // namespace BECore
