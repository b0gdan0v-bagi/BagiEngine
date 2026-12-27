// A state dump of a streamed world: its load brings the shown pieces back before it returns, and no piece twice

#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/WorldStreamingFixture.h>
#include <Common/EngineEnvironment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class WorldStreamingDumpTest : public WorldStreamingFixture {
        protected:
            void SetUp() override {
                WorldStreamingFixture::SetUp();
                const StringView child = R"(<node name="Part"><components><component type="TransformComponent" x="1"/></components></node>)";
                WriteFile(_dir / "nodes/world_tree.xml",
                          Format(R"(<node contentVersion="{}" name="Tree"><components><component type="TransformComponent"/></components><children>{}{}{}</children></node>)", kContentVersion, child,
                                 child, child));
            }

            void TearDown() override {
                _session.Reset();
                EngineEnvironment::UseSceneManager({});
                WorldStreamingFixture::TearDown();
            }

            void DumpAndLoad() {
                const auto text = SerializeStateDump(CaptureStateDump("TestApp", *_manager));
                ASSERT_TRUE(text.has_value());
                const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(text->data()), text->size()}, "TestApp");
                ASSERT_TRUE(dump.has_value()) << dump.error().detail.c_str();
                const auto loaded = LoadStateDump(*dump, _session);
                ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
            }

            /// Every child of the world node, as "name" or "name (hidden)" with the number of its own children, sorted
            String Tree() {
                Vector<String> pieces;
                for (const auto& child : Node("World").GetChildren()) {
                    pieces.push_back(Format("{}{} {}", child->GetName().ToStringView(), child->IsVisibleInTree() ? "" : " (hidden)", child->GetChildren().size()));
                }
                return SortedList(eastl::move(pieces));
            }

            PlaySession _session;
        };

    }  // namespace

    TEST_F(WorldStreamingDumpTest, ShownPiecesComeBackWithTheirValuesAndOnce) {
        LoadWorld();
        EngineEnvironment::UseSceneManager(_manager);
        Add(0.0);
        Add(6.0, "nodes/world_tree");
        Add(kApart);
        Settle();
        ASSERT_EQ(Pieces(), "Cell 0, Tree 1");
        Require(Node("Cell 0").FindTransform()).SetPosition({0.0f, 3.0f, 0.0f});

        ASSERT_NO_FATAL_FAILURE(DumpAndLoad());

        EXPECT_EQ(World().GetLoadedCount(), 2);
        EXPECT_EQ(World().GetPendingCount(), 0);
        EXPECT_EQ(Require(Node("Cell 0").FindTransform()).GetPosition().y, 3.0f);
        Settle();
        EXPECT_EQ(Tree(), "Cell 0 0, Tree 1 3");
    }

    TEST_F(WorldStreamingDumpTest, APieceHalfInOrHalfOutStreamsAnew) {
        LoadWorld(0.0f, {}, R"(nodesPerFrame="1")");
        EngineEnvironment::UseSceneManager(_manager);
        Add(0.0, "nodes/world_tree");
        const auto reaches = [this](StringView tree) {
            return WaitUntil([&] {
                Frame();
                return Tree() == tree;
            });
        };
        ASSERT_TRUE(reaches("Tree 0 (hidden) 1")) << Tree().c_str();

        ASSERT_NO_FATAL_FAILURE(DumpAndLoad());

        Settle();
        EXPECT_EQ(Tree(), "Tree 0 3");

        MoveFocus(static_cast<float>(kApart));
        ASSERT_TRUE(reaches("Tree 0 (hidden) 2")) << Tree().c_str();

        ASSERT_NO_FATAL_FAILURE(DumpAndLoad());

        Settle();
        EXPECT_EQ(Tree(), "");
    }

}  // namespace BECore::Tests
