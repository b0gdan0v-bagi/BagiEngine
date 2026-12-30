#include <BECore/File/File.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/Inbox/ArtInbox.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ArtInboxTest : public ::testing::Test {
        protected:
            /// A file of `artgen/out/` and, when @p record is given, the record beside it
            void Put(StringView file, StringView record = {}, StringView bytes = "pixels") {
                const Path path = Out() / file;
                ASSERT_TRUE(WriteFileAtomically(path.View(), bytes).has_value());
                if (!record.empty()) {
                    const String stem(file.substr(0, file.rfind('.')));
                    ASSERT_TRUE(WriteFileAtomically((Out() / Format("{}.artgen.json", stem)).View(), record).has_value());
                }
            }

            static String Record(int64_t seed, StringView subject, StringView extra = {}) {
                return Format(R"({{"date":"2026-11-{:02}T10:00:00+00:00","preset":"wood","seed":{},"subject":"{}"{}}})", 1 + seed % 20, seed, subject, extra);
            }

            Path Out() const {
                return _folder.Root() / kArtGenOutFolder;
            }

            const ArtInboxOrder& OrderOf(const Vector<ArtInboxOrder>& orders, StringView folder, StringView subject) {
                const auto it = std::find_if(orders.begin(), orders.end(), [&](const ArtInboxOrder& order) { return StringView(order.folder) == folder && StringView(order.subject) == subject; });
                EXPECT_TRUE(it != orders.end()) << String(folder).c_str();
                static const ArtInboxOrder kNone;
                return it != orders.end() ? *it : kNone;
            }

            String Root() const {
                return String(_folder.Root().View());
            }

            TestTempFolder _folder{"art_inbox"};
        };

    }  // namespace

    TEST_F(ArtInboxTest, ListsTheFoldersOfEverySource) {
        Put("gpu-7/a.png", Record(1, "pawn"));
        Put("service/pawn_2.png", Record(2, "pawn"));
        Put("service/rook_3.png", Record(3, "rook", R"(,"provider":"gemini","app":"other")"));
        Put("ci-4/knock.flac", Record(4, "knock"));
        Put("picked/king_1.glb", Record(5, "king", R"(,"modelFile":{"path":"app/4/king.glb"})"));

        const Vector<ArtInboxOrder> orders = ScanArtInbox(_folder.Root());

        ASSERT_EQ(orders.size(), 5u);
        EXPECT_EQ(OrderOf(orders, "gpu-7", "pawn").source, ArtInboxSource::Gpu);
        EXPECT_EQ(OrderOf(orders, "service", "pawn").source, ArtInboxSource::Computer);
        EXPECT_EQ(OrderOf(orders, "service", "rook").source, ArtInboxSource::Provider);
        EXPECT_EQ(OrderOf(orders, "service", "rook").sourceTitle, "Gemini");
        EXPECT_EQ(OrderOf(orders, "service", "rook").app, "other");
        EXPECT_EQ(OrderOf(orders, "ci-4", "knock").source, ArtInboxSource::Ci);
        EXPECT_EQ(OrderOf(orders, "ci-4", "knock").kind, "audio");
        EXPECT_EQ(OrderOf(orders, "picked", "king").source, ArtInboxSource::Ci);
        EXPECT_EQ(OrderOf(orders, "picked", "king").kind, "model");
        // Newest first
        EXPECT_EQ(orders.front().subject, "king");
        EXPECT_EQ(orders.back().folder, "gpu-7");
        // The ids do not move between scans
        EXPECT_EQ(ScanArtInbox(_folder.Root()).front().id, orders.front().id);
    }

    TEST_F(ArtInboxTest, ASetGivesOneOrderPerJobAndItsCopiesAreNotListedAgain) {
        const String record = Record(100, "a knight");
        Put("gpu-9/knight_100.png", record);
        ArtGenSet set;
        set.name = "pieces";
        set.created = "2026-11-17T10:00:00Z";
        set.preset = "wood";
        ArtGenSetJob job;
        job.name = "knight";
        job.subject = "a knight";
        job.state = ArtGenSetJobState::Done;
        job.variants.push_back({100, "knight/knight_100.png", "knight/knight_100.artgen.json", "image"});
        job.pick = 100;
        set.jobs.push_back(std::move(job));
        ASSERT_TRUE(WriteManifest(_folder.Root(), set).has_value());
        Put("pieces/knight/knight_100.png", record);

        ArtInbox inbox;
        inbox.SetRoot(StringView(Root()));

        ASSERT_EQ(inbox.Orders().size(), 1u);
        const ArtInboxOrder& order = inbox.Orders().front();
        EXPECT_EQ(order.set, "pieces");
        EXPECT_EQ(order.job, "knight");
        EXPECT_EQ(inbox.ChosenOf(order), Optional<int64_t>(100));
    }

    TEST_F(ArtInboxTest, WhatDoesNotReadIsLeftOut) {
        Put("x/good.png", Record(1, "good"));
        Put("x/broken.png", "{not json");
        Put("x/seedless.png", R"({"subject":"s"})");
        Put("x/model.raw.glb", Record(2, "raw"));
        ASSERT_TRUE(WriteFileAtomically((Out() / "x/gone.artgen.json").View(), StringView(Record(3, "gone"))).has_value());

        const Vector<ArtInboxOrder> orders = ScanArtInbox(_folder.Root());

        ASSERT_EQ(orders.size(), 1u);
        EXPECT_EQ(orders.front().subject, "good");
    }

    TEST_F(ArtInboxTest, ASeedTwiceKeepsTheNewest) {
        Put("x/old.png", R"({"date":"2026-11-01T00:00:00Z","seed":1,"subject":"s"})");
        Put("x/new.png", R"({"date":"2026-11-02T00:00:00Z","seed":1,"subject":"s"})");

        const Vector<ArtInboxOrder> orders = ScanArtInbox(_folder.Root());

        ASSERT_EQ(orders.size(), 1u);
        ASSERT_EQ(orders.front().variants.size(), 1u);
        EXPECT_TRUE(StringView(orders.front().variants.front().path).ends_with("new.png"));
    }

    TEST_F(ArtInboxTest, SeenChoiceAndAcceptSurviveAReload) {
        Put("x/a.png", Record(1, "s"));
        Put("x/b.png", Record(2, "s"));
        String id;
        {
            ArtInbox inbox;
            inbox.SetRoot(StringView(Root()));
            ASSERT_EQ(inbox.Orders().size(), 1u);
            id = inbox.Orders().front().id;
            EXPECT_FALSE(inbox.IsSeen(StringView(id)));
            ASSERT_TRUE(inbox.MarkSeen(StringView(id)).has_value());
            ASSERT_TRUE(inbox.SetChoice(StringView(id), 2, ArtInboxChoice::Rejected).has_value());
            // Choosing a rejected variant takes the rejection back, and one order has one choice
            ASSERT_TRUE(inbox.SetChoice(StringView(id), 2, ArtInboxChoice::Chosen).has_value());
            EXPECT_FALSE(inbox.IsRejected(StringView(id), 2));
            ASSERT_TRUE(inbox.SetChoice(StringView(id), 1, ArtInboxChoice::Rejected).has_value());
            ASSERT_TRUE(inbox.NoteAccepted(StringView(id), 2, "pawn").has_value());
            EXPECT_FALSE(inbox.SetChoice(StringView(id), 77, ArtInboxChoice::Chosen).has_value());
        }
        ArtInbox reloaded;
        reloaded.SetRoot(StringView(Root()));

        const ArtInboxOrder& order = Require(reloaded.Find(StringView(id)));
        EXPECT_TRUE(reloaded.IsSeen(StringView(id)));
        EXPECT_EQ(reloaded.ChosenOf(order), Optional<int64_t>(2));
        EXPECT_TRUE(reloaded.IsRejected(StringView(id), 1));
        EXPECT_EQ(Require(reloaded.State().Find(StringView(id))).accepted, "pawn");

        // Without a seed the whole order is rejected
        ASSERT_TRUE(reloaded.SetChoice(StringView(id), {}, ArtInboxChoice::Rejected).has_value());
        EXPECT_TRUE(reloaded.IsRejected(StringView(id), 2));
        EXPECT_EQ(reloaded.ChosenOf(Require(reloaded.Find(StringView(id)))), Optional<int64_t>());
    }

    TEST_F(ArtInboxTest, AStateWithOneChoicePerOrderStillReads) {
        Put("x/a.png", Record(1, "s"));
        Put("x/b.png", Record(2, "s"));
        const String id = ScanArtInbox(_folder.Root()).front().id;
        ASSERT_TRUE(WriteFileAtomically((Out() / "inbox.json").View(), StringView(Format(R"({{"orders":{{"{}":{{"chosen":2,"seen":true}}}}}})", id))).has_value());

        ArtInbox inbox;
        inbox.SetRoot(StringView(Root()));

        EXPECT_EQ(inbox.ChosenOf(Require(inbox.Find(StringView(id)))), Optional<int64_t>(2));
        EXPECT_TRUE(inbox.IsSeen(StringView(id)));
    }

    TEST_F(ArtInboxTest, ALaterVariantMakesASeenOrderNewAgain) {
        Put("x/a.png", Record(1, "s"));
        ArtInbox inbox;
        inbox.SetRoot(StringView(Root()));
        const String id = inbox.Orders().front().id;
        ASSERT_TRUE(inbox.MarkSeen(StringView(id)).has_value());

        Put("x/b.png", Record(2, "s"));
        inbox.Rescan();
        EXPECT_FALSE(inbox.IsSeen(StringView(id)));

        ASSERT_TRUE(inbox.MarkSeen(StringView(id)).has_value());
        ArtInbox reloaded;
        reloaded.SetRoot(StringView(Root()));
        EXPECT_TRUE(reloaded.IsSeen(StringView(id)));
    }

    TEST_F(ArtInboxTest, AMarkWithoutSeedsStaysSeenUntilItIsSeenAgain) {
        Put("x/a.png", Record(1, "s"));
        Put("x/b.png", Record(2, "s"));
        const String id = ScanArtInbox(_folder.Root()).front().id;
        ASSERT_TRUE(WriteFileAtomically((Out() / "inbox.json").View(), StringView(Format(R"({{"orders":{{"{}":{{"seen":true}}}}}})", id))).has_value());
        ArtInbox inbox;
        inbox.SetRoot(StringView(Root()));
        EXPECT_TRUE(inbox.IsSeen(StringView(id)));

        // Looking at the order writes the seeds, so the next variant makes it new
        ASSERT_TRUE(inbox.MarkSeen(StringView(id)).has_value());
        Put("x/c.png", Record(3, "s"));
        inbox.Rescan();

        EXPECT_FALSE(inbox.IsSeen(StringView(id)));
    }

    TEST_F(ArtInboxTest, ASetRowsMarkIsTakenAwayAndStaysAway) {
        const String record = Record(100, "a knight");
        ArtGenSet set;
        set.name = "pieces";
        set.created = "2026-11-17T10:00:00Z";
        set.preset = "wood";
        ArtGenSetJob job;
        job.name = "knight";
        job.subject = "a knight";
        job.state = ArtGenSetJobState::Done;
        job.variants.push_back({100, "knight/knight_100.png", "knight/knight_100.artgen.json", "image"});
        job.pick = 100;
        set.jobs.push_back(std::move(job));
        ASSERT_TRUE(WriteManifest(_folder.Root(), set).has_value());
        Put("pieces/knight/knight_100.png", record);
        String id;
        {
            ArtInbox inbox;
            inbox.SetRoot(StringView(Root()));
            ASSERT_EQ(inbox.Orders().size(), 1u);
            id = inbox.Orders().front().id;
            ASSERT_TRUE(inbox.SetChoice(StringView(id), 100, ArtInboxChoice::None).has_value());
        }
        ArtInbox reloaded;
        reloaded.SetRoot(StringView(Root()));

        const ArtInboxOrder& order = Require(reloaded.Find(StringView(id)));
        EXPECT_EQ(reloaded.ChosenOf(order), Optional<int64_t>());
        EXPECT_EQ(order.setPick, Optional<int64_t>(100));
    }

    TEST_F(ArtInboxTest, AStateThatDoesNotReadIsSetAside) {
        Put("x/a.png", Record(1, "s"));
        ASSERT_TRUE(WriteFileAtomically((Out() / "inbox.json").View(), StringView("oops")).has_value());

        ArtInbox inbox;
        inbox.SetRoot(StringView(Root()));

        EXPECT_TRUE(IsFile(Out() / "inbox.json.bad"));
        EXPECT_EQ(inbox.Orders().size(), 1u);
    }

}  // namespace BECore::Tests
