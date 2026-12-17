#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/GitBranch.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSha1 = "0123456789abcdef0123456789abcdef01234567";
        constexpr const char* kSha256 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

        class GitBranchTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _root = TestTempDirectory("GitBranch");
                MakeEmptyDirectory(_root);
            }

            void TearDown() override {
                RemoveDirectory(_root);
            }

            Path _root;
        };

    }  // namespace

    TEST_F(GitBranchTest, ParseABranch) {
        EXPECT_EQ(ParseGitHead("ref: refs/heads/main"), "main");
        EXPECT_EQ(ParseGitHead("ref: refs/heads/games/mahjong"), "games/mahjong");
    }

    TEST_F(GitBranchTest, ParseABranchWithSlashes) {
        EXPECT_EQ(ParseGitHead("ref: refs/heads/todo/editor-look-2"), "todo/editor-look-2");
    }

    TEST_F(GitBranchTest, ParseIgnoresLineEndsAndSpaces) {
        EXPECT_EQ(ParseGitHead("ref: refs/heads/main\n"), "main");
        EXPECT_EQ(ParseGitHead("ref: refs/heads/main\r\n"), "main");
        EXPECT_EQ(ParseGitHead("  ref: refs/heads/main \n\n"), "main");
        EXPECT_EQ(ParseGitHead(Format("{}\r\n", kSha1).c_str()), "0123456");
    }

    TEST_F(GitBranchTest, ParseADetachedHead) {
        EXPECT_EQ(ParseGitHead(kSha1), "0123456");
        EXPECT_EQ(ParseGitHead(kSha256), "0123456");
        EXPECT_EQ(ParseGitHead("ABCDEF0123456789ABCDEF0123456789ABCDEF01"), "ABCDEF0");
    }

    TEST_F(GitBranchTest, ParseGivesEmptyForAnythingElse) {
        EXPECT_EQ(ParseGitHead(""), "");
        EXPECT_EQ(ParseGitHead("\n"), "");
        EXPECT_EQ(ParseGitHead("garbage"), "");
        EXPECT_EQ(ParseGitHead("ref: refs/heads/"), "");
        EXPECT_EQ(ParseGitHead("ref: refs/tags/v1"), "");
        EXPECT_EQ(ParseGitHead("0123456789abcdef"), "");                           // a short id is not a HEAD
        EXPECT_EQ(ParseGitHead("0123456789abcdef0123456789abcdef0123456g"), "");   // 40 characters, one not hex
        EXPECT_EQ(ParseGitHead("0123456789abcdef0123456789abcdef012345678"), "");  // 41
        EXPECT_EQ(ParseGitHead("gitdir: ../x"), "");
    }

    TEST_F(GitBranchTest, ReadFromAGitDirectory) {
        WriteFile(_root / ".git" / "HEAD", "ref: refs/heads/todo/x\n");
        EXPECT_EQ(ReadGitBranch(_root), "todo/x");
    }

    TEST_F(GitBranchTest, ReadFromSeveralLevelsBelowTheRoot) {
        WriteFile(_root / ".git" / "HEAD", "ref: refs/heads/main\n");
        const Path deep = _root / "a" / "b" / "c";
        MakeDirectory(deep);
        EXPECT_EQ(ReadGitBranch(deep), "main");
    }

    TEST_F(GitBranchTest, ReadFromADetachedHead) {
        WriteFile(_root / ".git" / "HEAD", Format("{}\n", kSha1));
        EXPECT_EQ(ReadGitBranch(_root), "0123456");
    }

    TEST_F(GitBranchTest, ReadFollowsAnAbsoluteGitdirFile) {
        WriteFile(_root / "elsewhere" / "HEAD", "ref: refs/heads/games/mahjong\n");
        WriteFile(_root / "project" / ".git", Format("gitdir: {}\n", (_root / "elsewhere").View()));
        EXPECT_EQ(ReadGitBranch(_root / "project"), "games/mahjong");
    }

    TEST_F(GitBranchTest, ReadFollowsARelativeGitdirFile) {
        // The submodule shape: engine/.git is a file that points into the superproject's .git/modules
        WriteFile(_root / ".git" / "modules" / "engine" / "HEAD", "ref: refs/heads/todo/y\n");
        WriteFile(_root / "engine" / ".git", "gitdir: ../.git/modules/engine\n");
        const Path below = _root / "engine" / "config";
        MakeDirectory(below);
        EXPECT_EQ(ReadGitBranch(below), "todo/y");
    }

    TEST_F(GitBranchTest, ReadInANonAsciiCheckoutFolder) {
        const Path checkout = _root / "caf\xC3\xA9";
        WriteFile(checkout / ".git" / "HEAD", "ref: refs/heads/todo/folder\n");
        EXPECT_EQ(ReadGitBranch(checkout / "sub"), "todo/folder");

        WriteFile(checkout / ".git" / "modules" / "engine" / "HEAD", "ref: refs/heads/todo/relative\n");
        WriteFile(checkout / "engine" / ".git", "gitdir: ../.git/modules/engine\n");
        EXPECT_EQ(ReadGitBranch(checkout / "engine"), "todo/relative");

        WriteFile(checkout / "elsewhere" / "HEAD", "ref: refs/heads/todo/absolute\n");
        WriteFile(checkout / "linked" / ".git", Format("gitdir: {}\n", (checkout / "elsewhere").View()));
        EXPECT_EQ(ReadGitBranch(checkout / "linked"), "todo/absolute");
    }

    TEST_F(GitBranchTest, AnEmptyStartGivesEmpty) {
        EXPECT_EQ(ReadGitBranch(Path()), "");
    }

    TEST_F(GitBranchTest, ReadStopsAtTheNearestGitEntry) {
        WriteFile(_root / ".git" / "HEAD", "ref: refs/heads/outer\n");
        WriteFile(_root / "inner" / ".git" / "HEAD", "ref: refs/heads/inner\n");
        EXPECT_EQ(ReadGitBranch(_root / "inner"), "inner");
    }

    TEST_F(GitBranchTest, ReadGivesEmptyWithoutARepository) {
        // The read walks up past the temp folder, so a .git above it (a checkout holding the temp folder) is found first
        for (Path above = _root.Parent(); !above.Empty() && above != above.Parent(); above = above.Parent()) {
            if (PathExists(above / ".git")) {
                GTEST_SKIP() << "a .git above the temp folder: " << above.CStr();
            }
        }
        MakeDirectory(_root / "plain" / "dir");
        EXPECT_EQ(ReadGitBranch(_root / "plain" / "dir"), "");
    }

    TEST_F(GitBranchTest, ReadGivesEmptyForAMissingHead) {
        MakeDirectory(_root / ".git");
        EXPECT_EQ(ReadGitBranch(_root), "");
    }

    TEST_F(GitBranchTest, ReadGivesEmptyForABrokenGitdirFile) {
        WriteFile(_root / "a" / ".git", "not a pointer\n");
        EXPECT_EQ(ReadGitBranch(_root / "a"), "");
        WriteFile(_root / "b" / ".git", "gitdir: ../nowhere\n");
        EXPECT_EQ(ReadGitBranch(_root / "b"), "");
    }

    TEST_F(GitBranchTest, CommitFromALooseRef) {
        WriteFile(_root / ".git" / "HEAD", "ref: refs/heads/todo/x\n");
        WriteFile(_root / ".git" / "refs" / "heads" / "todo" / "x", Format("{}\n", kSha1));
        EXPECT_EQ(ReadGitCommit(_root), "0123456789ab");
        EXPECT_EQ(ReadGitCommit(_root).size(), kCommitLength);
    }

    TEST_F(GitBranchTest, CommitFromAPackedRef) {
        WriteFile(_root / ".git" / "HEAD", "ref: refs/heads/main\n");
        WriteFile(_root / ".git" / "packed-refs", Format("# pack-refs with: peeled fully-peeled sorted\n"
                                                         "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa refs/heads/maintenance\n"
                                                         "{} refs/heads/main\n"
                                                         "^bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\n",
                                                         kSha1));
        EXPECT_EQ(ReadGitCommit(_root), "0123456789ab");
    }

    TEST_F(GitBranchTest, ALooseRefWinsOverAPackedOne) {
        WriteFile(_root / ".git" / "HEAD", "ref: refs/heads/main\n");
        WriteFile(_root / ".git" / "refs" / "heads" / "main", "ffffffffffffffffffffffffffffffffffffffff\n");
        WriteFile(_root / ".git" / "packed-refs", Format("{} refs/heads/main\n", kSha1));
        EXPECT_EQ(ReadGitCommit(_root), "ffffffffffff");
    }

    TEST_F(GitBranchTest, CommitOfADetachedHead) {
        WriteFile(_root / ".git" / "HEAD", Format("{}\n", kSha256));
        EXPECT_EQ(ReadGitCommit(_root), "0123456789ab");
    }

    TEST_F(GitBranchTest, CommitInALinkedWorktreeReadsTheCommonDirectory) {
        // `git worktree add`: <repo>/.git/worktrees/w1 has HEAD and a commondir; the branch is in <repo>/.git/refs
        WriteFile(_root / "repo" / ".git" / "refs" / "heads" / "todo" / "w", Format("{}\n", kSha1));
        WriteFile(_root / "repo" / ".git" / "worktrees" / "w1" / "HEAD", "ref: refs/heads/todo/w\n");
        WriteFile(_root / "repo" / ".git" / "worktrees" / "w1" / "commondir", "../..\n");
        WriteFile(_root / "w1" / ".git", Format("gitdir: {}\n", (_root / "repo" / ".git" / "worktrees" / "w1").View()));
        EXPECT_EQ(ReadGitCommit(_root / "w1"), "0123456789ab");
        EXPECT_EQ(ReadGitBranch(_root / "w1"), "todo/w");
    }

    TEST_F(GitBranchTest, CommitInASubmoduleFollowsItsGitdirFile) {
        WriteFile(_root / ".git" / "modules" / "engine" / "HEAD", "ref: refs/heads/todo/y\n");
        WriteFile(_root / ".git" / "modules" / "engine" / "refs" / "heads" / "todo" / "y", Format("{}\n", kSha1));
        WriteFile(_root / "engine" / ".git", "gitdir: ../.git/modules/engine\n");
        EXPECT_EQ(ReadGitCommit(_root / "engine"), "0123456789ab");
    }

    TEST_F(GitBranchTest, CommitGivesEmptyWhereThereIsNothingToRead) {
        EXPECT_EQ(ReadGitCommit(Path()), "");

        MakeDirectory(_root / ".git");
        EXPECT_EQ(ReadGitCommit(_root), "") << "no HEAD";

        WriteFile(_root / ".git" / "HEAD", "ref: refs/heads/gone\n");
        EXPECT_EQ(ReadGitCommit(_root), "") << "a ref no file holds";
    }

    TEST_F(GitBranchTest, CommitGivesEmptyForAGarbageRef) {
        WriteFile(_root / ".git" / "HEAD", "ref: refs/heads/main\n");
        WriteFile(_root / ".git" / "refs" / "heads" / "main", "not a commit\n");
        EXPECT_EQ(ReadGitCommit(_root), "");

        WriteFile(_root / ".git" / "refs" / "heads" / "main", "0123456789abcdef\n");
        EXPECT_EQ(ReadGitCommit(_root), "") << "a short id";

        WriteFile(_root / ".git" / "HEAD", "garbage\n");
        EXPECT_EQ(ReadGitCommit(_root), "");
    }

    TEST_F(GitBranchTest, CommitDoesNotFollowARefOutOfTheRefsFolder) {
        WriteFile(_root / ".git" / "secret", Format("{}\n", kSha1));
        WriteFile(_root / ".git" / "HEAD", "ref: refs/../secret\n");
        EXPECT_EQ(ReadGitCommit(_root), "");
        WriteFile(_root / ".git" / "HEAD", "ref: secret\n");
        EXPECT_EQ(ReadGitCommit(_root), "");
    }

}  // namespace BECore::Tests
