#include <BECore/File/File.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/Inbox/ArtInboxSync.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The merge of an order of the server `7`, whose files are `_server`
        class ArtInboxSyncTest : public ::testing::Test {
        protected:
            void Put(StringView file, StringView record) {
                const Path path = _folder.Root() / kArtGenOutFolder / file;
                ASSERT_TRUE(WriteFileAtomically(path.View(), StringView("bytes")).has_value());
                const String stem(file.substr(0, file.rfind('.')));
                ASSERT_TRUE(WriteFileAtomically((_folder.Root() / kArtGenOutFolder / Format("{}.artgen.json", stem)).View(), record).has_value());
            }

            static String Record(int64_t seed) {
                return Format(R"({{"preset":"wood","seed":{},"subject":"pawn"}})", seed);
            }

            /// Two pictures, seeds 1 and 2, as the files 0 and 1 of the server
            void OpenPictures() {
                Put("gpu-7/pawn_1.png", Record(1));
                Put("gpu-7/pawn_2.png", Record(2));
                _server = {File(0, "pawn_1.png"), File(1, "pawn_2.png")};
                _inbox.SetRoot(_folder.Root().View());
            }

            static ArtGenGpuFile File(uint32_t n, StringView name) {
                ArtGenGpuFile file;
                file.n = n;
                file.name = String(name);
                return file;
            }

            const ArtInboxOrder& Order() const {
                return Back(_inbox.Orders());
            }

            StringView Id() const {
                return StringView(Order().id);
            }

            ArtInboxSyncPlan Plan() const {
                return PlanArtInboxSync(_inbox, Order(), "7", _server);
            }

            /// What a look that found @p plan does before its `POST`
            void Look(const ArtInboxSyncPlan& plan) {
                ASSERT_TRUE(_inbox.ApplyServerChoices(Id(), plan.apply, plan.agreed).has_value());
            }

            /// The server takes the `POST` of @p plan
            void Take(const ArtInboxSyncPlan& plan) {
                for (const ArtGenGpuFileChoice& choice : plan.post) {
                    ASSERT_LT(choice.n, _server.size());
                    _server[choice.n].choice = choice.choice;
                }
                ASSERT_TRUE(_inbox.ApplyServerChoices(Id(), {}, plan.sent).has_value());
            }

            void Sync() {
                const ArtInboxSyncPlan plan = Plan();
                Look(plan);
                Take(plan);
            }

            void Choose(int64_t seed, ArtInboxChoice choice = ArtInboxChoice::Chosen) {
                ASSERT_TRUE(_inbox.SetChoice(Id(), seed, choice).has_value());
            }

            bool IsPending() const {
                return IsArtInboxSyncPending(_inbox, Order(), "7");
            }

            TestTempFolder _folder{"art_inbox_sync"};
            ArtInbox _inbox;
            Vector<ArtGenGpuFile> _server;
        };

    }  // namespace

    TEST_F(ArtInboxSyncTest, WhatWasChosenBeforeTheServerWasToldIsSentOnce) {
        OpenPictures();
        Choose(2);
        Choose(1, ArtInboxChoice::Rejected);
        EXPECT_TRUE(IsPending());

        Sync();

        EXPECT_EQ(_server[0].choice, ArtGenGpuChoice::Rejected);
        EXPECT_EQ(_server[1].choice, ArtGenGpuChoice::Chosen);
        EXPECT_FALSE(IsPending());
        EXPECT_TRUE(Plan().post.empty());
    }

    TEST_F(ArtInboxSyncTest, AMarkAndAnUnmarkOfTheWebPageAreTaken) {
        OpenPictures();
        _server[1].choice = ArtGenGpuChoice::Chosen;

        const ArtInboxSyncPlan marked = Plan();
        EXPECT_TRUE(marked.post.empty());
        Look(marked);
        EXPECT_EQ(_inbox.ChosenOf(Order()), Optional<int64_t>(2));
        EXPECT_FALSE(IsPending());

        _server[1].choice = ArtGenGpuChoice::None;
        Sync();
        EXPECT_EQ(_inbox.ChosenOf(Order()), Optional<int64_t>());
        EXPECT_EQ(_server[1].choice, ArtGenGpuChoice::None);
    }

    TEST_F(ArtInboxSyncTest, AVariantChangedOnBothSidesKeepsTheWordSaidHere) {
        OpenPictures();
        Choose(1);
        Sync();
        _server[0].choice = ArtGenGpuChoice::Rejected;
        Choose(1, ArtInboxChoice::None);

        Sync();

        EXPECT_EQ(_server[0].choice, ArtGenGpuChoice::None);
        EXPECT_EQ(_inbox.WordOf(Order(), 1), ArtInboxChoice::None);
    }

    TEST_F(ArtInboxSyncTest, SeveralChosenOnTheServerStayUntilOneIsChosenHere) {
        OpenPictures();
        _server[0].choice = ArtGenGpuChoice::Chosen;
        _server[1].choice = ArtGenGpuChoice::Chosen;
        Sync();
        Sync();
        EXPECT_TRUE(_inbox.IsChosen(Order(), 1));
        EXPECT_TRUE(_inbox.IsChosen(Order(), 2));

        Choose(2);
        Sync();

        EXPECT_EQ(_server[0].choice, ArtGenGpuChoice::None);
        EXPECT_EQ(_server[1].choice, ArtGenGpuChoice::Chosen);
    }

    TEST_F(ArtInboxSyncTest, AMarkChangedWhileThePostFlewIsSentAgain) {
        OpenPictures();
        Choose(1);
        const ArtInboxSyncPlan flying = Plan();
        Look(flying);
        Choose(2);
        Take(flying);
        EXPECT_TRUE(IsPending());

        Sync();

        EXPECT_EQ(_server[0].choice, ArtGenGpuChoice::None);
        EXPECT_EQ(_server[1].choice, ArtGenGpuChoice::Chosen);
    }

    TEST_F(ArtInboxSyncTest, AMarkOnAModelsPictureCountsForTheModel) {
        Put("gpu-7/king_1.glb", Record(1));
        _server = {File(0, "king_1.glb"), File(1, "king_1.png")};
        _server[1].choice = ArtGenGpuChoice::Chosen;
        _inbox.SetRoot(_folder.Root().View());

        Sync();

        EXPECT_TRUE(_inbox.IsChosen(Order(), 1));
        EXPECT_EQ(_server[0].choice, ArtGenGpuChoice::Chosen);
    }

    TEST_F(ArtInboxSyncTest, ASetRowTravelsByItsCopyAndAWordOfTheServerLeavesTheManifest) {
        ArtGenSet set;
        set.name = "pieces";
        set.created = "2026-11-17T10:00:00Z";
        set.preset = "wood";
        ArtGenSetJob job;
        job.name = "knight";
        job.subject = "pawn";
        job.state = ArtGenSetJobState::Done;
        job.variants.push_back({1, "knight/knight_1.png", "knight/knight_1.artgen.json", "image"});
        job.pick = 1;
        set.jobs.push_back(std::move(job));
        ASSERT_TRUE(WriteManifest(_folder.Root(), set).has_value());
        Put("pieces/knight/knight_1.png", Record(1));
        // The server named the file otherwise than the set does
        Put("gpu-7/pawn_1.png", Record(1));
        _server = {File(0, "pawn_1.png")};
        _inbox.SetRoot(_folder.Root().View());
        ASSERT_EQ(_inbox.Orders().size(), 1u);

        Sync();
        EXPECT_EQ(_server[0].choice, ArtGenGpuChoice::Chosen);

        _server[0].choice = ArtGenGpuChoice::Rejected;
        Sync();

        EXPECT_TRUE(_inbox.IsRejected(Id(), 1));
        EXPECT_EQ(Require(LoadSets(_folder.Root()).front().jobs.front().pick), 1);
    }

}  // namespace BECore::Tests
