// A streamed world under random operations: a focus that moves and is lost, updates and LoadNow(), a component that is disabled, hidden, cleared and
// taken off. The single cases are in WorldStreamingTraversalTest.cpp; here the invariants hold after every step of a seeded sequence. Node files are
// read on the worker threads, so which piece is half in at a step may differ between runs, and the invariants hold whichever it is.

#include <BECore/Control/JsonWriter.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Resource/AssetGroup.h>
#include <BECore/SceneReferenceCheckTest.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/JsonDoc.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/SeededSequence.h>
#include <EASTL/algorithm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kSeeds[] = {1, 7, 42, 1234};
        constexpr size_t kStepsPerSeed = 300;
        constexpr int kNodesPerFrame[] = {1, 3, 8};

        constexpr size_t kTreeNodes = 10;  // the node of a piece, three children and two below each

        struct PieceSpec {
            StringView file;
            double x;
            size_t nodes;  // of the whole piece, 0 for a file that gives none
            bool assets;
        };

        /// Close enough that the focus wants several at once
        constexpr PieceSpec kPieces[] = {
            {"nodes/world_model0", 0.0, kTreeNodes, true},  {"nodes/world_tree", 8.0, kTreeNodes, false}, {"nodes/world_cell", 16.0, 1, false},
            {"nodes/world_model1", 24.0, kTreeNodes, true}, {"nodes/world_broken", 32.0, 0, false},
        };

        constexpr float kFocusPlaces[] = {0.0f, 8.0f, 16.0f, 24.0f, 32.0f, 1000.0f};

        constexpr StringView kBranch =
            R"(<node name="Branch"><components><component type="TransformComponent" x="1"/></components><children><node name="Leaf"/><node name="Leaf2"/></children></node>)";

        /// What the sequences have to reach, each with a piece half in
        struct Reached {
            size_t focusLost = 0;
            size_t disabled = 0;
            size_t cleared = 0;
            size_t takenOff = 0;
            size_t shownAfterAFocusReturned = 0;
        };

        class WorldStreamingSequenceTest : public WorldStreamingFixture {
        protected:
            void SetUp() override {
#if BE_SINGLE_THREAD
                GTEST_SKIP() << "needs worker threads (BE_SINGLE_THREAD)";
#endif
                WorldStreamingFixture::SetUp();
                CoreManager::GetResourceManager().ClearCache();
                WriteBytes(_dir / "cell.glb", MakeTetrahedronGlb());
                const Vector<uint8_t> clip = MakeSilence(1000);
                for (int i = 0; i < 2; ++i) {
                    WriteBytes(_dir / Format("clip{}.wav", i), clip);
                    WriteTree(Format("world_model{}", i), Format(R"(<component type="ModelRendererComponent" model="{}"/><component type="AudioSourceComponent" clip="{}"/>)", VirtualPath("cell.glb"),
                                                                 VirtualPath(Format("clip{}.wav", i).c_str())));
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

            void WriteTree(StringView name, StringView components) const {
                WriteFile(_dir / Format("nodes/{}.xml", name),
                          Format(R"(<node contentVersion="{}" name="Cell"><components><component type="TransformComponent"/>{}</components><children>{}{}{}</children></node>)", kContentVersion,
                                 components, kBranch, kBranch, kBranch));
            }

            /// A scene of its own with the world and its pieces
            void Restart() {
                _manager.Reset();
                EXPECT_EQ(CountWorldGroups(), 0u) << "a group of a scene that is gone";
                const int nodesPerFrame = _random->Pick(kNodesPerFrame);
                Note(Format("a world of {} nodes a frame", nodesPerFrame));
                LoadWorld(0.0f, {}, Format(R"(nodesPerFrame="{}")", nodesPerFrame));
                _shown.clear();
                _focusReturned = false;
                AddPieces();
            }

            void AddPieces() {
                for (const PieceSpec& piece : kPieces) {
                    Add(piece.x, piece.file);
                }
            }

            void Note(StringView step) {
                _steps.append(step.data(), step.size());
                _steps.push_back('\n');
            }

            /// Null once the component was taken off
            WorldStreamingComponent* FindWorld() {
                return Node("World").GetComponent<WorldStreamingComponent>().Get();
            }

            bool HasFocus() {
                return FindNodeBelow(Root(), "Focus") != nullptr;
            }

            static size_t PieceOf(const SceneNode& node) {
                const StringView name = node.GetName().ToStringView();
                return name.size() == 6 && name.substr(0, 5) == "Cell " ? static_cast<size_t>(name[5] - '0') : std::size(kPieces);
            }

            /// A piece that is in the scene in part and was never shown: on its way in
            bool IsHalfIn() {
                return eastl::any_of(Node("World").GetChildren().begin(), Node("World").GetChildren().end(), [this](const auto& child) {
                    const size_t piece = PieceOf(*child);
                    return piece < std::size(kPieces) && !child->IsPendingRemoval() && CountSubtreeNodes(*child) < kPieces[piece].nodes &&
                           eastl::find(_shown.begin(), _shown.end(), child->GetRuntimeId()) == _shown.end();
                });
            }

            static size_t CountWorldGroups() {
                size_t count = 0;
                CoreManager::GetResourceManager().ForEachGroup([&count](const AssetGroup& group) { count += group.GetName().ToStringView().substr(0, 6) == "world " ? 1u : 0u; });
                return count;
            }

            Vector<size_t> Loaded() {
                String text;
                JsonWriter writer(text);
                writer.BeginObject();
                FindWorld()->WriteLiveMember(writer);
                writer.EndObject();

                const JsonDoc doc(StringView(text.data(), text.size()));
                Vector<size_t> loaded;
                for (const JsonView& index : Require(Require(doc.Root().Find("live")).Find("loaded")).Items()) {
                    loaded.push_back(static_cast<size_t>(Require(index.AsUint64())));
                }
                return loaded;
            }

            /// A node with a reference that names nothing is reported as it is inserted, unless a hold of the reference checks lasts
            void ExpectNoHold() {
                LogRecorder log;
                auto node = New<SceneNode>();
                node->SetName("Probe"_intern);
                auto probe = New<SrProbeComponent>();
                probe->target.SetText("lost"_intern);
                EXPECT_TRUE(node->AppendLoadedComponent(probe));
                EXPECT_TRUE(Require(Root().TryGetScene()).InsertNode(node));
                LogEvent::Flush();
                EXPECT_EQ(log.Count(LogLevel::Error, {"node 'Probe'"}), 1u) << "a hold of the reference checks is kept";
                Root().RemoveChild(node.Get());
            }

            void Check() {
                const WorldStreamingComponent* const world = FindWorld();
                const bool stopped = world == nullptr || !world->IsEnabled();
                const auto& children = Node("World").GetChildren();

                for (const auto& child : children) {
                    const size_t piece = PieceOf(*child);
                    ASSERT_TRUE(child->IsGenerated() && piece < std::size(kPieces)) << child->GetName().CStr() << " is no piece";
                    const bool whole = CountSubtreeNodes(*child) == kPieces[piece].nodes;
                    if (!whole) {
                        EXPECT_FALSE(child->IsDrawn()) << child->GetName().CStr() << " is shown in part";
                        if (stopped) {
                            EXPECT_TRUE(child->IsPendingRemoval()) << child->GetName().CStr() << " stays in part below a world that is disabled or gone";
                        }
                    }
                    if (child->IsDrawn() && eastl::find(_shown.begin(), _shown.end(), child->GetRuntimeId()) == _shown.end()) {
                        _shown.push_back(child->GetRuntimeId());
                        if (_focusReturned) {
                            ++_reached.shownAfterAFocusReturned;
                        }
                    }
                }

                if (world == nullptr) {
                    for (const auto& child : children) {
                        EXPECT_TRUE(child->IsPendingRemoval()) << child->GetName().CStr() << " outlives the component";
                    }
                    EXPECT_EQ(CountWorldGroups(), 0u) << "a group of a component that was taken off";
                    ExpectNoHold();
                    return;
                }

                const Vector<size_t> loaded = Loaded();
                const auto pending = static_cast<size_t>(world->GetPendingCount());
                for (const size_t piece : loaded) {
                    EXPECT_TRUE(eastl::any_of(children.begin(), children.end(),
                                              [piece](const auto& child) { return PieceOf(*child) == piece && child->IsDrawn() && CountSubtreeNodes(*child) == kPieces[piece].nodes; }))
                        << "loaded piece " << piece << " is not in the scene";
                }
                // What is not a loaded piece is on its way in or out, and the component counts that as pending
                EXPECT_LE(children.size(), loaded.size() + pending) << "a node the component does not hold";

                const size_t withAssets = static_cast<size_t>(eastl::count_if(loaded.begin(), loaded.end(), [](size_t piece) { return kPieces[piece].assets; }));
                EXPECT_LE(CountWorldGroups(), loaded.size() + pending);
                if (pending == 0) {
                    EXPECT_EQ(CountWorldGroups(), withAssets) << "a group of a piece that is not running";
                }
                if (pending == 0 || stopped) {
                    ExpectNoHold();
                }
            }

            void CheckedFrame() {
                Frame();
                Check();
            }

            /// A node taken out of a scene cannot go back, so a lost focus returns as a new node under the id the world names
            void InsertFocus() {
                auto node = New<SceneNode>();
                node->SetName("Focus"_intern);
                node->SetRefId("Focus"_intern);
                auto transform = New<TransformComponent>();
                transform->Initialize();
                node->AppendLoadedComponent(eastl::move(transform));
                EXPECT_TRUE(Require(Root().TryGetScene()).InsertNode(node));
            }

            void MoveFocusStep() {
                const float x = _random->Pick(kFocusPlaces);
                Note(Format("focus at {}", x));
                if (!HasFocus()) {
                    InsertFocus();
                    _focusReturned = true;
                }
                MoveFocus(x);
            }

            void Step() {
                WorldStreamingComponent* const world = FindWorld();
                if (world == nullptr) {
                    if (_random->Chance(1, 4)) {
                        Restart();
                    } else {
                        Note("a frame");
                        Frame();
                    }
                    Check();
                    return;
                }
                if (!world->IsEnabled() && _random->Chance(1, 4)) {
                    Note("enable");
                    world->SetEnabled(true);
                    Check();
                    return;
                }
                switch (_random->Below(16)) {
                    case 0:
                    case 1:
                        MoveFocusStep();
                        break;
                    case 2:
                        if (HasFocus()) {
                            Note("the focus is lost");
                            _reached.focusLost += IsHalfIn() ? 1u : 0u;
                            Root().RemoveChild(&Node("Focus"));
                        }
                        break;
                    case 3:
                    case 4:
                    case 5:
                        // Until there is something to interrupt: a read takes as many frames as the machine makes it
                        if (world->IsEnabled() && HasFocus()) {
                            Note("frames until a piece is half in or the world is settled");
                            EXPECT_TRUE(WaitUntil([this] {
                                CheckedFrame();
                                return HasFailure() || IsHalfIn() || FindWorld()->IsSettled();
                            }));
                            return;
                        }
                        break;
                    case 6:
                        Note("load now");
                        world->LoadNow();
                        break;
                    case 7:
                        Note(world->IsEnabled() ? "disable" : "enable");
                        _reached.disabled += world->IsEnabled() && IsHalfIn() ? 1u : 0u;
                        world->SetEnabled(!world->IsEnabled());
                        break;
                    case 8:
                        Note(Node("World").IsVisible() ? "hide the world node" : "show the world node");
                        Node("World").SetVisible(!Node("World").IsVisible());
                        break;
                    case 9:
                        if (world->GetPieces().empty()) {
                            Note("add the pieces");
                            AddPieces();
                        } else {
                            Note("clear the pieces");
                            _reached.cleared += IsHalfIn() ? 1u : 0u;
                            world->ClearPieces();
                        }
                        break;
                    case 10:
                        if (_random->Chance(1, 2)) {
                            Note("take the component off");
                            _reached.takenOff += IsHalfIn() ? 1u : 0u;
                            Node("World").RemoveComponent("WorldStreamingComponent"_intern);
                        }
                        break;
                    default:
                        Note("a frame");
                        Frame();
                        break;
                }
                Check();
            }

            Optional<SeededSequence> _random;
            Vector<uint64_t> _shown;  // runtime ids of the piece nodes that were shown
            bool _focusReturned = false;
            Reached _reached;
            String _steps;
        };

    }  // namespace

    TEST_F(WorldStreamingSequenceTest, AnyOrderOfFocusSwitchesAndRemovalsLeavesNoPieceHalfIn) {
        for (const uint64_t seed : kSeeds) {
            _random.emplace(seed);
            _steps.clear();
            Restart();
            for (size_t step = 0; step < kStepsPerSeed; ++step) {
                Step();
                if (HasFailure()) {
                    FAIL() << "seed " << seed << ", step " << step << ", the steps:\n" << _steps.c_str();
                }
            }
        }
        EXPECT_GT(_reached.focusLost, 0u);
        EXPECT_GT(_reached.disabled, 0u);
        EXPECT_GT(_reached.cleared, 0u);
        EXPECT_GT(_reached.takenOff, 0u);
        EXPECT_GT(_reached.shownAfterAFocusReturned, 0u);
    }

}  // namespace BECore::Tests
