#include <BECore/Scene/Streaming/StreamingPlan.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A world that loads and drops at once what the plan says
        struct PlannedWorld {
            StreamingPlan plan;
            Vector<WorldPiece> pieces;
            StreamingDistances distances;
            StreamingSelection selection;
            Vector<bool> held;

            void Add(const Vec3d& place, float radius = 0.0f) {
                WorldPiece piece;
                piece.place = place;
                piece.radius = radius;
                pieces.push_back(piece);
                held.push_back(false);
            }

            /// Selects for @p focus and answers what is held afterwards, in the plan's order
            Vector<size_t> At(const Vec3d& focus) {
                plan.Select(pieces, focus, distances, [this](size_t index) { return static_cast<bool>(held[index]); }, selection);
                Vector<size_t> answer;
                for (const StreamingWanted& wanted : selection.wanted) {
                    held[wanted.piece] = true;
                    answer.push_back(wanted.piece);
                }
                for (const size_t index : selection.dropped) {
                    held[index] = false;
                }
                return answer;
            }

            /// Moves @p focus to @p goal in short steps, selecting at each, and answers what is held there
            Vector<size_t> Walk(Vec3d& focus, const Vec3d& goal) {
                constexpr double kStep = 5.0;
                while ((goal - focus).Length() > kStep) {
                    focus = focus + (goal - focus).Normalized() * kStep;
                    At(focus);
                }
                focus = goal;
                return At(focus);
            }
        };

    }  // namespace

    TEST(StreamingPlanTest, NearestEdgeFirstAndEqualOnesByIndex) {
        PlannedWorld world;
        world.distances.loadDistance = 25.0f;
        world.Add({30.0, 0.0, 0.0});
        world.Add({0.0, 0.0, 10.0});
        world.Add({-10.0, 0.0, 0.0});
        world.Add({40.0, 0.0, 0.0}, 35.0f);

        EXPECT_EQ(world.At({}), (Vector<size_t>{3, 1, 2}));
    }

    TEST(StreamingPlanTest, WhatThePathReachesIsOrderedFromTheFocusOutwards) {
        PlannedWorld world;
        world.distances.loadDistance = 5.0f;
        world.distances.pathAhead = 500.0f;
        world.plan.SetPath(Array<Vec3d, 2>{Vec3d{0.0, 0.0, 0.0}, Vec3d{1000.0, 0.0, 0.0}});
        world.Add({400.0, 0.0, 0.0}, 10.0f);
        world.Add({100.0, 0.0, 0.0}, 10.0f);
        world.Add({300.0, 0.0, 0.0}, 50.0f);  // the deepest inside the window, not the nearest to the focus

        EXPECT_EQ(world.At({}), (Vector<size_t>{1, 2, 0}));
    }

    TEST(StreamingPlanTest, AFocusAtTheBorderChangesNothing) {
        PlannedWorld world;
        world.distances.loadDistance = 10.0f;
        world.distances.unloadMargin = 5.0f;
        world.Add({});

        EXPECT_TRUE(world.At({10.5, 0.0, 0.0}).empty());
        EXPECT_EQ(world.At({10.0, 0.0, 0.0}), (Vector<size_t>{0}));
        for (const double x : {11.0, 9.0, 15.0, 10.5}) {
            EXPECT_EQ(world.At({x, 0.0, 0.0}), (Vector<size_t>{0})) << x;
            EXPECT_TRUE(world.selection.dropped.empty()) << x;
        }
        EXPECT_TRUE(world.At({15.5, 0.0, 0.0}).empty());
        EXPECT_EQ(world.selection.dropped, (Vector<size_t>{0}));
        EXPECT_TRUE(world.At({11.0, 0.0, 0.0}).empty());
    }

    TEST(StreamingPlanTest, ThePathWindowLoadsAheadAndDropsBehind) {
        PlannedWorld world;
        world.distances.loadDistance = 5.0f;
        world.distances.pathAhead = 100.0f;
        world.distances.pathBehind = 50.0f;
        world.plan.SetPath(Array<Vec3d, 2>{Vec3d{0.0, 0.0, 0.0}, Vec3d{1000.0, 0.0, 0.0}});
        for (int i = 0; i <= 6; ++i) {
            world.Add({i * 50.0, 0.0, 0.0});
        }
        world.Add({60.0, 0.0, 40.0});  // beside the path, further than it loads

        Vec3d focus{};
        EXPECT_EQ(world.At(focus), (Vector<size_t>{0, 1, 2}));
        EXPECT_EQ(world.Walk(focus, {100.0, 0.0, 0.0}), (Vector<size_t>{2, 1, 3, 4}));
    }

    TEST(StreamingPlanTest, APathThatCrossesItselfDoesNotJump) {
        // Out along X, around, and back across the first leg at (50, 0, 0)
        Vector<Vec3d> path = {{0.0, 0.0, 0.0}, {100.0, 0.0, 0.0}, {100.0, 0.0, 50.0}, {50.0, 0.0, 50.0}, {50.0, 0.0, -50.0}};
        PlannedWorld world;
        world.distances.loadDistance = 5.0f;
        world.distances.unloadMargin = 2.0f;
        world.distances.pathAhead = 40.0f;
        world.distances.pathBehind = 10.0f;
        world.plan.SetPath(path);
        world.Add({75.0, 0.0, 0.0});    // ahead of the crossing on the first leg
        world.Add({50.0, 0.0, -30.0});  // ahead of it on the last one

        const Vec3d crossing{50.0, 0.0, 0.0};
        Vec3d focus{};
        world.At(focus);
        EXPECT_EQ(world.Walk(focus, crossing), (Vector<size_t>{0}));
        world.Walk(focus, path[1]);
        world.Walk(focus, path[2]);
        world.Walk(focus, path[3]);
        EXPECT_EQ(world.Walk(focus, crossing), (Vector<size_t>{1}));

        // A corridor that an app extends as it goes keeps where its focus is
        path.push_back({50.0, 0.0, -80.0});
        world.plan.SetPath(path);
        EXPECT_EQ(world.At(focus), (Vector<size_t>{1}));
    }

    TEST(StreamingPlanTest, ATeleportIsFoundAnywhereOnThePath) {
        PlannedWorld world;
        world.distances.loadDistance = 5.0f;
        world.distances.pathAhead = 40.0f;
        world.distances.pathBehind = 30.0f;
        // There and back, so that the far end of the path lies near its start
        world.plan.SetPath(Array<Vec3d, 4>{Vec3d{0.0, 0.0, 0.0}, Vec3d{500.0, 0.0, 0.0}, Vec3d{500.0, 0.0, 100.0}, Vec3d{0.0, 0.0, 100.0}});
        world.Add({20.0, 0.0, 100.0});

        EXPECT_TRUE(world.At({}).empty());
        EXPECT_EQ(world.At({0.0, 0.0, 100.0}), (Vector<size_t>{0}));
    }

    TEST(StreamingPlanTest, PlacesKeepTheirPrecisionFarFromZero) {
        PlannedWorld world;
        world.distances.loadDistance = 10.0f;
        world.Add({40000.0, 0.0, -30000.0});

        EXPECT_TRUE(world.At({40010.001, 0.0, -30000.0}).empty());
        EXPECT_EQ(world.At({40009.999, 0.0, -30000.0}), (Vector<size_t>{0}));
    }

    TEST(StreamingPlanTest, ABudgetAdmitsTheNearestAndCountsASharedAssetOnce) {
        PlannedWorld world;
        world.distances.loadDistance = 100.0f;
        world.distances.unloadMargin = 10.0f;
        world.Add({0.0, 0.0, 0.0}, 2.0f);
        world.Add({20.0, 0.0, 0.0});
        world.Add({30.0, 0.0, 0.0});
        world.Add({40.0, 0.0, 0.0});
        const Array<uint64_t, 3> bytes{60, 30, 50};  // asset 0 is shared by the first two pieces
        const Array<uint32_t, 1> shared{0};
        const Array<uint32_t, 2> withOwn{0, 1};
        const Array<uint32_t, 1> big{2};
        const auto assetsOf = [&](size_t piece) -> Span<const uint32_t> {
            if (piece == 1) {
                return {withOwn.data(), withOwn.size()};
            }
            return piece == 2 ? Span<const uint32_t>(big.data(), big.size()) : Span<const uint32_t>(shared.data(), shared.size());
        };
        const auto admit = [&](const Vec3d& focus, uint64_t budget) {
            world.At(focus);
            world.plan.Admit(world.selection, budget, world.distances.unloadMargin, {bytes.data(), bytes.size()}, assetsOf);
            Vector<size_t> answer;
            for (const StreamingWanted& wanted : world.selection.wanted) {
                answer.push_back(wanted.piece);
            }
            return answer;
        };

        EXPECT_EQ(admit({}, 0), (Vector<size_t>{0, 1, 2, 3})) << "no budget leaves all";
        world.held.assign(world.held.size(), false);

        // 60 and 30 more; the third does not fit, the fourth costs nothing more
        EXPECT_EQ(admit({}, 90), (Vector<size_t>{0, 1, 3}));
        EXPECT_EQ(admit({}, 1), (Vector<size_t>{0})) << "the piece the focus is in stays whatever it takes";
        EXPECT_EQ(world.selection.dropped, (Vector<size_t>{1, 2, 3}));
    }

    TEST(StreamingPlanTest, AHeldPieceIsNotPushedOutByOneThatIsBarelyNearer) {
        PlannedWorld world;
        world.distances.loadDistance = 100.0f;
        world.distances.unloadMargin = 10.0f;
        world.Add({-20.0, 0.0, 0.0});
        world.Add({20.0, 0.0, 0.0});
        const Array<uint64_t, 2> bytes{10, 10};
        const Array<uint32_t, 2> assets{0, 1};
        const auto assetsOf = [&](size_t piece) { return Span<const uint32_t>(assets.data() + piece, 1); };
        world.held[0] = true;
        const auto admitted = [&](double focus) {
            world.plan.Select(world.pieces, {focus, 0.0, 0.0}, world.distances, [&world](size_t piece) { return static_cast<bool>(world.held[piece]); }, world.selection);
            world.plan.Admit(world.selection, 10, world.distances.unloadMargin, {bytes.data(), bytes.size()}, assetsOf);
            return world.selection.wanted.size() == 1 ? world.selection.wanted.front().piece : world.pieces.size();
        };

        EXPECT_EQ(admitted(4.0), 0u) << "the other is 8 nearer, within the margin";
        EXPECT_EQ(admitted(6.0), 1u) << "12 nearer is beyond it";
    }

}  // namespace BECore::Tests
