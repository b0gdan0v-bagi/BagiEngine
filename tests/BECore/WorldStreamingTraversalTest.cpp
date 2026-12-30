// A streamed world over many frames: pieces that go in and out a bounded number of nodes at a time, over a long way

#include "WorldStreamingTraversalTest.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/AssetGroup.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/SceneReferenceCheckTest.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/ContentBinaryFiles.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Wait.h>
#include <EASTL/algorithm.h>
#include <Generated/WorldStreamingTraversalTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr int kBudget = 8;          // nodes a frame: more than the largest child of a piece, less than a piece
        constexpr size_t kPieceNodes = 10;  // the node of a piece, three children and two below each
        constexpr int kPieces = 96;
        constexpr double kStride = 40.0;  // between the places of two pieces
        constexpr int kStretch = 16;      // pieces in a row that play one clip
        constexpr int kBroken = 36;       // the piece whose node file cannot be read

        /// A node of a piece with two below it
        constexpr StringView kBranch =
            R"(<node name="Branch"><components><component type="TransformComponent" x="1"/></components><children><node name="Leaf"/><node name="Leaf2"/></children></node>)";

        class WorldStreamingTraversalTest : public WorldStreamingFixture {
        protected:
            void SetUp() override {
#if BE_SINGLE_THREAD
                GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
                WorldStreamingFixture::SetUp();
                CoreManager::GetResourceManager().ClearCache();
                WriteBytes(_dir / "cell.glb", MakeTetrahedronGlb());
                const Vector<uint8_t> clip = MakeSilence(1000);
                for (int i = 0; i < kPieces / kStretch; ++i) {
                    WriteBytes(_dir / Format("clip{}.wav", i), clip);
                    WriteTree(Format("world_tree{}", i),
                              Format(R"(<component type="ModelRendererComponent" model="{}"/><component type="AudioSourceComponent" clip="{}"/>)", VirtualPath("cell.glb"), Clip(i)));
                }
                WriteTree("world_tree", {});
            }

            void TearDown() override {
                if (IsSkipped()) {
                    return;
                }
                WorldStreamingFixture::TearDown();
                ResourceManager& resources = CoreManager::GetResourceManager();
                EXPECT_TRUE(WaitUntil([&resources] {
                    resources.Update();
                    return resources.GetPendingCount() == 0;
                }));
                resources.ClearCache();
            }

            String Clip(int stretch) const {
                return String(VirtualPath(Format("clip{}.wav", stretch).c_str()));
            }

            /// A node file of kPieceNodes nodes whose node also has @p components
            void WriteTree(StringView name, StringView components) const {
                WriteFile(_dir / Format("nodes/{}.xml", name),
                          Format(R"(<node contentVersion="{}" name="Cell"><components><component type="TransformComponent"/>{}</components><children>{}{}{}</children></node>)", kContentVersion,
                                 components, kBranch, kBranch, kBranch));
            }

            /// A node file whose two children name each other
            void WriteLinked() const {
                const auto child = [](StringView id, StringView other) {
                    return Format(R"(<node name="{}" refId="{}"><components><component type="SrProbeComponent" target="{}"/></components></node>)", id, id, other);
                };
                WriteFile(_dir / "nodes/world_linked.xml",
                          Format(R"(<node contentVersion="{}" name="Cell"><components><component type="TransformComponent"/></components><children>{}{}</children></node>)", kContentVersion,
                                 child("a", "b"), child("b", "a")));
            }

            /// The runtime ids of everything below the world node
            Vector<uint64_t> IdsBelowWorld() {
                Vector<uint64_t> ids;
                const auto take = [&ids](auto&& self, const SceneNode& node) -> void {
                    for (const auto& child : node.GetChildren()) {
                        ids.push_back(child->GetRuntimeId());
                        self(self, *child);
                    }
                };
                take(take, Node("World"));
                eastl::sort(ids.begin(), ids.end());
                return ids;
            }

            /// A frame, and how many nodes it made, put below the world node and took from there
            size_t CountedFrame() {
                const Vector<uint64_t> before = IdsBelowWorld();
                const uint64_t first = New<SceneNode>()->GetRuntimeId();
                Frame();
                const uint64_t made = New<SceneNode>()->GetRuntimeId() - first - 1;
                const Vector<uint64_t> after = IdsBelowWorld();
                size_t moved = 0;
                for (const uint64_t id : after) {
                    moved += eastl::binary_search(before.begin(), before.end(), id) ? 0 : 1;
                }
                for (const uint64_t id : before) {
                    moved += eastl::binary_search(after.begin(), after.end(), id) ? 0 : 1;
                }
                return static_cast<size_t>(made) + moved;
            }

            /// Frames until the world is settled, none of which does more than the budget or shows a part of a piece
            void SettleCounted() {
                if (HasFailure()) {
                    return;
                }
                const auto step = [&] {
                    EXPECT_LE(CountedFrame(), static_cast<size_t>(kBudget));
                    for (const auto& piece : Node("World").GetChildren()) {
                        EXPECT_TRUE(!piece->IsVisibleInTree() || CountSubtreeNodes(*piece) == kPieceNodes) << piece->GetName().CStr();
                    }
                };
                step();
                EXPECT_TRUE(WaitUntil([&] {
                    step();
                    return HasFailure() || World().IsSettled();
                }));
            }

            /// A node file of a piece with one child; @p components are of its node beside the transform, @p childComponents of the child
            void WriteProbed(StringView name, StringView components, StringView childComponents) const {
                WriteFile(_dir / Format("nodes/{}.xml", name), Format(R"(<node contentVersion="{}" name="Cell"><components><component type="TransformComponent"/>{}</components>)"
                                                                      R"(<children><node name="Child"><components>{}</components></node></children></node>)",
                                                                      kContentVersion, components, childComponents));
            }

            /// Frames until @p piece stands in the scene with @p children of its children, hidden
            void RunUntilHalf(StringView piece, size_t children) {
                EXPECT_TRUE(WaitUntil([&] {
                    Frame();
                    const SceneNode* const found = FindNodeBelow(Root(), piece);
                    return found != nullptr && found->GetChildren().size() == children;
                }));
                const SceneNode* const found = FindNodeBelow(Root(), piece);
                ASSERT_NE(found, nullptr);
                EXPECT_FALSE(found->IsVisibleInTree());
                EXPECT_EQ(World().GetPendingCount(), 1);
            }

            /// The errors logged for a node with a reference that names nothing as it is inserted: none while a hold of the reference checks lasts
            size_t InsertBrokenProbe(LogRecorder& log) {
                auto node = New<SceneNode>();
                node->SetName("Probe"_intern);
                auto probe = New<SrProbeComponent>();
                probe->target.SetText("lost"_intern);
                EXPECT_TRUE(node->AppendLoadedComponent(probe));
                EXPECT_TRUE(Require(Root().TryGetScene()).InsertNode(node));
                LogEvent::Flush();
                return log.Count(LogLevel::Error, {"node 'Probe'"});
            }

            /// Takes a node with a WorldLoadingLeaver out of the root of the scene; the errors the scene logged meanwhile
            size_t RemoveALeaver(LogRecorder& log) {
                auto leaver = New<SceneNode>();
                leaver->SetName("Leaver"_intern);
                EXPECT_TRUE(leaver->AppendLoadedComponent(New<WorldLoadingLeaver>()));
                EXPECT_TRUE(Require(Root().TryGetScene()).InsertNode(leaver));
                Root().RemoveChild(leaver.Get());
                LogEvent::Flush();
                return log.Count(LogLevel::Error, {"an insert is refused"});
            }

            /// The `live` member a `scene_get` of the world gives
            String Live() {
                String text;
                JsonWriter writer(text);
                writer.BeginObject();
                World().WriteLiveMember(writer);
                writer.EndObject();
                return text;
            }
        };

    }  // namespace

    void WorldAttachProbe::OnAttached() {
        for (SceneNode* node = GetNode().GetParent(); node != nullptr; node = node->GetParent()) {
            const IntrusivePtr<WorldStreamingComponent> world = node->GetComponent<WorldStreamingComponent>();
            if (!world) {
                continue;
            }
            switch (_act) {
                case WorldProbeAct::Extend:
                    world->AddPiece("nodes/world_cell"_intern, Vec3d{2.0, 0.0, 0.0}, 2.0f);
                    break;
                case WorldProbeAct::Clear:
                    world->ClearPieces();
                    break;
                case WorldProbeAct::Remove:
                    node->RemoveComponent("WorldStreamingComponent"_intern);
                    break;
                case WorldProbeAct::Disable:
                    world->SetEnabled(false);
                    break;
                case WorldProbeAct::Hide:
                    GetNode().SetVisible(false);
                    break;
            }
            return;
        }
    }

    void WorldLoadingLeaver::OnDetached() {
        for (const auto& node : GetNode().GetParent()->GetChildren()) {
            if (const IntrusivePtr<WorldStreamingComponent> world = node->GetComponent<WorldStreamingComponent>()) {
                world->LoadNow();
            }
        }
    }

    TEST_F(WorldStreamingTraversalTest, ALongWayStaysWithinItsBoundsInEveryFrame) {
        Load(Format(R"(<node name="Focus" refId="Focus"><components><component type="TransformComponent"/><component type="OriginShiftComponent" shiftDistance="1000"/></components></node>)"
                    R"(<node name="World"><components><component type="WorldStreamingComponent" focus="Focus" loadDistance="90" unloadMargin="20" nodesPerFrame="{}"/></components></node>)",
                    kBudget));
        for (int i = 0; i < kPieces; ++i) {
            Add(i * kStride, i == kBroken ? String("nodes/world_broken") : Format("nodes/world_tree{}", i / kStretch));
        }
        Scene& scene = Require(Root().TryGetScene());
        const ResourceCache& cache = CoreManager::GetResourceManager().GetCache();
        LogRecorder log;
        uint64_t firstBytes = 0;
        uint64_t mostBytes = 0;

        for (int i = 0; i < kPieces && !HasFailure(); ++i) {
            Require(Node("Focus").FindTransform()).SetPosition(scene.ToScene({i * kStride, 0.0, 0.0}));
            SettleCounted();
            ASSERT_LE(World().GetLoadedCount(), 7) << i;
            ASSERT_LE(Node("World").GetChildren().size(), 7u) << i;

            const SceneNode* const piece = FindNodeBelow(Root(), Format("Cell {}", i));
            if (i == kBroken) {
                EXPECT_EQ(piece, nullptr);
            } else {
                ASSERT_NE(piece, nullptr) << i;
                EXPECT_TRUE(piece->IsVisibleInTree()) << i;
                EXPECT_EQ(scene.ToPlace(Require(piece->FindTransform()).GetPosition()), Vec3d(i * kStride, 0.0, 0.0)) << i;
            }
            int clips = 0;
            for (int stretch = 0; stretch < kPieces / kStretch; ++stretch) {
                clips += cache.Contains(PoolString::Intern(Clip(stretch))) ? 1 : 0;
            }
            ASSERT_LE(clips, 2) << i;
            firstBytes = i == 0 ? cache.GetTotalMemoryUsage() : firstBytes;
            mostBytes = eastl::max(mostBytes, cache.GetTotalMemoryUsage());
        }

        EXPECT_NE(scene.GetOrigin(), Vec3d{});
        EXPECT_GT(firstBytes, 0u);
        EXPECT_LE(mostBytes, 2 * firstBytes);
        EXPECT_EQ(_loadsInScene, 0u);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"nodes/world_broken"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 1u);
    }

    TEST_F(WorldStreamingTraversalTest, APieceThatIsDroppedHalfWayInIsTakenBack) {
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_tree0");
        LogRecorder log;
        RunUntilHalf("Cell 0", 1);

        MoveFocus(static_cast<float>(kApart));
        Settle();
        Frame();

        EXPECT_EQ(Pieces(), "");
        EXPECT_FALSE(CoreManager::GetResourceManager().GetCache().Contains(PoolString::Intern(Clip(0))));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingTraversalTest, ThePartsOfAPieceNameEachOtherWhileTheyGoInOneAtATime) {
        WriteLinked();
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_linked");
        LogRecorder log;
        RunUntilHalf("Cell 0", 1);

        Settle();
        LogEvent::Flush();

        EXPECT_EQ(Node("Cell 0").GetChildren().size(), 2u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingTraversalTest, AWorldThatLosesAHalfAddedPieceWithItsComponentOrItsSceneSaysNothing) {
        WriteLinked();
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_linked");
        LogRecorder log;
        RunUntilHalf("Cell 0", 1);

        Node("World").RemoveComponent("WorldStreamingComponent"_intern);
        Frame();
        EXPECT_EQ(Pieces(), "");

        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_linked");
        RunUntilHalf("Cell 0", 1);
        _manager.Reset();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingTraversalTest, LoadNowFinishesAPieceThatIsHalfWayIn) {
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_tree");
        RunUntilHalf("Cell 0", 1);

        World().LoadNow();

        const SceneNode& piece = Node("Cell 0");
        EXPECT_TRUE(piece.IsVisibleInTree());
        EXPECT_EQ(CountSubtreeNodes(piece), kPieceNodes);
        EXPECT_TRUE(World().IsSettled());
    }

    TEST_F(WorldStreamingTraversalTest, APieceTheSceneRefusesGoesInWholeAtALaterUpdate) {
        LoadWorld();
        Add(0.0, "nodes/world_tree");
        LogRecorder log;

        ASSERT_NE(RemoveALeaver(log), 0u);

        EXPECT_EQ(Pieces(), "");
        EXPECT_FALSE(World().IsSettled());
        Settle();
        EXPECT_EQ(CountSubtreeNodes(Node("Cell 0")), kPieceNodes);
        EXPECT_TRUE(Node("Cell 0").IsVisibleInTree());
    }

    TEST_F(WorldStreamingTraversalTest, APartTheSceneRefusesStaysWithItsHalfAddedPiece) {
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_tree");
        LogRecorder log;
        RunUntilHalf("Cell 0", 1);

        ASSERT_NE(RemoveALeaver(log), 0u);

        EXPECT_FALSE(Node("Cell 0").IsVisibleInTree());
        EXPECT_EQ(Node("Cell 0").GetChildren().size(), 1u);
        Settle();
        EXPECT_EQ(CountSubtreeNodes(Node("Cell 0")), kPieceNodes);
        EXPECT_TRUE(Node("Cell 0").IsVisibleInTree());
    }

    TEST_F(WorldStreamingTraversalTest, APieceHalfWayInIsFinishedWhenTheFocusIsLost) {
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_tree");
        LogRecorder log;
        RunUntilHalf("Cell 0", 1);

        Root().RemoveChild(&Node("Focus"));
        // One child of the two that are left each
        Frame();
        Frame();

        EXPECT_TRUE(Node("Cell 0").IsVisibleInTree());
        EXPECT_EQ(CountSubtreeNodes(Node("Cell 0")), kPieceNodes);
        EXPECT_EQ(InsertBrokenProbe(log), 1u);
    }

    TEST_F(WorldStreamingTraversalTest, ADisabledWorldTakesBackAHalfAddedPieceAndStreamsItAnew) {
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_tree");
        LogRecorder log;
        RunUntilHalf("Cell 0", 1);

        World().SetEnabled(false);
        EXPECT_EQ(InsertBrokenProbe(log), 1u);
        Frame();
        EXPECT_EQ(Pieces(), "");

        World().SetEnabled(true);
        Settle();
        EXPECT_TRUE(Node("Cell 0").IsVisibleInTree());
        EXPECT_EQ(CountSubtreeNodes(Node("Cell 0")), kPieceNodes);
    }

    TEST_F(WorldStreamingTraversalTest, ADisabledWorldRemovesAtOnceWhatWasLeavingAndStillLoadsNow) {
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_tree");
        Settle();
        MoveFocus(static_cast<float>(kApart));
        Frame();
        ASSERT_EQ(Pieces(), "Cell 0");

        World().SetEnabled(false);
        Frame();
        EXPECT_EQ(Pieces(), "");

        MoveFocus(0.0f);
        World().LoadNow();
        EXPECT_TRUE(Node("Cell 0").IsVisibleInTree());
        EXPECT_EQ(CountSubtreeNodes(Node("Cell 0")), kPieceNodes);
    }

    TEST_F(WorldStreamingTraversalTest, ADisabledWorldHoldsNoAssetGroupOfWhatItTookBackOrWasLeaving) {
        const auto countGroups = [] {
            size_t count = 0;
            CoreManager::GetResourceManager().ForEachGroup([&count](const AssetGroup& group) { count += group.GetName().ToStringView().substr(0, 6) == "world " ? 1u : 0u; });
            return count;
        };
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_tree0");

        RunUntilHalf("Cell 0", 1);
        ASSERT_EQ(countGroups(), 1u);
        World().SetEnabled(false);
        EXPECT_EQ(countGroups(), 0u) << "of the piece that was half in";

        World().SetEnabled(true);
        Settle();
        MoveFocus(static_cast<float>(kApart));
        Frame();
        ASSERT_EQ(countGroups(), 1u);
        World().SetEnabled(false);
        EXPECT_EQ(countGroups(), 0u) << "of the piece that was leaving";
    }

    TEST_F(WorldStreamingTraversalTest, APieceThatDisablesItsWorldAsItAttachesIsTakenBack) {
        WriteProbed("world_disables", R"(<component type="WorldAttachProbe" act="Disable"/>)", {});
        WriteProbed("world_disables_below", {}, R"(<component type="WorldAttachProbe" act="Disable"/>)");
        for (const StringView ref : {StringView("nodes/world_disables"), StringView("nodes/world_disables_below")}) {
            SCOPED_TRACE(ref.data());
            LoadWorld();
            Add(0.0, ref);
            LogRecorder log;

            ASSERT_TRUE(WaitUntil([&] {
                Frame();
                return !World().IsEnabled();
            }));

            EXPECT_EQ(InsertBrokenProbe(log), 1u);
            Frame();
            EXPECT_EQ(Pieces(), "");
        }
    }

    TEST_F(WorldStreamingTraversalTest, APieceThatHidesItsNodeAsItAttachesStaysHidden) {
        WriteProbed("world_hides", R"(<component type="WorldAttachProbe" act="Hide"/>)", {});
        // Whole in one update, then over several
        for (const StringView fields : {StringView(), StringView(R"(nodesPerFrame="1")")}) {
            SCOPED_TRACE(fields.empty() ? "one update" : "several updates");
            LoadWorld(0.0f, {}, fields);
            Add(0.0, "nodes/world_hides");

            Settle();

            EXPECT_EQ(Node("Cell 0").GetChildren().size(), 1u);
            EXPECT_FALSE(Node("Cell 0").IsVisible());
        }
    }

    TEST_F(WorldStreamingTraversalTest, AWriteOfVisibleNeitherShowsAHalfAddedPieceNorIsOverwritten) {
        const IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(renderer);
        WriteProbed("world_quad", R"(<component type="RectComponent" width="100" height="100"/><component type="QuadRendererComponent"/>)", {});
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_quad");
        RunUntilHalf("Cell 0", 0);
        SceneNode& piece = Node("Cell 0");
        Scene& scene = Require(Root().TryGetScene());

        piece.SetVisible(true);
        renderer->ClearCalls();
        scene.Draw();

        EXPECT_FALSE(piece.IsVisibleInTree());
        EXPECT_FALSE(SceneSpatialSystem::IsShown(Require(piece.FindTransform())));
        EXPECT_EQ(renderer->calls.size(), 0u);
        EXPECT_EQ(ScenePick::PickAt(scene, 10.0f, 10.0f).node, nullptr);

        piece.SetVisible(false);
        Settle();
        EXPECT_FALSE(piece.IsVisible());

        piece.SetVisible(true);
        renderer->ClearCalls();
        scene.Draw();

        EXPECT_EQ(renderer->calls.size(), 1u);
        EXPECT_EQ(ScenePick::PickAt(scene, 10.0f, 10.0f).node, &piece);
        CoreManager::GetRendererManager().SetRenderer({});
    }

    TEST_F(WorldStreamingTraversalTest, ACookedPieceGoesInItsChildrenAtATimeToo) {
        pugi::xml_document document;
        const String text = Format(R"(<node contentVersion="{}" name="Cell"><components><component type="TransformComponent"/></components><children>{}{}{}</children></node>)", kContentVersion,
                                   kBranch, kBranch, kBranch);
        ASSERT_TRUE(document.load_buffer(text.data(), text.size()));
        WriteContentBin(_dir / "nodes/world_cooked.bin", "SceneNode", *DeserializeNode(document.document_element(), "test"));
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        Add(0.0, "nodes/world_cooked");

        RunUntilHalf("Cell 0", 2);
        Settle();

        const SceneNode& piece = Node("Cell 0");
        EXPECT_TRUE(piece.IsVisibleInTree());
        EXPECT_EQ(CountSubtreeNodes(piece), kPieceNodes);
    }

    TEST_F(WorldStreamingTraversalTest, APieceAddedByAnAttachingPieceWaitsForTheNextUpdate) {
        WriteProbed("world_extends", {}, R"(<component type="WorldAttachProbe" act="Extend"/>)");
        WritePiece("world_heard", Format(R"(<component type="AudioSourceComponent" clip="{}"/>)", Clip(1)));
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1" budgetMB="100")");
        Add(0.0, "nodes/world_extends");
        Add(1.0, "nodes/world_heard");
        LogRecorder log;
        // With nothing delivered the second piece is not weighed yet when the first one is half in
        ASSERT_TRUE(WaitUntil([&] {
            ScriptSceneTest::Frame();
            return FindNodeBelow(Root(), "Cell 0") != nullptr;
        }));
        ASSERT_EQ(Pieces(), "Cell 0");

        // One update that attaches the child, which extends the list, and then weighs the second piece
        World().LoadNow();

        ASSERT_EQ(Pieces(), "Cell 0, Cell 1");
        EXPECT_FALSE(World().IsSettled());
        const uint64_t first = Node("Cell 0").GetRuntimeId();
        const uint64_t second = Node("Cell 1").GetRuntimeId();

        Settle();
        LogEvent::Flush();

        ASSERT_EQ(Pieces(), "Cell 0, Cell 1, Cell 2");
        EXPECT_EQ(Node("Cell 0").GetRuntimeId(), first);
        EXPECT_EQ(Node("Cell 1").GetRuntimeId(), second);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingTraversalTest, AnAttachingPieceMayClearThePieces) {
        WriteProbed("world_clears", Format(R"(<component type="AudioSourceComponent" clip="{}"/>)", Clip(0)), R"(<component type="WorldAttachProbe" act="Clear"/>)");
        LoadWorld();
        Add(0.0, "nodes/world_clears");
        LogRecorder log;

        Settle();
        Frame();
        LogEvent::Flush();

        EXPECT_EQ(World().GetPieces().size(), 0u);
        EXPECT_EQ(Pieces(), "");
        EXPECT_FALSE(CoreManager::GetResourceManager().GetCache().Contains(PoolString::Intern(Clip(0))));
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingTraversalTest, AnAttachingPieceMayTakeTheWorldComponentOff) {
        WriteProbed("world_removes", Format(R"(<component type="AudioSourceComponent" clip="{}"/><component type="WorldAttachProbe" act="Remove"/>)", Clip(0)), {});
        LoadWorld();
        Add(0.0, "nodes/world_removes");
        LogRecorder log;

        ASSERT_TRUE(WaitUntil([&] {
            Frame();
            return Node("World").GetComponent<WorldStreamingComponent>() == nullptr;
        }));
        Frame();
        LogEvent::Flush();

        EXPECT_EQ(Pieces(), "");
        EXPECT_FALSE(CoreManager::GetResourceManager().GetCache().Contains(PoolString::Intern(Clip(0))));
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(WorldStreamingTraversalTest, TheLiveMemberSaysWhatTheWorldHolds) {
        LoadWorld();
        Add(0.0, "nodes/world_tree0");
        Add(1.0, "nodes/world_broken");
        Settle();

        const String live = Live();

        EXPECT_TRUE(Has(live, R"("failed":[1])")) << live.c_str();
        EXPECT_TRUE(Has(live, R"("loaded":[0],"pending":0)")) << live.c_str();
        EXPECT_FALSE(Has(live, R"("heldBytes":0,)")) << live.c_str();
    }

}  // namespace BECore::Tests
