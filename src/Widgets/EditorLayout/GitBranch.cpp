#include "GitBranch.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>

namespace BECore {

    namespace {

        constexpr StringView kBranchRefPrefix = "ref: refs/heads/";
        constexpr StringView kGitDirPrefix = "gitdir:";
        constexpr StringView kGitEntryName = ".git";
        constexpr StringView kHeadFileName = "HEAD";
        constexpr StringView kRefPrefix = "ref:";
        constexpr StringView kRefsDirectory = "refs/";
        constexpr StringView kPackedRefsFileName = "packed-refs";
        constexpr StringView kCommonDirectoryFileName = "commondir";
        constexpr size_t kMaxRefFileBytes = 256 * 1024;
        constexpr size_t kMaxPackedRefsBytes = 16 * 1024 * 1024;
        constexpr StringView kBlank = " \t\r\n";
        constexpr size_t kSha1HexLength = 40;
        constexpr size_t kSha256HexLength = 64;

        StringView Trim(StringView text) {
            const size_t first = text.find_first_not_of(kBlank);
            if (first == StringView::npos) {
                return {};
            }
            return text.substr(first, text.find_last_not_of(kBlank) - first + 1);
        }

        bool IsHexId(StringView text) {
            if (text.size() != kSha1HexLength && text.size() != kSha256HexLength) {
                return false;
            }
            return std::ranges::all_of(text, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
        }

        /// The folder with HEAD for the `.git` entry @p gitEntry of @p repositoryRoot; empty when it is neither a folder nor a gitdir file
        Path ResolveGitDirectory(const Path& gitEntry, const Path& repositoryRoot) {
            const Optional<FileInfo> info = GetFileInfo(gitEntry);
            if (info && info->kind == FileKind::Directory) {
                return gitEntry;
            }
            if (!info || info->kind != FileKind::File) {
                return {};
            }
            const auto content = ReadTextFile(gitEntry);
            if (!content) {
                return {};
            }
            const StringView line = Trim(*content);
            if (!line.starts_with(kGitDirPrefix)) {
                return {};
            }
            const StringView target = Trim(line.substr(kGitDirPrefix.size()));
            if (target.empty()) {
                return {};
            }
            const Path targetPath(target);
            return targetPath.IsAbsolute() ? targetPath : (repositoryRoot / targetPath).LexicallyNormal();
        }

        /// The git directory of the repository that contains @p startDirectory (walking up like git does); empty when there is none
        Path FindGitDirectory(const Path& startDirectory) {
            // AbsolutePath("") is the working folder, which is not what an empty start means
            if (startDirectory.Empty()) {
                return {};
            }
            std::expected<String, String> absolute = AbsolutePath(startDirectory);
            if (!absolute) {
                return {};
            }
            Path directory(std::move(*absolute));
            while (true) {
                const Path gitEntry = directory / kGitEntryName;
                if (GetFileInfo(gitEntry)) {
                    return ResolveGitDirectory(gitEntry, directory);
                }
                const Path parent = directory.Parent();
                if (parent.Empty() || parent == directory) {
                    return {};
                }
                directory = parent;
            }
        }

        /// A ref name that stays inside `refs/`: a HEAD file is text on disk and must not walk out of the git directory
        bool IsSafeRefName(StringView name) {
            if (!name.starts_with(kRefsDirectory) || name.find("..") != StringView::npos || name.find('\\') != StringView::npos || name.find(':') != StringView::npos) {
                return false;
            }
            return name.find("//") == StringView::npos && !name.ends_with('/');
        }

        /// The commit id (40 or 64 hex digits) a ref file holds; empty for anything else
        String ReadLooseRef(const Path& file) {
            const auto content = ReadTextFile(file, kMaxRefFileBytes);
            if (!content) {
                return {};
            }
            const StringView line = Trim(*content);
            return IsHexId(line) ? String(line) : String();
        }

        /// The commit id of @p refName in the `packed-refs` file of @p gitDirectory; empty when it is not there
        String ReadPackedRef(const Path& gitDirectory, StringView refName) {
            const auto content = ReadTextFile(gitDirectory / kPackedRefsFileName, kMaxPackedRefsBytes);
            if (!content) {
                return {};
            }
            StringView rest(*content);
            while (!rest.empty()) {
                const size_t lineEnd = rest.find('\n');
                const StringView line = Trim(rest.substr(0, lineEnd));
                rest = lineEnd == StringView::npos ? StringView() : rest.substr(lineEnd + 1);
                // `#` is the header, `^` the peeled commit of the tag line above
                const size_t space = line.find(' ');
                if (line.empty() || line.front() == '#' || line.front() == '^' || space == StringView::npos) {
                    continue;
                }
                if (Trim(line.substr(space + 1)) == refName && IsHexId(line.substr(0, space))) {
                    return String(line.substr(0, space));
                }
            }
            return {};
        }

        /// The folder that holds the refs: a linked worktree's git directory names the main one in its `commondir` file
        Path CommonGitDirectory(const Path& gitDirectory) {
            const auto content = ReadTextFile(gitDirectory / kCommonDirectoryFileName, kMaxRefFileBytes);
            if (!content) {
                return gitDirectory;
            }
            const StringView target = Trim(*content);
            if (target.empty()) {
                return gitDirectory;
            }
            const Path targetPath(target);
            return targetPath.IsAbsolute() ? targetPath : (gitDirectory / targetPath).LexicallyNormal();
        }

    }  // namespace

    String ParseGitHead(StringView text) {
        const StringView line = Trim(text);
        if (line.starts_with(kBranchRefPrefix)) {
            const StringView name = line.substr(kBranchRefPrefix.size());
            return String(name.data(), name.size());
        }
        if (IsHexId(line)) {
            return String(line.data(), kShortCommitLength);
        }
        return {};
    }

    String ReadGitBranch(const Path& startDirectory) {
        const Path gitDirectory = FindGitDirectory(startDirectory);
        if (gitDirectory.Empty()) {
            return {};
        }
        const auto head = ReadTextFile(gitDirectory / kHeadFileName);
        return head ? ParseGitHead(*head) : String();
    }

    String ReadGitCommit(const Path& startDirectory) {
        const Path gitDirectory = FindGitDirectory(startDirectory);
        if (gitDirectory.Empty()) {
            return {};
        }
        const auto head = ReadTextFile(gitDirectory / kHeadFileName, kMaxRefFileBytes);
        if (!head) {
            return {};
        }
        const StringView line = Trim(*head);
        String commit;
        if (line.starts_with(kRefPrefix)) {
            const StringView refName = Trim(line.substr(kRefPrefix.size()));
            if (!IsSafeRefName(refName)) {
                return {};
            }
            const Path commonDirectory = CommonGitDirectory(gitDirectory);
            // A branch of a linked worktree lives in the common directory; a ref the worktree has of its own (bisect) is in its own
            for (const Path* directory : {&gitDirectory, &commonDirectory}) {
                commit = ReadLooseRef(*directory / refName);
                if (commit.empty()) {
                    commit = ReadPackedRef(*directory, refName);
                }
                if (!commit.empty()) {
                    break;
                }
            }
        } else if (IsHexId(line)) {
            commit = String(line);
        }
        if (commit.empty()) {
            return {};
        }
        commit.resize(kCommitLength);
        return commit;
    }

    Path EngineRepositoryStart() {
        const auto layers = CoreManager::GetFileSystem().GetMountLayers(MountPoints::config);
        if (!layers.empty() && !layers.front().Parent().Empty()) {
            return layers.front().Parent();
        }
        const std::expected<String, String> current = CurrentDirectory();
        return current ? Path(*current) : Path();
    }

}  // namespace BECore
