#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    /// Length of the short form of a commit id shown for a detached HEAD
    inline constexpr size_t kShortCommitLength = 7;

    /// Length of the commit id `ReadGitCommit` gives
    inline constexpr size_t kCommitLength = 12;

    /**
     * @brief The branch named by the text of a git `HEAD` file.
     *
     * `ref: refs/heads/<name>` gives `<name>` (it may hold slashes); a line of 40 (SHA-1) or 64 (SHA-256) hex digits, a detached
     * HEAD, gives its first kShortCommitLength characters; a trailing newline, CR and spaces around the line are ignored. Anything
     * else (garbage, an empty text, a `ref:` to something that is not a branch) gives an empty string.
     */
    [[nodiscard]] String ParseGitHead(StringView text);

    /**
     * @brief The branch (or the short commit id) of the repository that contains @p startDirectory; empty when there is none.
     *
     * Walks up from @p startDirectory to the first directory that has `.git` and reads its `HEAD`. A `.git` that is a file
     * (`gitdir: <path>`, the shape in a submodule or a worktree; a relative path is taken from the folder of that file) is followed.
     * Reads only `HEAD`, never throws; a shipped build has no repository above its content and gets an empty string.
     */
    [[nodiscard]] String ReadGitBranch(const Path& startDirectory);

    /**
     * @brief The first kCommitLength hex digits of the commit that `HEAD` of the repository containing @p startDirectory names; empty when none.
     *
     * Finds the repository like ReadGitBranch. `ref: refs/...` is followed through the loose ref file, then `packed-refs`, in the git directory
     * and, for a linked worktree, in the one its `commondir` names; a detached HEAD is its own id. Reads files only and never runs git, so a
     * broken or missing ref, a ref name that leaves `refs/` and a shipped build with no repository all give an empty string.
     */
    [[nodiscard]] String ReadGitCommit(const Path& startDirectory);

    /// Where the search for the engine's repository starts: the folder above the lowest layer of the `config` mount (the engine's own content),
    /// else the working directory. The status bar's branch and the Todo tab's commit read the same checkout through it.
    [[nodiscard]] Path EngineRepositoryStart();

}  // namespace BECore
