// A WorldStreamingComponent in a running scene: what it loads and drops, its holes, and what it leaves behind

#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Common/HeldWorkers.h>
#include <Common/LogRecorder.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <TaskSystem/TaskManager.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Node files are found in the config layers of the engine's file system, so the pieces of a test are files of a layer mounted over them
        class WorldStreamingTest : public ScriptSceneTest {
        protected:
            /// A spacing of the places far above the load distance, so that the focus has one piece at a time
            static constexpr double kApart = 100.0;

            WorldStreamingTest() : ScriptSceneTest("world_streaming") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                MakeEmptyDirectory(_dir / "nodes");
                const auto layers = CoreManager::GetFileSystem().GetMountLayers("config"_intern);
                _configLayers.assign(layers.begin(), layers.end());
                ASSERT_TRUE(CoreManager::GetFileSystem().Mount("config"_intern, _dir));
                WritePiece("world_cell", R"(<component type="TransformComponent" x="7" scaleX="2"/>)");
                WritePiece("world_bare", "");
                WriteFile(_dir / "nodes/world_broken.xml", "<node name=");
            }

            void TearDown() override {
                CoreManager::GetControlService().SetManualClock(false);
                _manager.Reset();
                // A mount point goes with all its layers: those of the engine come back
                CoreManager::GetFileSystem().Unmount("config"_intern);
                for (const Path& layer : _configLayers) {
                    CoreManager::GetFileSystem().Mount("config"_intern, layer);
                }
                ScriptSceneTest::TearDown();
            }

            void WritePiece(StringView name, StringView components) const {
                WriteFile(_dir / Format("nodes/{}.xml", name), Format(R"(<node contentVersion="{}" name="Cell"><components>{}</components></node>)", kContentVersion, components));
            }

            /// A scene with the focus at @p focusX and a world that follows it; @p more stands beside them
            void LoadWorld(float focusX = 0.0f, StringView more = {}) {
                Load(Format(R"(<node name="Focus" refId="Focus"><components><component type="TransformComponent" x="{}"/></components></node>)"
                            R"(<node name="World"><components><component type="WorldStreamingComponent" focus="Focus" loadDistance="10" unloadMargin="5"/></components></node>{})",
                            focusX, more));
            }

            /// A piece of the node file @p ref at @p x along the first axis
            void Add(double x, StringView ref = "nodes/world_cell", float radius = 2.0f) {
                World().AddPiece(PoolString::Intern(ref), Vec3d{x, 0.0, 0.0}, radius);
            }

            WorldStreamingComponent& World() {
                return Require(Node("World").GetComponent<WorldStreamingComponent>());
            }

            void MoveFocus(float x) {
                Require(Node("Focus").FindTransform()).SetPosition({x, 0.0f, 0.0f});
            }

            /// Frames until nothing is pending: the reads are the task system's
            void Settle() {
                if (HasFailure()) {
                    return;
                }
                Frame();
                EXPECT_TRUE(WaitUntil([&] {
                    Frame();
                    return World().IsSettled();
                }));
            }

            /// The names of the pieces in the scene, in tree order
            String Pieces() {
                String names;
                for (const auto& child : Node("World").GetChildren()) {
                    names += names.empty() ? "" : ", ";
                    names += child->GetName().CStr();
                }
                return names;
            }

            float XOf(StringView piece) {
                return Require(Node(piece).FindTransform()).GetPosition().x;
            }

        private:
            Vector<Path> _configLayers;
        };

    }  // namespace

    TEST_F(WorldStreamingTest, ThePiecesNearTheFocusAreShownAndThoseBehindLeave) {
        LoadWorld();
        Add(0.0);
        Add(kApart, "nodes/world_bare");

        Settle();
        EXPECT_EQ(Pieces(), "Cell 0");
        const SceneNode& piece = Node("Cell 0");
        EXPECT_TRUE(piece.IsGenerated());
        EXPECT_EQ(piece.GetSourceRef(), "nodes/world_cell"_intern);
        EXPECT_EQ(XOf("Cell 0"), 0.0f) << "the place replaces the position of the file";
        EXPECT_EQ(Require(piece.FindTransform()).GetScale().x, 2.0f) << "the rest of the transform is the file's";
        EXPECT_EQ(World().GetLoadedCount(), 1);

        MoveFocus(static_cast<float>(kApart));
        Settle();
        EXPECT_EQ(Pieces(), "Cell 1");
        EXPECT_EQ(XOf("Cell 1"), static_cast<float>(kApart)) << "a file without a transform is given one";

        MoveFocus(0.0f);
        Settle();
        EXPECT_EQ(Pieces(), "Cell 0");
    }

    TEST_F(WorldStreamingTest, WithoutAFocusNodeThePiecesFollowTheShownCamera) {
        Load(R"(<node name="Eye"><components><component type="TransformComponent" x="100"/><component type="Camera3DComponent"/></components></node>)"
             R"(<node name="World"><components><component type="WorldStreamingComponent" loadDistance="10" unloadMargin="5"/></components></node>)");
        Add(0.0);
        Add(kApart);

        Settle();

        EXPECT_EQ(Pieces(), "Cell 1");
    }

    TEST_F(WorldStreamingTest, APieceAtTheBorderStaysWithinTheMargin) {
        LoadWorld();
        Add(12.0);
        Settle();
        ASSERT_EQ(Pieces(), "Cell 0") << "the edge is at the load distance";

        for (const float focus : {-4.0f, 0.0f, -5.0f}) {
            MoveFocus(focus);
            Settle();
            EXPECT_EQ(World().GetLoadedCount(), 1) << focus;
        }
        MoveFocus(-8.0f);
        Settle();
        EXPECT_EQ(Pieces(), "");
    }

    TEST_F(WorldStreamingTest, AMissingAndABrokenPieceAreHolesWithOneErrorEach) {
        LoadWorld();
        Add(0.0, "nodes/world_absent");
        Add(1.0, "nodes/world_broken");
        Add(2.0);
        LogRecorder log;

        Settle();
        for (int i = 0; i < 4; ++i) {
            MoveFocus(static_cast<float>(i) * 2.0f);
            Frame();
        }
        Add(3.0);
        Settle();
        LogEvent::Flush();

        EXPECT_EQ(Pieces(), "Cell 2, Cell 3");
        EXPECT_EQ(log.Count(LogLevel::Error, {"World piece 0", "nodes/world_absent"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"World piece 1", "nodes/world_broken"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 2u) << "no piece is tried again while the list only grows";
        EXPECT_EQ(World().GetPendingCount(), 0);
    }

    TEST_F(WorldStreamingTest, AListThatGrowsKeepsWhatIsLoadedAndAnyOtherStartsOver) {
        LoadWorld();
        Add(0.0);
        Settle();
        const uint64_t first = Node("Cell 0").GetRuntimeId();

        Add(1.0);
        Settle();
        EXPECT_EQ(Node("Cell 0").GetRuntimeId(), first);
        EXPECT_EQ(Pieces(), "Cell 0, Cell 1");

        WorldPiece other;
        other.node = "nodes/world_cell"_intern;
        other.place = {2.0, 0.0, 0.0};
        World().SetPieces(Array<WorldPiece, 1>{other});
        Settle();
        EXPECT_EQ(Pieces(), "Cell 0");
        EXPECT_NE(Node("Cell 0").GetRuntimeId(), first);
        EXPECT_EQ(XOf("Cell 0"), 2.0f);

        World().ClearPieces();
        Settle();
        EXPECT_EQ(Pieces(), "");
    }

    TEST_F(WorldStreamingTest, ALatePieceIsOneWarningAndAHoleUntilItIsRead) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        LoadWorld();
        Add(0.0);
        LogRecorder log;
        HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);
        ASSERT_TRUE(held.AllHeld());

        for (int i = 0; i < 3; ++i) {
            Frame();
        }
        EXPECT_EQ(Pieces(), "");
        EXPECT_EQ(World().GetPendingCount(), 1);
        EXPECT_FALSE(World().IsSettled());

        held.Release();
        Settle();
        LogEvent::Flush();
        EXPECT_EQ(Pieces(), "Cell 0");
        EXPECT_EQ(log.Count(LogLevel::Warning, {"'World'", "piece 0", "nodes/world_cell"}), 1u);
    }

    TEST_F(WorldStreamingTest, TheManualClockAndLoadNowShowAWantedPieceInTheSameCall) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        LoadWorld();
        Add(0.0);
        Add(kApart);
        LogRecorder log;
        HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);
        ASSERT_TRUE(held.AllHeld());
        Frame();
        ASSERT_EQ(Pieces(), "");

        World().LoadNow();
        EXPECT_EQ(Pieces(), "Cell 0") << "the read that was on its way is not waited for";

        CoreManager::GetControlService().SetManualClock(true);
        MoveFocus(static_cast<float>(kApart));
        Frame();
        EXPECT_NE(FindNodeBelow(Root(), "Cell 1"), nullptr);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingTest, AnOriginShiftMovesTheShownPiecesAndThePendingOnesKeepTheirPlace) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        constexpr double kFar = 40000.0;
        LoadWorld(static_cast<float>(kFar),
                  R"(<node name="Follow"><components><component type="TransformComponent" x="0"/><component type="OriginShiftComponent" shiftDistance="1000"/></components></node>)");
        Add(kFar);
        Settle();
        Scene& scene = Require(Root().TryGetScene());
        ASSERT_EQ(scene.GetOrigin(), Vec3d{});

        Add(kFar + 8.0);
        HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);
        ASSERT_TRUE(held.AllHeld());
        Frame();
        ASSERT_EQ(World().GetPendingCount(), 1);
        Require(Node("Follow").FindTransform()).SetPosition({static_cast<float>(kFar), 0.0f, 0.0f});
        Frame();
        ASSERT_NE(scene.GetOrigin(), Vec3d{});

        held.Release();
        Settle();
        EXPECT_EQ(Pieces(), "Cell 0, Cell 1");
        EXPECT_EQ(scene.ToPlace(Require(Node("Cell 0").FindTransform()).GetPosition()), Vec3d(kFar, 0.0, 0.0));
        EXPECT_EQ(scene.ToPlace(Require(Node("Cell 1").FindTransform()).GetPosition()), Vec3d(kFar + 8.0, 0.0, 0.0));
    }

    TEST_F(WorldStreamingTest, ARemovedComponentTakesItsPiecesAndAbandonsItsReads) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        LoadWorld();
        Add(0.0);
        Settle();
        Add(1.0);
        HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);
        ASSERT_TRUE(held.AllHeld());
        Frame();
        ASSERT_EQ(World().GetPendingCount(), 1);
        const IntrusivePtr<WorldStreamingComponent> world = Node("World").GetComponent<WorldStreamingComponent>();

        Node("World").RemoveComponent(*world);
        world->LoadNow();
        Frame();
        EXPECT_EQ(Pieces(), "");
        EXPECT_EQ(world->GetLoadedCount(), 0);
        held.Release();
        Frame();
        EXPECT_EQ(Pieces(), "");
    }

    TEST_F(WorldStreamingTest, ASceneDiesWithPiecesShownAndReadsPending) {
#if BE_SINGLE_THREAD
        GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
        LoadWorld();
        Add(0.0);
        Settle();
        Add(1.0);
        LogRecorder log;
        HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);
        ASSERT_TRUE(held.AllHeld());
        Frame();

        _manager.Reset();
        held.Release();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingTest, AFrameThatNothingChangedInAllocatesNothing) {
        LoadWorld();
        Add(0.0);
        Add(1.0, "nodes/world_absent");
        Add(kApart);
        Settle();
        Frame();

        ExpectNoAllocations([&] { Frame(); });
    }

    TEST_F(WorldStreamingTest, WhatIsWrongWithAWorldIsReported) {
        LoadWorld();
        Add(0.0);
        Add(0.0, "nodes/world_absent");
        Add(0.0, "nodes/world_cell", -1.0f);
        World().AddPiece({}, {}, 0.0f);

        ComponentProblems fine(&CoreManager::GetFileSystem());
        World().ReportProblems(Node("World"), fine);
        ASSERT_EQ(fine.GetAll().size(), 3u);
        EXPECT_TRUE(Has(fine.GetAll()[0].message, "piece 1"));
        EXPECT_TRUE(Has(fine.GetAll()[1].message, "piece 2"));
        EXPECT_TRUE(Has(fine.GetAll()[2].message, "piece 3"));

        World().ClearPieces();
        Node("World").AddComponent(New<TransformComponent>());
        ComponentProblems moved(&CoreManager::GetFileSystem());
        World().ReportProblems(Node("World"), moved);
        ASSERT_EQ(moved.GetAll().size(), 1u);
        EXPECT_TRUE(Has(moved.GetAll()[0].message, "transform"));
    }

}  // namespace BECore::Tests
