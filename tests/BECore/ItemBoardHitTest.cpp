#include <BECore/Board/BoardSlots.h>
#include <BECore/Board/GridZoneComponent.h>
#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Format/Format.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        /// A tile of slot i of Hand stands with its centre at (105 + 10 i, 50), Over lies over Hand four units to the right, and a cell of Grid is 10 x 20 from (300, 100)
        constexpr StringView kHitBoardNodes = R"(<node name="Board"><components><component type="TransformComponent"/><component type="ItemBoardComponent" prefab="Tile"><moves>
  <move from="Hand" to="Discard" duration="0.5" ease="Linear"/>
</moves></component></components><children>
  <node name="Hand"><components><component type="TransformComponent" x="100" y="50"/><component type="RowZoneComponent"/></components></node>
  <node name="Over"><components><component type="TransformComponent" x="104" y="50"/><component type="RowZoneComponent"/></components></node>
  <node name="Discard"><components><component type="TransformComponent" x="100" y="200"/><component type="RowZoneComponent"/></components></node>
  <node name="Grid"><components><component type="TransformComponent" x="300" y="100"/><component type="GridZoneComponent" columns="2" rows="2" slotWidth="10" slotHeight="20"/></components></node>
  <node name="Bare"><components><component type="TransformComponent" x="500" y="100"/><component type="RectComponent" width="100" height="100"/><component type="GridZoneComponent" columns="3" rows="2"/></components></node>
</children></node>)";

        /// A tile a layer above the others
        constexpr StringView kRaisedItem = R"(<node name="Raised" layer="1"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/><component type="QuadRendererComponent"/>
</components></node>)";

        /// A tile that a state shows 30 units above its slot
        constexpr StringView kLiftedItem = R"(<node name="Lifted"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/><component type="QuadRendererComponent"/>
  <component type="ItemStatesComponent"><states><state name="raised" offsetY="-30"/></states></component>
</components></node>)";

        String Describe(const BoardHit& hit) {
            return Format("{}@{}:{}", hit.key, hit.zone.CStr(), hit.index);
        }

        bool TakeAll(const BoardHit& /*hit*/) {
            return true;
        }

    }  // namespace

    class ItemBoardHitTest : public ItemBoardTestBase {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(ItemBoardTestBase::SetUp());
            _folder.Write("Raised.xml", String(kRaisedItem));
            _folder.Write("Lifted.xml", String(kLiftedItem));
        }

        void TearDown() override {
            ItemBoardTestBase::TearDown();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
        }

        StringView GetBoardNodes() const override {
            return kHitBoardNodes;
        }

        /// Every answer under a pointer at @p point, the topmost first, as "key@zone:index"
        Vector<String> AnswersAt(Vec2 point, uint32_t sizeAs = 0) {
            Vector<String> answers;
            const Optional<BoardHit> taken = _board->HitTest(BoardRay::ThroughScenePoint(point), sizeAs, [&answers](const BoardHit& hit) {
                answers.push_back(Describe(hit));
                return false;
            });
            EXPECT_FALSE(taken.has_value());
            return answers;
        }

        /// The topmost answer under a pointer at @p point; "nothing" without one
        String TopAt(Vec2 point) {
            const Optional<BoardHit> hit = _board->HitTest(BoardRay::ThroughScenePoint(point), 0, TakeAll);
            return hit ? Describe(*hit) : String("nothing");
        }

        [[nodiscard]] GridZoneComponent& Grid(StringView name) const {
            return Require(Node(name).GetComponent<GridZoneComponent>());
        }

        /// A point of the scene given in the box space of the node @p name
        [[nodiscard]] Vec2 PointOf(const SceneNode& node, Vec2 boxPoint) const {
            return BoxOf(node).GetBoxToScene().TransformPoint(boxPoint);
        }
    };

    TEST_F(ItemBoardHitTest, AHitFollowsAZoneAndABoardThatAreMovedTurnedAndScaled) {
        TransformComponent& board = Require(Node("Board").FindTransform());
        board.SetPosition2D({1000.0f, 500.0f});
        board.SetRotationDegrees(30.0f);
        board.SetScale2D({2.0f, 3.0f});
        TransformComponent& zone = Require(Node("Hand").FindTransform());
        zone.SetRotationDegrees(60.0f);
        zone.SetScale2D({1.5f, 1.5f});
        Show({MakeBoardItem(1, "Hand"_intern, 0)});

        // Where the item is drawn is where it is hit, to the edges of its box
        const SceneNode& item = ItemNode(1);
        EXPECT_EQ(TopAt(CentreOf(1)), "1@Hand:0");
        EXPECT_EQ(TopAt(PointOf(item, {0.5f, 0.5f})), "1@Hand:0");
        EXPECT_EQ(TopAt(PointOf(item, {9.5f, 19.5f})), "1@Hand:0");
        EXPECT_EQ(TopAt(PointOf(item, {-0.5f, 10.0f})), "nothing");
        EXPECT_EQ(TopAt(PointOf(item, {5.0f, 20.5f})), "nothing");
        // The free slot beside it, in the box space of the zone's node
        EXPECT_EQ(TopAt(PointOf(Node("Hand"), {15.0f, 0.0f})), "0@Hand:1");
    }

    TEST_F(ItemBoardHitTest, TheItemDrawnOnTopAnswersFirstByItsLayerThenByTheOrderOfZonesAndSlots) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Over"_intern, 0)});
        EXPECT_EQ(TopAt({107.0f, 50.0f}), "2@Over:0");
        EXPECT_EQ(TopAt({102.0f, 50.0f}), "1@Hand:0");

        Show({MakeBoardItem(1, "Hand"_intern, 0, {}, "Raised"_intern), MakeBoardItem(2, "Over"_intern, 0)});
        EXPECT_EQ(TopAt({107.0f, 50.0f}), "1@Hand:0");

        // Two items of one slot: the one drawn over the other
        Show({MakeBoardItem(3, "Discard"_intern, 0), MakeBoardItem(4, "Discard"_intern, 0)});
        EXPECT_EQ(AnswersAt({105.0f, 200.0f}), (Vector<String>{"4@Discard:0", "3@Discard:0", "4@Discard:0"}));
    }

    TEST_F(ItemBoardHitTest, ARefusedAnswerLetsTheNextOneThroughItemsThenSlotsThenAreas) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Over"_intern, 0), MakeBoardItem(3, "Bare"_intern, 0)});

        EXPECT_EQ(AnswersAt({107.0f, 50.0f}), (Vector<String>{"2@Over:0", "1@Hand:0", "2@Over:0", "1@Hand:0"}));
        EXPECT_EQ(AnswersAt({505.0f, 110.0f}), (Vector<String>{"3@Bare:0", "3@Bare:0", "0@Bare:-1"}));
        const Optional<BoardHit> slot = _board->HitTest(BoardRay::ThroughScenePoint({505.0f, 110.0f}), 0, [](const BoardHit& hit) { return hit.zone == "Bare"_intern && hit.key == 0; });
        ASSERT_TRUE(slot.has_value());
        EXPECT_EQ(slot->index, -1);
    }

    TEST_F(ItemBoardHitTest, AnItemThatCannotBeSeenOrDoesNotRestIsPassedOverWhileItsSlotKeepsItsPlace) {
        // An empty face on the root leaves nothing to see, and the slot is taken all the same
        Show({MakeBoardItem(1, "Hand"_intern, 0, {}, "Chip"_intern)});
        EXPECT_EQ(AnswersAt({105.0f, 50.0f}), (Vector<String>{"1@Hand:0"}));
        EXPECT_FALSE(ItemNode(1).IsVisible());

        // In flight: neither where it is, nor as the key of the slot it is bound for
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0)});
        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        ASSERT_TRUE(_board->IsMoving(1));
        EXPECT_EQ(TopAt(CentreOf(1)), "nothing");
        EXPECT_EQ(AnswersAt({105.0f, 200.0f}), (Vector<String>{"0@Discard:0"})) << "item 2 waits there to leave";

        _board->FinishMoves();
        EXPECT_EQ(TopAt({105.0f, 200.0f}), "1@Discard:0");
    }

    TEST_F(ItemBoardHitTest, ABoardAsleepOrHiddenAndARayThatNeverMeetsItHaveNothingUnderThem) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        const Vec3 above{105.0f, 50.0f, 100.0f};
        const auto hits = [this](const BoardRay& ray) { return _board->HitTest(ray, 0, TakeAll).has_value(); };
        EXPECT_TRUE(hits({.origin = above, .direction = {0.0f, 0.0f, -1.0f}}));
        // A slanted ray meets the board away from the point under its origin
        EXPECT_TRUE(hits({.origin = {5.0f, 50.0f, 100.0f}, .direction = {1.0f, 0.0f, -1.0f}}));
        EXPECT_FALSE(hits({.origin = above, .direction = {0.0f, 0.0f, 1.0f}}));
        EXPECT_FALSE(hits({.origin = {0.0f, 50.0f, 0.0f}, .direction = {1.0f, 0.0f, 0.0f}}));

        _board->SetEnabled(false);
        EXPECT_EQ(TopAt({105.0f, 50.0f}), "nothing");
        _board->SetEnabled(true);

        Node("Board").SetVisible(false);
        EXPECT_EQ(TopAt({105.0f, 50.0f}), "nothing");
        Node("Board").SetVisible(true);

        Require(Node("Board").FindTransform()).SetScale2D({0.0f, 1.0f});
        EXPECT_EQ(TopAt({0.0f, 50.0f}), "nothing");
    }

    TEST_F(ItemBoardHitTest, AnItemIsHitBothWhereItsSlotPutsItAndWhereAStateShowsIt) {
        BoardViewItem item = MakeBoardItem(1, "Hand"_intern, 0, {}, "Lifted"_intern);
        item.states.push_back("raised"_intern);
        Show({item});
        ExpectCentre(1, 105.0f, 20.0f);

        EXPECT_EQ(TopAt({105.0f, 20.0f}), "1@Hand:0");
        EXPECT_EQ(AnswersAt({105.0f, 50.0f}), (Vector<String>{"1@Hand:0", "1@Hand:0"}));
        EXPECT_EQ(TopAt({105.0f, 5.0f}), "nothing");
    }

    TEST_F(ItemBoardHitTest, AFreeSlotTakesItsBoxFromTheZoneThenFromAnItemOfItThenFromTheOneNamed) {
        // A slot size of the zone: every cell of an empty grid
        EXPECT_EQ(AnswersAt({315.0f, 130.0f}), (Vector<String>{"0@Grid:3"}));

        // None, and no item anywhere: the area alone
        EXPECT_EQ(AnswersAt({545.0f, 130.0f}), (Vector<String>{"0@Bare:-1"}));

        // The item the caller names gives its size to the cells
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        EXPECT_EQ(AnswersAt({515.0f, 130.0f}, 1), (Vector<String>{"0@Bare:4", "0@Bare:-1"}));
        EXPECT_EQ(AnswersAt({515.0f, 130.0f}), (Vector<String>{"0@Bare:-1"}));

        // An item standing in the zone goes before it: cells of 8 x 8
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Bare"_intern, 0, {}, "Chip"_intern)});
        EXPECT_EQ(AnswersAt({512.0f, 112.0f}, 1), (Vector<String>{"0@Bare:4", "0@Bare:-1"}));
        EXPECT_EQ(AnswersAt({515.0f, 130.0f}, 1), (Vector<String>{"0@Bare:-1"}));
    }

    TEST_F(ItemBoardHitTest, AZoneWhoseNodeIsHiddenHasNoSlotAndNoAreaButKeepsItsItems) {
        Show({MakeBoardItem(1, "Bare"_intern, 0)});

        Node("Bare").SetVisible(false);

        EXPECT_EQ(AnswersAt({505.0f, 110.0f}), (Vector<String>{"1@Bare:0"}));
        EXPECT_EQ(TopAt({545.0f, 190.0f}), "nothing");
    }

    TEST_F(ItemBoardHitTest, AFlippedGridAnswersWithTheSlotThatStandsThere) {
        Grid("Grid").SetFlip(true, true);

        EXPECT_EQ(TopAt({305.0f, 110.0f}), "0@Grid:3");
        EXPECT_EQ(TopAt({315.0f, 130.0f}), "0@Grid:0");

        // Also before the board has placed anything by the flip
        Show({MakeBoardItem(1, "Grid"_intern, 0)});
        Grid("Grid").SetFlip(false, false);
        Update();
        EXPECT_EQ(TopAt({305.0f, 110.0f}), "1@Grid:0");
    }

    TEST_F(ItemBoardHitTest, AGridOfAnySizeAFileMaySayIsWalkedWithinALimit) {
        constexpr int32_t kMost = std::numeric_limits<int32_t>::max();
        const auto cell = [](int32_t column) { return Vec2{305.0f + 10.0f * static_cast<float>(column), 110.0f}; };
        Grid("Grid").SetGrid(kMost, kMost);

        EXPECT_EQ(TopAt(cell(kMaxZoneSlots - 1)), Format("0@Grid:{}", kMaxZoneSlots - 1));
        EXPECT_EQ(TopAt(cell(kMaxZoneSlots)), "nothing");

        Grid("Grid").SetGrid(-5, -5);
        EXPECT_EQ(TopAt({305.0f, 110.0f}), "0@Grid:0");

        Grid("Grid").SetSlotSize({std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()});
        EXPECT_EQ(TopAt({305.0f, 110.0f}), "nothing");
    }

    TEST_F(ItemBoardHitTest, AWarmBoardAnswersARayWithoutAllocating) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Over"_intern, 0), MakeBoardItem(3, "Bare"_intern, 4)});
        size_t answers = 0;
        const auto test = [this, &answers] {
            for (const Vec2 point : {Vec2{107.0f, 50.0f}, Vec2{315.0f, 130.0f}, Vec2{515.0f, 130.0f}, Vec2{0.0f, 0.0f}}) {
                static_cast<void>(_board->HitTest(BoardRay::ThroughScenePoint(point), 1, [&answers](const BoardHit&) {
                    ++answers;
                    return false;
                }));
            }
        };
        test();
        ASSERT_GT(answers, 0u);

        ExpectNoAllocations(test);
    }

}  // namespace BECore::Tests
