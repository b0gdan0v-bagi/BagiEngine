#include <BECore/Profiler/Alloc/AllocZoneTree.h>
#include <Common/AllocCheck.h>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        constexpr ProfileSite kZoneA{"A", "f", "a.cpp", 1, 0};
        constexpr ProfileSite kZoneB{"B", "g", "b.cpp", 2, 0};
        constexpr ProfileSite kZoneC{"C", "h", "c.cpp", 3, 0};

        // The table is over a hundred KB: on the heap, not on the stack
        UniquePtr<AllocZoneTree> MakeTree() {
            return MakeUnique<AllocZoneTree>();
        }

        Vector<AllocTreeRow> Rows(const AllocZoneTree& tree, AllocTreeSort sort = AllocTreeSort::Bytes) {
            Vector<AllocTreeRow> rows;
            tree.Collect(rows, sort);
            return rows;
        }

        /// The sites of @p rows with their depth, in the order of the rows: "A0 B1 ..."; the row outside every zone is "-"
        String Shape(const Vector<AllocTreeRow>& rows) {
            String shape;
            for (const AllocTreeRow& row : rows) {
                shape += Format("{}{}{}", shape.empty() ? "" : " ", row.site != nullptr ? row.site->name : "-", row.depth);
            }
            return shape;
        }

    }  // namespace

    TEST(AllocZoneTreeTest, OneSiteUnderTwoParentsIsTwoNodes) {
        auto tree = MakeTree();
        const auto a = tree->Enter({}, kZoneA);
        const auto underA = tree->Enter(a, kZoneC);
        const auto b = tree->Enter({}, kZoneB);
        const auto underB = tree->Enter(b, kZoneC);
        tree->AddSelf(underA.node, 20);
        tree->AddSelf(underB.node, 10);
        EXPECT_NE(underA.node, underB.node);
        EXPECT_EQ(tree->Enter(a, kZoneC).node, underA.node);

        const Vector<AllocTreeRow> rows = Rows(*tree);
        ASSERT_EQ(Shape(rows), "A0 C1 B0 C1");
        EXPECT_EQ(rows[1].calls, 2u);
        EXPECT_EQ(rows[1].bytes, 20u);
        EXPECT_EQ(rows[3].calls, 1u);
        EXPECT_EQ(rows[3].bytes, 10u);
    }

    TEST(AllocZoneTreeTest, ARowIsItsOwnAllocationsPlusEveryRowBelowIt) {
        auto tree = MakeTree();
        const auto a = tree->Enter({}, kZoneA);
        const auto b = tree->Enter(a, kZoneB);
        const auto c = tree->Enter(b, kZoneC);
        tree->AddSelf(a.node, 1);
        tree->AddSelf(b.node, 10);
        tree->AddSelf(c.node, 100);
        tree->AddSelf(c.node, 100);

        const Vector<AllocTreeRow> rows = Rows(*tree);
        ASSERT_EQ(Shape(rows), "A0 B1 C2");
        EXPECT_EQ(rows[0].selfCount, 1u);
        EXPECT_EQ(rows[0].selfBytes, 1u);
        EXPECT_EQ(rows[0].count, 4u);
        EXPECT_EQ(rows[0].bytes, 211u);
        EXPECT_EQ(rows[1].count, 3u);
        EXPECT_EQ(rows[1].bytes, 210u);
        EXPECT_EQ(rows[2].count, 2u);
        EXPECT_EQ(rows[2].bytes, 200u);
    }

    TEST(AllocZoneTreeTest, SiblingsAreOrderedByTheAskedNumberWithTheirChildrenUnderThem) {
        auto tree = MakeTree();
        const auto a = tree->Enter({}, kZoneA);  // one large block, below a child
        const auto underA = tree->Enter(a, kZoneC);
        const auto b = tree->Enter({}, kZoneB);  // many small ones
        tree->AddSelf(underA.node, 1000);
        for (int i = 0; i < 3; ++i) {
            tree->AddSelf(b.node, 1);
        }
        tree->AddSelf(AllocZoneTree::kRoot, 500);
        tree->AddSelf(AllocZoneTree::kRoot, 1);

        EXPECT_EQ(Shape(Rows(*tree, AllocTreeSort::Bytes)), "A0 C1 -0 B0");
        EXPECT_EQ(Shape(Rows(*tree, AllocTreeSort::Count)), "B0 -0 A0 C1");
    }

    TEST(AllocZoneTreeTest, DirectRecursionStaysInOneNodeAndCountsItsCalls) {
        auto tree = MakeTree();
        const auto first = tree->Enter({}, kZoneA);
        const auto second = tree->Enter(first, kZoneA);
        const auto third = tree->Enter(second, kZoneA);
        EXPECT_EQ(third.node, first.node);
        EXPECT_EQ(third.depth, first.depth);
        tree->AddSelf(third.node, 8);

        // Recursion through another zone is a path of its own
        const auto back = tree->Enter(tree->Enter(first, kZoneB), kZoneA);
        EXPECT_NE(back.node, first.node);

        const Vector<AllocTreeRow> rows = Rows(*tree);
        ASSERT_EQ(Shape(rows), "A0 B1 A2");
        EXPECT_EQ(rows[0].calls, 3u);
        EXPECT_EQ(rows[0].selfBytes, 8u);
    }

    TEST(AllocZoneTreeTest, AZoneBelowTheDepthCapChargesItsParentAndIsCounted) {
        auto tree = MakeTree();
        const Vector<ProfileSite> sites(AllocZoneTree::kMaxDepth + 1, kZoneA);
        AllocZoneTree::Position position;
        for (uint32_t i = 0; i < AllocZoneTree::kMaxDepth; ++i) {
            position = tree->Enter(position, sites[i]);
        }
        EXPECT_EQ(tree->GetDropped(), 0u);

        const auto below = tree->Enter(position, sites.back());
        EXPECT_EQ(below.node, position.node);
        EXPECT_EQ(below.depth, position.depth);
        EXPECT_EQ(tree->GetDropped(), 1u);
        tree->AddSelf(below.node, 8);

        const Vector<AllocTreeRow> rows = Rows(*tree);
        ASSERT_EQ(rows.size(), AllocZoneTree::kMaxDepth);
        EXPECT_EQ(rows.back().depth, AllocZoneTree::kMaxDepth - 1);
        EXPECT_EQ(rows.back().calls, 1u);
        EXPECT_EQ(rows.back().selfBytes, 8u);
        EXPECT_EQ(rows.front().bytes, 8u);
    }

    TEST(AllocZoneTreeTest, AFullTableChargesTheParentAndCountsTheZoneWhileKnownPathsStillWork) {
        auto tree = MakeTree();
        // Paths many times the table, so that no slot is left free: a path is refused after a few probes, not only by a full table
        const Vector<ProfileSite> sites(200, kZoneA);
        Vector<AllocZoneTree::Position> tops;
        for (const ProfileSite& site : sites) {
            tops.push_back(tree->Enter({}, site));
        }
        for (const AllocZoneTree::Position top : tops) {
            for (const ProfileSite& site : sites) {
                static_cast<void>(tree->Enter(top, site));
            }
        }
        ASSERT_EQ(Rows(*tree).size(), AllocZoneTree::kNodes - 1);

        const uint64_t dropped = tree->GetDropped();
        const auto refused = tree->Enter(tops.front(), kZoneB);
        EXPECT_EQ(refused.node, tops.front().node);
        EXPECT_EQ(refused.depth, tops.front().depth);
        EXPECT_EQ(tree->GetDropped(), dropped + 1);

        EXPECT_EQ(tree->Enter({}, sites[0]).node, tops.front().node);
        EXPECT_EQ(tree->GetDropped(), dropped + 1);
    }

    TEST(AllocZoneTreeTest, ResetZeroesTheCountersAndAHeldPositionStaysUsable) {
        auto tree = MakeTree();
        const auto a = tree->Enter({}, kZoneA);
        const auto b = tree->Enter(a, kZoneB);
        tree->AddSelf(b.node, 8);
        tree->Reset();
        EXPECT_TRUE(Rows(*tree).empty());

        // Zones still open across the reset: no call since it, and the allocations are theirs
        tree->AddSelf(b.node, 16);
        const Vector<AllocTreeRow> rows = Rows(*tree);
        ASSERT_EQ(Shape(rows), "A0 B1");
        EXPECT_EQ(rows[0].calls, 0u);
        EXPECT_EQ(rows[0].bytes, 16u);
        EXPECT_EQ(rows[1].calls, 0u);
        EXPECT_EQ(rows[1].selfBytes, 16u);
        EXPECT_EQ(tree->Enter(a, kZoneB).node, b.node);
    }

    TEST(AllocZoneTreeTest, TheRowOutsideEveryZoneAppearsOnlyWithAllocations) {
        auto tree = MakeTree();
        static_cast<void>(tree->Enter({}, kZoneA));
        EXPECT_EQ(Shape(Rows(*tree)), "A0");

        tree->AddSelf(AllocZoneTree::kRoot, 8);
        const Vector<AllocTreeRow> rows = Rows(*tree);
        ASSERT_EQ(Shape(rows), "-0 A0");
        EXPECT_STREQ(rows[0].ZoneLabel(), AllocSiteStats::kNoZone);
        EXPECT_EQ(rows[0].calls, 0u);
        EXPECT_EQ(rows[0].count, 1u);
        EXPECT_EQ(rows[0].bytes, 8u);
        EXPECT_EQ(rows[0].selfBytes, 8u);
    }

    TEST(AllocZoneTreeTest, ThreadsThatShareAPathAddUp) {
        constexpr uint64_t kRounds = 2000;
        constexpr uint64_t kThreads = 4;
        auto tree = MakeTree();
        const auto work = [&tree] {
            for (uint64_t i = 0; i < kRounds; ++i) {
                const auto a = tree->Enter({}, kZoneA);
                const auto b = tree->Enter(a, kZoneB);
                tree->AddSelf(b.node, 8);
            }
        };
        Array<std::thread, kThreads> threads;
        for (std::thread& thread : threads) {
            thread = std::thread(work);
        }
        for (std::thread& thread : threads) {
            thread.join();
        }

        const Vector<AllocTreeRow> rows = Rows(*tree);
        ASSERT_EQ(Shape(rows), "A0 B1");
        EXPECT_EQ(rows[0].calls, kThreads * kRounds);
        EXPECT_EQ(rows[1].calls, kThreads * kRounds);
        EXPECT_EQ(rows[1].count, kThreads * kRounds);
        EXPECT_EQ(rows[0].bytes, kThreads * kRounds * 8);
    }

    TEST(AllocZoneTreeTest, ASecondCollectIntoTheSameRowsAllocatesNothing) {
        auto tree = MakeTree();
        const auto a = tree->Enter({}, kZoneA);
        tree->AddSelf(tree->Enter(a, kZoneB).node, 8);
        tree->AddSelf(tree->Enter(a, kZoneC).node, 16);
        Vector<AllocTreeRow> rows;
        tree->Collect(rows, AllocTreeSort::Bytes);
        ExpectNoAllocations([&] { tree->Collect(rows, AllocTreeSort::Count); });
        EXPECT_EQ(rows.size(), 3u);
    }

}  // namespace BECore::Tests
