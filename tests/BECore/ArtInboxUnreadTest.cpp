#include <BECore/File/File.h>
#include <Common/FakeArtGenGpuServer.h>
#include <Common/LockedFile.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuLogin.h>
#include <Widgets/ArtGen/Inbox/ArtInbox.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <Widgets/EditorLayout/EditorFileLock.h>
#include <gtest/gtest.h>

// An inbox.json that cannot be read now is not one with no marks, and it holds the marks of every editor over the project
namespace BECore::Tests {

    namespace {

        using std::chrono::seconds;

        constexpr StringView kUrl = "https://build.example.org";
        constexpr StringView kBrokenState = "oops";

        class ArtInboxUnreadTest : public ::testing::Test {
        protected:
            void SetUp() override {
                Put("x/a.png", 1, "pawn");
                Put("y/b.png", 2, "rook");
                Put("y/c.png", 3, "rook");
            }

            void Put(StringView file, int64_t seed, StringView subject) {
                ASSERT_TRUE(WriteFileAtomically((Out() / file).View(), StringView("pixels")).has_value());
                const String stem(file.substr(0, file.rfind('.')));
                const String record = Format(R"({{"date":"2026-11-{:02}T10:00:00+00:00","preset":"wood","seed":{},"subject":"{}"}})", seed, seed, subject);
                ASSERT_TRUE(WriteFileAtomically((Out() / Format("{}.artgen.json", stem)).View(), StringView(record)).has_value());
            }

            Path Root(const char* name = nullptr) const {
                return name != nullptr ? Path(_folder.PathOf(name)) : _folder.Root();
            }

            Path Out() const {
                return _folder.Root() / kArtGenOutFolder;
            }

            Path State() const {
                return Out() / ArtInboxState::kFileName;
            }

            static String IdOf(const ArtInbox& inbox, StringView subject) {
                const auto it = std::find_if(inbox.Orders().begin(), inbox.Orders().end(), [subject](const ArtInboxOrder& order) { return StringView(order.subject) == subject; });
                EXPECT_TRUE(it != inbox.Orders().end());
                return it != inbox.Orders().end() ? it->id : String();
            }

            /// The two calls a held file needs: the first notes the trouble, the second is the try
            void TryAgain(ArtInbox& inbox) {
                inbox.Update(_now);
                _now += UserFileRetry::kWait;
                inbox.Update(_now);
            }

            TestTempFolder _folder{"art_inbox_unread"};
            UserFileRetry::Clock::time_point _now;
        };

    }  // namespace

    TEST_F(ArtInboxUnreadTest, AStateHeldAtTheProjectKeepsEveryMarkAndTakesTheNewOne) {
        String pawn;
        String rook;
        {
            ArtInbox before;
            before.SetRoot(Root().View());
            pawn = IdOf(before, "pawn");
            rook = IdOf(before, "rook");
            ASSERT_TRUE(before.SetChoice(StringView(rook), 2, ArtInboxChoice::Chosen).has_value());
            ASSERT_TRUE(before.SetChoice(StringView(rook), 3, ArtInboxChoice::Rejected).has_value());
            ASSERT_TRUE(before.NoteFetched("s1").has_value());
        }
        const String kept = ReadFile(State());
        LockedFile lock(State());
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        ArtInbox inbox;
        inbox.SetRoot(Root().View());
        EXPECT_FALSE(inbox.IsRead());
        EXPECT_FALSE(inbox.GetNotice().empty());

        const auto marked = inbox.MarkSeen(StringView(pawn));
        EXPECT_FALSE(marked.has_value());
        EXPECT_TRUE(inbox.IsSeen(StringView(pawn)));
        TryAgain(inbox);
        EXPECT_FALSE(inbox.IsRead());

        lock.Unlock();
        EXPECT_EQ(ReadFile(State()), kept);
        _now += UserFileRetry::kWait;
        inbox.Update(_now);

        EXPECT_TRUE(inbox.IsRead());
        EXPECT_TRUE(inbox.GetNotice().empty());
        ArtInbox reloaded;
        reloaded.SetRoot(Root().View());
        for (const ArtInbox* seen : {&inbox, &reloaded}) {
            EXPECT_TRUE(seen->IsSeen(StringView(pawn)));
            const ArtInboxOrder& order = Require(seen->Find(StringView(rook)));
            EXPECT_TRUE(seen->IsChosen(order, 2));
            EXPECT_TRUE(seen->IsRejected(StringView(rook), 3));
            EXPECT_TRUE(seen->State().IsFetched("s1"));
        }
    }

    TEST_F(ArtInboxUnreadTest, TwoEditorsOverOneProjectKeepEachOthersMarks) {
        ArtInbox first;
        ArtInbox second;
        first.SetRoot(Root().View());
        second.SetRoot(Root().View());
        const String pawn = IdOf(first, "pawn");
        const String rook = IdOf(first, "rook");

        ASSERT_TRUE(first.SetChoice(StringView(pawn), 1, ArtInboxChoice::Chosen).has_value());
        ASSERT_TRUE(second.SetChoice(StringView(rook), 2, ArtInboxChoice::Rejected).has_value());

        ArtInbox third;
        third.SetRoot(Root().View());
        for (const ArtInbox* seen : {&second, &third}) {
            EXPECT_TRUE(seen->IsChosen(Require(seen->Find(StringView(pawn))), 1));
            EXPECT_TRUE(seen->IsRejected(StringView(rook), 2));
        }
    }

    TEST_F(ArtInboxUnreadTest, MarksOfAProjectLeftAreWrittenThereLater) {
        const Path other = Root("other");
        ArtInbox inbox;
        inbox.SetRoot(Root().View());
        const String pawn = IdOf(inbox, "pawn");
        const String rook = IdOf(inbox, "rook");
        ASSERT_TRUE(inbox.MarkSeen(StringView(pawn)).has_value());
        LockedFile lock(State());
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        EXPECT_FALSE(inbox.MarkSeen(StringView(rook)).has_value());

        inbox.SetRoot(other.View());
        lock.Unlock();
        TryAgain(inbox);

        ArtInbox reloaded;
        reloaded.SetRoot(Root().View());
        EXPECT_TRUE(reloaded.IsSeen(StringView(pawn)));
        EXPECT_TRUE(reloaded.IsSeen(StringView(rook)));
        EXPECT_FALSE(PathExists(other / kArtGenOutFolder / ArtInboxState::kFileName));
    }

    TEST_F(ArtInboxUnreadTest, WhatIsUnwrittenGetsALastTry) {
        String pawn;
        String rook;
        Optional<LockedFile> lock;
        {
            ArtInbox inbox;
            inbox.SetRoot(Root().View());
            pawn = IdOf(inbox, "pawn");
            rook = IdOf(inbox, "rook");
            ASSERT_TRUE(inbox.MarkSeen(StringView(pawn)).has_value());
            lock.emplace(State());
            if (!lock->IsLocked()) {
                GTEST_SKIP() << kCannotLockMessage;
            }
            EXPECT_FALSE(inbox.MarkSeen(StringView(rook)).has_value());
            lock->Unlock();
        }
        ArtInbox reloaded;
        reloaded.SetRoot(Root().View());
        EXPECT_TRUE(reloaded.IsSeen(StringView(rook)));
    }

    TEST_F(ArtInboxUnreadTest, ABrokenStateNeverReplacesAnOlderCopy) {
        ASSERT_TRUE(WriteFileAtomically((Out() / "inbox.json.bad").View(), StringView("first")).has_value());
        ASSERT_TRUE(WriteFileAtomically(State().View(), kBrokenState).has_value());

        ArtInbox inbox;
        inbox.SetRoot(Root().View());

        EXPECT_EQ(ReadFile(Out() / "inbox.json.bad"), "first");
        EXPECT_EQ(ReadFile(Out() / "inbox.json.bad.2"), String(kBrokenState));
        EXPECT_TRUE(inbox.IsRead());
        EXPECT_NE(StringView(inbox.GetNotice()).find("inbox.json.bad.2"), StringView::npos);
    }

    TEST_F(ArtInboxUnreadTest, AFailedSaveAfterAMoveAsideLosesNoMark) {
        const Path other = Root("other");
        // What a save writes first: a folder of that name makes every save fail
        const Path blocker = Out() / "inbox.json.tmp";
        ArtInbox inbox;
        inbox.SetRoot(Root().View());
        const String pawn = IdOf(inbox, "pawn");
        const String rook = IdOf(inbox, "rook");
        ASSERT_TRUE(inbox.SetChoice(StringView(rook), 2, ArtInboxChoice::Chosen).has_value());
        ASSERT_TRUE(inbox.NoteFetched("s1").has_value());
        ASSERT_TRUE(WriteFileAtomically(State().View(), kBrokenState).has_value());
        MakeDirectory(blocker);

        EXPECT_FALSE(inbox.MarkSeen(StringView(pawn)).has_value());
        EXPECT_FALSE(PathExists(State()));
        EXPECT_EQ(ReadFile(Out() / "inbox.json.bad"), String(kBrokenState));

        // Leaving the project and coming back reads the state again, with no file to read
        inbox.SetRoot(other.View());
        inbox.SetRoot(Root().View());
        EXPECT_TRUE(inbox.IsChosen(Require(inbox.Find(StringView(rook))), 2));
        TryAgain(inbox);
        RemoveDirectory(blocker);
        _now += UserFileRetry::kWait;
        inbox.Update(_now);

        EXPECT_NE(StringView(inbox.GetNotice()).find("inbox.json.bad"), StringView::npos);
        ArtInbox reloaded;
        reloaded.SetRoot(Root().View());
        EXPECT_TRUE(reloaded.IsSeen(StringView(pawn)));
        EXPECT_TRUE(reloaded.IsChosen(Require(reloaded.Find(StringView(rook))), 2));
        EXPECT_TRUE(reloaded.State().IsFetched("s1"));
    }

    TEST_F(ArtInboxUnreadTest, AFileWrittenAfterTheMoveAsideIsTheBaseAgain) {
        const Path blocker = Out() / "inbox.json.tmp";
        ArtInbox inbox;
        inbox.SetRoot(Root().View());
        const String pawn = IdOf(inbox, "pawn");
        const String rook = IdOf(inbox, "rook");
        ASSERT_TRUE(inbox.SetChoice(StringView(rook), 2, ArtInboxChoice::Chosen).has_value());
        ASSERT_TRUE(WriteFileAtomically(State().View(), kBrokenState).has_value());
        MakeDirectory(blocker);
        EXPECT_FALSE(inbox.MarkSeen(StringView(pawn)).has_value());
        RemoveDirectory(blocker);
        {
            ArtInbox other;
            other.SetRoot(Root().View());
            ASSERT_TRUE(other.NoteFetched("s2").has_value());
        }

        TryAgain(inbox);

        ArtInbox reloaded;
        reloaded.SetRoot(Root().View());
        EXPECT_TRUE(reloaded.IsSeen(StringView(pawn)));
        EXPECT_TRUE(reloaded.State().IsFetched("s2"));
        EXPECT_EQ(reloaded.State().Find(StringView(rook)), nullptr);
    }

    TEST_F(ArtInboxUnreadTest, ABrokenStateIsNotMovedWhileAnotherEditorHoldsTheLock) {
        ASSERT_TRUE(WriteFileAtomically(State().View(), kBrokenState).has_value());
        auto acquired = EditorFileLock::Acquire(ArtInboxState::LockFileOf(Root()));
        ASSERT_TRUE(acquired.has_value());
        Optional<EditorFileLock> held(std::move(*acquired));

        ArtInbox inbox;
        inbox.SetRoot(Root().View());

        EXPECT_FALSE(inbox.IsRead());
        EXPECT_EQ(ReadFile(State()), String(kBrokenState));
        EXPECT_FALSE(PathExists(Out() / "inbox.json.bad"));

        held.reset();
        TryAgain(inbox);

        EXPECT_TRUE(inbox.IsRead());
        EXPECT_EQ(ReadFile(Out() / "inbox.json.bad"), String(kBrokenState));
    }

    TEST_F(ArtInboxUnreadTest, ReadingAProjectWithNoStateMakesNothing) {
        ArtInbox inbox;
        inbox.SetRoot(Root().View());
        EXPECT_FALSE(PathExists(ArtInboxState::LockFileOf(Root())));

        const Path empty = Root("empty");
        MakeDirectory(empty);
        inbox.SetRoot(empty.View());

        EXPECT_TRUE(inbox.IsRead());
        EXPECT_FALSE(PathExists(empty / kArtGenOutFolder));
    }

    TEST_F(ArtInboxUnreadTest, APickWithNothingToNoteMakesNoStateFile) {
        ArtGenSet set;
        set.name = "pieces";
        set.created = "2026-11-17T10:00:00Z";
        set.preset = "wood";
        ArtGenSetJob job;
        job.name = "knight";
        job.subject = "a knight";
        job.state = ArtGenSetJobState::Done;
        job.variants.push_back({100, "knight/knight_100.png", "knight/knight_100.artgen.json", "image"});
        set.jobs.push_back(std::move(job));
        ASSERT_TRUE(WriteManifest(_folder.Root(), set).has_value());
        Put("pieces/knight/knight_100.png", 4, "a knight");
        ArtInbox inbox;
        inbox.SetRoot(Root().View());

        ASSERT_TRUE(inbox.NotePicked("pieces", "knight", 100).has_value());

        EXPECT_FALSE(PathExists(State()));
    }

    TEST_F(ArtInboxUnreadTest, TheServersReaderAsksForNothingWhileTheStateIsHeld) {
        // The reader takes by itself only the orders made for the folder of the project
        const Path project = Root("project");
        const Path state = project / kArtGenOutFolder / ArtInboxState::kFileName;
        {
            ArtInbox before;
            before.SetRoot(project.View());
            ASSERT_TRUE(before.NoteFetched("o1").has_value());
        }
        const Path user = Root("user");
        MakeDirectory(user);
        ArtGenGpuLogin login;
        login.url = String(kUrl);
        login.token = TodoSecret(String(kArtGenGpuTestToken));
        ASSERT_TRUE(WriteArtGenGpuLogin(user, login).has_value());
        LockedFile lock(state);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        ArtInbox inbox;
        inbox.SetRoot(project.View());
        auto transport = MakeUnique<FakeArtGenGpuServer>();
        FakeArtGenGpuServer& server = *transport;
        server.Answer(ArtGenGpuMethod::Get, kArtGenGpuOrdersPath, 200,
                      R"({"orders": [{"id": "o1", "key": "a", "app": "project", "state": "done"}, {"id": "o2", "key": "b", "app": "project", "state": "done"}]})");
        ArtInboxServer reader(inbox, std::move(transport), user);
        ArtGenGpuClock::time_point serverNow;
        const auto pump = [&](seconds wait) {
            serverNow += wait;
            for (int frame = 0; frame < 12; ++frame) {
                reader.Tick(serverNow, kUrl, 1);
            }
        };
        const auto asked = [&server](StringView path) {
            return std::count_if(server.GetSeen().begin(), server.GetSeen().end(), [path](const FakeArtGenGpuServer::Seen& seen) { return StringView(seen.path) == path; });
        };

        pump(seconds(0));
        pump(seconds(120));
        EXPECT_TRUE(server.GetSeen().empty());

        lock.Unlock();
        TryAgain(inbox);
        pump(seconds(120));
        EXPECT_EQ(asked(ArtGenGpuOrderPath("o1")), 0);
        EXPECT_EQ(asked(ArtGenGpuOrderPath("o2")), 1);
    }

}  // namespace BECore::Tests
