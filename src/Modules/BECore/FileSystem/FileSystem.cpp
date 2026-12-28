#include "FileSystem.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        /// How many folders upward FindRootDirectory looks for the one that holds `config` before it gives up
        constexpr int kMaxRootSearchDepth = 10;

        constexpr size_t kFirstListedFiles = 128;

        struct MountedName {
            StringView mountPoint;  ///< the first segment, whether such a mount point exists or not
            StringView remainder;   ///< what follows its separator
        };

        MountedName SplitMountPoint(StringView virtualPath) {
            const size_t slash = virtualPath.find_first_of("/\\");
            if (slash == StringView::npos) {
                return {virtualPath, {}};
            }
            return {virtualPath.substr(0, slash), virtualPath.substr(slash + 1)};
        }

        /// IsConfinedVirtualPath with a word about a refusal: bad data must not look like a missing file
        bool AcceptVirtualPath(StringView virtualPath) {
            if (IsConfinedVirtualPath(virtualPath)) {
                return true;
            }
            LOG_WARNING("[FileSystem] Refused a virtual path that may leave its folder: '{}'", virtualPath);
            return false;
        }

        Path JoinLayer(const Path& layer, StringView remainder) {
            Path path = layer;
            if (!remainder.empty()) {
                path /= remainder;
            }
            return path;
        }

        bool PathExists(const Path& path) {
            return GetFileInfo(path.View()).has_value();
        }

        /// @p path with every link resolved; as given when it does not exist
        Path CanonicalOrSame(const Path& path) {
            std::expected<String, String> canonical = CanonicalPath(path.View());
            return canonical ? Path(eastl::move(*canonical)) : path;
        }

        /// Whether @p extension is one of @p extensions: byte by byte, case-insensitively
        bool MatchesExtension(StringView extension, Span<const StringView> extensions) {
            for (const StringView& target : extensions) {
                if (extension.size() != target.size()) {
                    continue;
                }
                bool same = true;
                for (size_t i = 0; i < extension.size(); ++i) {
                    if (std::tolower(static_cast<unsigned char>(extension[i])) != std::tolower(static_cast<unsigned char>(target[i]))) {
                        same = false;
                        break;
                    }
                }
                if (same) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    Path AbsoluteNormalPath(const Path& path) {
        if (path.Empty()) {
            return path;
        }
        std::expected<String, String> absolute = AbsolutePath(path.View());
        return absolute ? Path(eastl::move(*absolute)) : path;
    }

    bool IsConfinedVirtualPath(StringView virtualPath) {
        // The mount name ends at a `\` on every platform, also where a backslash is otherwise a name character
        const MountedName split = SplitMountPoint(virtualPath);
        return PathIsConfined(split.mountPoint) && (split.remainder.empty() || PathIsConfined(split.remainder));
    }

    void FileSystem::Initialize() {
        if (_roots.empty()) {
            AddContentRoot(FindRootDirectory());
        }

        // Lowest priority first, so the layer of the game lands above the engine's
        for (const Path& root : _roots) {
            for (const PoolString name : Array<PoolString, 2>{MountPoints::config, MountPoints::assets}) {
                const Path dirPath = root / name.ToStringView();
                if (IsDirectory(dirPath)) {
                    Mount(name, dirPath);
                }
            }
        }

        // Last, so the overlay is the top layer of both mount points even when no root has the folder
        if (!_overlay.Empty()) {
            for (const PoolString name : Array<PoolString, 2>{MountPoints::config, MountPoints::assets}) {
                const Path dirPath = _overlay / name.ToStringView();
                if (const auto made = CreateDirectories(dirPath.View()); !made) {
                    LOG_ERROR("[FileSystem] Content overlay: {}", made.error());
                    continue;
                }
                Mount(name, dirPath);
            }
        }
    }

    std::expected<void, String> FileSystem::CheckProjectFolder(const Path& folder) const {
        const Path normalized = AbsoluteNormalPath(folder);
        if (normalized.Empty() || !IsDirectory(normalized)) {
            return std::unexpected(Format("the project folder '{}' does not exist", folder.View()));
        }
        // With links resolved: a link to the engine's checkout would otherwise pass as a folder of its own
        const Path canonical = CanonicalOrSame(normalized);
        for (const Path& root : _roots) {
            if (root != _projectFolder && CanonicalOrSame(root).IsUnder(canonical)) {
                return std::unexpected(Format("'{}' cannot be a project: it is or holds the content root '{}'", normalized.View(), root.View()));
            }
        }
        return {};
    }

    std::expected<void, String> FileSystem::SetProjectFolder(const Path& folder) {
        if (auto fits = CheckProjectFolder(folder); !fits) {
            return fits;
        }
        const Path normalized = AbsoluteNormalPath(folder);
        for (const PoolString name : Array<PoolString, 2>{MountPoints::config, MountPoints::assets}) {
            if (const auto made = CreateDirectories((normalized / name.ToStringView()).View()); !made) {
                return std::unexpected(made.error());
            }
        }
        AddContentRoot(normalized);
        _projectFolder = normalized;
        return {};
    }

    std::expected<void, String> FileSystem::SetContentOverlay(const Path& folder) {
        if (folder.Empty()) {
            return std::unexpected(String("the content overlay folder is empty"));
        }
        const Path normalized = AbsoluteNormalPath(folder);
        if (auto made = CreateDirectories(normalized.View()); !made) {
            return std::unexpected(eastl::move(made.error()));
        }
        _overlay = normalized;
        return {};
    }

    Path FileSystem::WriteTarget(const Path& realFile) const {
        // The overlay is above the project's layers, so with both set it takes the writes
        const Path& target = _overlay.Empty() ? _projectFolder : _overlay;
        if (target.Empty()) {
            return realFile;
        }
        const Path file = AbsoluteNormalPath(realFile);
        if (file.IsUnder(target)) {
            return realFile;
        }

        // Held to the end: bestLayer points into the table
        const SharedLock lock(_mountLock.mutex);

        // The deepest layer wins when layers nest; the target's own layers were handled above
        const Path* bestLayer = nullptr;
        PoolString bestMount;
        for (const auto& [mount, layers] : _mountPoints) {
            for (const Path& layer : layers) {
                if (file.IsUnder(layer) && !file.Relative(layer).Empty() && (bestLayer == nullptr || layer.View().size() > bestLayer->View().size())) {
                    bestLayer = &layer;
                    bestMount = mount;
                }
            }
        }
        if (bestLayer == nullptr) {
            return realFile;
        }
        return target / bestMount.ToStringView() / file.Relative(*bestLayer).View();
    }

    void FileSystem::AddContentRoot(const Path& root) {
        if (root.Empty()) {
            return;
        }

        Path normalizedRoot = AbsoluteNormalPath(root);
        if (eastl::find(_roots.begin(), _roots.end(), normalizedRoot) != _roots.end()) {
            return;
        }

        _roots.push_back(normalizedRoot);
        _rootPath = _roots.back();
    }

    Vector<Path> FileSystem::GetProgramRoots() const {
        Vector<Path> roots = _roots;
        roots.erase(eastl::remove(roots.begin(), roots.end(), _projectFolder), roots.end());
        return roots;
    }

    void FileSystem::SetRootPath(const Path& rootPath) {
        _roots.clear();
        _rootPath.Clear();
        _projectFolder.Clear();
        {
            const LockGuard lock(_mountLock.mutex);
            _pickedFiles.clear();
        }
        AddContentRoot(rootPath);
    }

    bool FileSystem::Mount(PoolString virtualPath, const Path& realPath) {
        if (virtualPath.Empty()) {
            return false;
        }

        Path normalizedPath = AbsoluteNormalPath(realPath);
        if (!IsDirectory(normalizedPath)) {
            return false;
        }

        const LockGuard lock(_mountLock.mutex);
        auto& layers = _mountPoints[virtualPath];
        if (eastl::find(layers.begin(), layers.end(), normalizedPath) == layers.end()) {
            layers.push_back(eastl::move(normalizedPath));
        }
        return true;
    }

    void FileSystem::Unmount(PoolString virtualPath) {
        const LockGuard lock(_mountLock.mutex);
        _mountPoints.erase(virtualPath);
    }

    Path FileSystem::ResolvePath(StringView virtualPath) const {
        if (virtualPath.empty()) {
            return {};
        }

        if (PathIsAbsolute(virtualPath)) {
            Path path(virtualPath);
#ifdef _WIN32
            // Asking the disk about such a path makes Windows connect to the host it names and sign in there, and content data brings paths
            if (PathIsNetwork(virtualPath) && !LiesInContent(path)) {
                LOG_WARNING("[FileSystem] Refused a network or device path outside the content roots and the project: '{}'", virtualPath);
                return {};
            }
#endif
            return PathExists(path) ? path : Path{};
        }

        if (!AcceptVirtualPath(virtualPath)) {
            return {};
        }

        const MountedName name = SplitMountPoint(virtualPath);

        {
            const SharedLock lock(_mountLock.mutex);
            // Heterogeneous lookup: no allocation for the mount point; layers from the top
            auto it = _mountPoints.Find(name.mountPoint);

            if (it != _mountPoints.end()) {
                for (auto layer = it->second.rbegin(); layer != it->second.rend(); ++layer) {
                    Path fullPath = JoinLayer(*layer, name.remainder);

                    if (PathExists(fullPath)) {
                        return fullPath;
                    }
                }
            }
        }

        for (auto root = _roots.rbegin(); root != _roots.rend(); ++root) {
            Path rootFullPath = *root / virtualPath;
            if (PathExists(rootFullPath)) {
                return rootFullPath;
            }
        }

        std::expected<String, String> current = CurrentDirectory();
        if (current) {
            Path currentPath = Path(eastl::move(*current)) / virtualPath;
            if (PathExists(currentPath)) {
                return currentPath;
            }
        }

        return {};
    }

    Path FileSystem::ResolveContentPath(StringView virtualPath) const {
        // What is not absolute (on Windows a rooted path without a drive too) is held to the rule for virtual paths
        if (!PathIsAbsolute(virtualPath)) {
            return ResolvePath(virtualPath);
        }
        // The disk is given the folded form that was checked: POSIX would take a ".." after a link from the link's target
        Path path = Path(virtualPath).LexicallyNormal();
        if (!LiesInContent(path) && !IsPickedFile(path)) {
            LOG_WARNING("[FileSystem] Refused a content path outside the content roots and the project: '{}'", virtualPath);
            return {};
        }
        return PathExists(path) ? path : Path{};
    }

    void FileSystem::AllowPickedFile(const Path& file) {
        if (!file.IsAbsolute()) {
            return;
        }
        Path picked = file.LexicallyNormal();
        const LockGuard lock(_mountLock.mutex);
        if (eastl::find(_pickedFiles.begin(), _pickedFiles.end(), picked) == _pickedFiles.end()) {
            _pickedFiles.push_back(eastl::move(picked));
        }
    }

    bool FileSystem::IsPickedFile(const Path& path) const {
        const SharedLock lock(_mountLock.mutex);
        return eastl::find(_pickedFiles.begin(), _pickedFiles.end(), path) != _pickedFiles.end();
    }

    bool FileSystem::LiesInContent(const Path& path) const {
        const auto anyFolder = [this](const auto& holds) {
            if (eastl::any_of(_roots.begin(), _roots.end(), holds) || (!_overlay.Empty() && holds(_overlay))) {
                return true;
            }
            const SharedLock lock(_mountLock.mutex);
            for (const auto& [mount, layers] : _mountPoints) {
                if (eastl::any_of(layers.begin(), layers.end(), holds)) {
                    return true;
                }
            }
            return false;
        };
        // The stored spellings first; then what each folder is on the disk (a mapped drive is its share). The disk is never asked about @p path
        return anyFolder([&path](const Path& folder) { return path.IsUnder(folder); }) || anyFolder([&path](const Path& folder) { return path.IsUnder(CanonicalOrSame(folder)); });
    }

    bool FileSystem::Exists(StringView virtualPath) const {
        return !ResolvePath(virtualPath).Empty();
    }

    Path FileSystem::PathInTopLayer(StringView virtualPath) const {
        if (virtualPath.empty() || !AcceptVirtualPath(virtualPath)) {
            return {};
        }
        const MountedName name = SplitMountPoint(virtualPath);
        const SharedLock lock(_mountLock.mutex);
        auto it = _mountPoints.Find(name.mountPoint);
        if (it == _mountPoints.end() || it->second.empty()) {
            return {};
        }
        return JoinLayer(it->second.back(), name.remainder);
    }

    Path FileSystem::FindInTopLayer(PoolString mountPoint, StringView fileName) const {
        if (!PathIsConfined(fileName)) {
            if (!fileName.empty()) {
                LOG_WARNING("[FileSystem] Refused a file name that may leave its folder: '{}'", fileName);
            }
            return {};
        }
        const SharedLock lock(_mountLock.mutex);
        const auto it = _mountPoints.find(mountPoint);
        if (it == _mountPoints.end()) {
            return {};
        }
        for (auto layer = it->second.rbegin(); layer != it->second.rend(); ++layer) {
            Path path = *layer / fileName;
            if (IsRegularFile(path)) {
                return path;
            }
        }
        return {};
    }

    Path FileSystem::GetMountedPath(PoolString virtualPath) const {
        const SharedLock lock(_mountLock.mutex);
        auto it = _mountPoints.find(virtualPath);
        if (it != _mountPoints.end() && !it->second.empty()) {
            return it->second.back();
        }
        return {};
    }

    Vector<Path> FileSystem::GetMountLayers(PoolString virtualPath) const {
        const SharedLock lock(_mountLock.mutex);
        auto it = _mountPoints.find(virtualPath);
        if (it != _mountPoints.end()) {
            return it->second;
        }
        return {};
    }

    Vector<PoolString> FileSystem::EnumerateFiles(PoolString mountPoint, Span<const StringView> extensions) const {
        Vector<PoolString> result;

        // A copy, walked with no lock: a shared lock held over a tree walk stalls a writer and, behind a waiting writer, every new reader
        const Vector<Path> layers = GetMountLayers(mountPoint);
        if (layers.empty()) {
            return result;
        }

        const ScratchScope scratch;

        // The virtual text of each match, "<mount>/<relative path>", as the OS wrote the relative path: the order below needs its separators
        // and the backslash of a POSIX name is turned into a slash only after it. A file present in several layers is listed once.
        const StringView mountText = mountPoint.ToStringView();
        ArenaVector<ArenaString> files;
        // The arena keeps every block a growth leaves behind, so the first one already holds an ordinary folder of assets
        files.reserve(kFirstListedFiles);

        for (const Path& layer : layers) {
            const auto listed = WalkDirectory(layer.View(), WalkMode::Tree, [&](StringView relative, FileKind kind) {
                if (kind == FileKind::File && MatchesExtension(PathExtension(relative), extensions)) {
                    ArenaString& text = files.emplace_back();
                    text.reserve(mountText.size() + 1 + relative.size());
                    text.append(mountText.data(), mountText.size());
                    text.push_back('/');
                    text.append(relative.data(), relative.size());
                }
                return true;
            });
            if (!listed) {
                LOG_ERROR("FileSystem::EnumerateFiles: error opening '{}': {}", mountText, listed.error());
            }
        }

        const size_t relativeStart = mountText.size() + 1;
        const auto relativeOf = [relativeStart](const ArenaString& text) { return StringView(text.data() + relativeStart, text.size() - relativeStart); };
        eastl::sort(files.begin(), files.end(), [&](const ArenaString& left, const ArenaString& right) { return PathCompare(relativeOf(left), relativeOf(right)) < 0; });
        files.erase(eastl::unique(files.begin(), files.end(), [&](const ArenaString& left, const ArenaString& right) { return PathCompare(relativeOf(left), relativeOf(right)) == 0; }), files.end());

        // One batch: the names come from the disk, so the form that hashes them
        ArenaVector<StringView> views;
        views.reserve(files.size());
        for (ArenaString& text : files) {
            for (auto& ch : text) {
                if (ch == '\\') {
                    ch = '/';
                }
            }
            views.push_back(StringView(text.data(), text.size()));
        }
        result.resize(views.size());
        PoolString::InternBatch(Span<const StringView>(views.data(), views.size()), Span<PoolString>(result.data(), result.size()));

        return result;
    }

    Path FileSystem::FindRootDirectory() const {
        std::expected<String, String> working = CurrentDirectory();
        if (!working) {
            return {};
        }
        const Path current(eastl::move(*working));

        Path searchPath = current;
        for (int i = 0; i < kMaxRootSearchDepth; ++i) {
            if (IsDirectory(searchPath / "config")) {
                return searchPath;
            }

            Path parent = searchPath.Parent();
            if (parent.Empty() || parent == searchPath) {
                break;
            }
            searchPath = eastl::move(parent);
        }

        return current;
    }

}  // namespace BECore
