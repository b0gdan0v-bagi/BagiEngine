#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Events/EventsByName.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A centred row to hold items in, a row below it and one more; a Tile is 10 x 20
        constexpr StringView kGrabBoardNodes = R"(<node name="Board"><components><component type="TransformComponent"/><component type="ItemBoardComponent" prefab="Tile"><moves>
  <move from="Hand" to="Hand" duration="0.5" ease="Linear"/>
  <move from="Hand" to="Discard" duration="0.5" ease="Linear"/>
  <move from="Discard" to="Hand" duration="0.5" ease="Linear"/>
</moves></component></components><children>
  <node name="Hand"><components><component type="TransformComponent" x="100" y="50"/><component type="RowZoneComponent" align="Center"/></components></node>
  <node name="Discard"><components><component type="TransformComponent" x="100" y="200"/><component type="RowZoneComponent"/></components></node>
  <node name="Pile"><components><component type="TransformComponent" x="500" y="400"/><component type="RowZoneComponent"/></components></node>
</children></node>)";

    }  // namespace

    class ItemBoardGrabTest : public ItemBoardTestBase {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(ItemBoardTestBase::SetUp());
            const auto subscribed =
                _subscriptions.emplace().Subscribe(TypedRef::Of(*_board), "itemArrived", [this](const EventView& view) { _arrived.push_back(Require(view.As<ItemArrival>()).key); });
            ASSERT_TRUE(subscribed.has_value());
            _arrived.reserve(16);
        }

        void TearDown() override {
            _subscriptions.reset();
            ItemBoardTestBase::TearDown();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
        }

        StringView GetBoardNodes() const override {
            return kGrabBoardNodes;
        }

        void Step(double seconds) {
            CoreManager::GetTime().Advance(seconds);
            Update();
        }

        /// Grabs the item of @p key and carries it by @p delta
        void Take(uint32_t key, Vec2 delta) {
            ASSERT_TRUE(_board->GrabItem(key));
            _board->CarryItem(key, {delta.x, delta.y, 0.0f});
        }

        Optional<EventSubscriptions> _subscriptions;
        Vector<uint32_t> _arrived;
    };

    TEST_F(ItemBoardGrabTest, ACarriedItemStandsAsFarFromWhereItWasGrabbedAsTheSceneDeltaSaysWhateverTheBoardIsTurnedAndScaledBy) {
        TransformComponent& board = Require(Node("Board").FindTransform());
        board.SetPosition2D({1000.0f, 500.0f});
        board.SetRotationDegrees(90.0f);
        board.SetScale2D({2.0f, 3.0f});
        Require(Node("Hand").FindTransform()).SetRotationDegrees(30.0f);
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        const Vec2 centre = CentreOf(1);
        const Affine2D box = BoxOf(ItemNode(1)).GetBoxToScene();

        ASSERT_NO_FATAL_FAILURE(Take(1, {30.0f, -10.0f}));
        ExpectCentre(1, centre.x + 30.0f, centre.y - 10.0f);
        const Affine2D carried = BoxOf(ItemNode(1)).GetBoxToScene();
        EXPECT_NEAR(carried.axisX.x, box.axisX.x, kPlaceTolerance);
        EXPECT_NEAR(carried.axisX.y, box.axisX.y, kPlaceTolerance);
        EXPECT_NEAR(carried.axisY.y, box.axisY.y, kPlaceTolerance);

        // From the grab, not from the last carry
        _board->CarryItem(1, {1.0f, 2.0f, 0.0f});
        ExpectCentre(1, centre.x + 1.0f, centre.y + 2.0f);
    }

    TEST_F(ItemBoardGrabTest, AViewThatLeavesTheItemItsSlotKeepsItCarriedAlsoWhenTheSlotMovesAndThePrefabChanges) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        ASSERT_NO_FATAL_FAILURE(Take(1, {40.0f, 100.0f}));

        // A second item closes the centred row up under the first one
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)});
        EXPECT_TRUE(_board->IsGrabbed(1));
        EXPECT_FALSE(_board->IsMoving(1));
        ExpectCentre(1, 140.0f, 150.0f);

        Require(Node("Hand").FindTransform()).SetPosition2D({300.0f, 50.0f});
        Update();
        ExpectCentre(1, 140.0f, 150.0f);

        Show({MakeBoardItem(1, "Hand"_intern, 0, "x"_intern, "Chip"_intern), MakeBoardItem(2, "Hand"_intern, 1)});
        EXPECT_TRUE(_board->IsGrabbed(1));
        ExpectCentre(1, 140.0f, 150.0f);
        EXPECT_EQ(ItemNode(1).GetLayer(), 1);

        _board->ReleaseItem(1);
        EXPECT_FALSE(_board->IsGrabbed(1));
        EXPECT_TRUE(_board->IsMoving(1));
        ExpectCentre(1, 140.0f, 150.0f);
        Step(0.25);
        Step(0.25);
        // The slot as it is now: of a centred row of two, asked with the width of the chip
        ExpectCentre(1, 296.0f, 50.0f);
        EXPECT_EQ(ItemNode(1).GetLayer(), 0);
        EXPECT_EQ(_arrived, (Vector<uint32_t>{1}));
    }

    TEST_F(ItemBoardGrabTest, AViewThatGivesAnotherSlotEndsTheGrabAndMovesTheItemFromWhereItIsCarried) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        ASSERT_NO_FATAL_FAILURE(Take(1, {0.0f, 100.0f}));

        Show({MakeBoardItem(1, "Discard"_intern, 0)});

        EXPECT_FALSE(_board->IsGrabbed(1));
        EXPECT_TRUE(_board->IsMoving(1));
        ExpectCentre(1, 100.0f, 150.0f);
        Step(0.25);
        ExpectCentre(1, 102.5f, 175.0f);
        Step(0.25);
        ExpectCentre(1, 105.0f, 200.0f);
        EXPECT_EQ(_arrived, (Vector<uint32_t>{1}));

        // No rule from the discards to the pile: the item is simply there
        ASSERT_NO_FATAL_FAILURE(Take(1, {0.0f, 100.0f}));
        Show({MakeBoardItem(1, "Pile"_intern, 0)});
        EXPECT_FALSE(_board->IsGrabbed(1));
        EXPECT_FALSE(_board->IsMoving(1));
        ExpectCentre(1, 505.0f, 400.0f);
        EXPECT_EQ(ItemNode(1).GetLayer(), 0);
    }

    TEST_F(ItemBoardGrabTest, AKeyThatIsGoneEndsTheGrabAndItsInstanceWaitsWhereItWasCarriedToWhileTheViewMoves) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0)});
        const IntrusivePtr<SceneNode> taken(&ItemNode(1));
        ASSERT_NO_FATAL_FAILURE(Take(1, {0.0f, 100.0f}));

        Show({MakeBoardItem(2, "Hand"_intern, 0)});

        EXPECT_FALSE(_board->IsGrabbed(1));
        EXPECT_TRUE(taken->IsVisible());
        const Vec2 waiting = BoxOf(*taken).GetBoxToScene().TransformPoint({5.0f, 10.0f});
        EXPECT_NEAR(waiting.y, 150.0f, kPlaceTolerance);
        Step(0.25);
        Step(0.25);
        EXPECT_FALSE(taken->IsVisible());

        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0)});
        EXPECT_FALSE(_board->IsGrabbed(1));
    }

    TEST_F(ItemBoardGrabTest, AReleaseWithNoRuleForTheZoneOrNoTimeToMoveInPutsTheItemBackAtOnce) {
        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        ASSERT_NO_FATAL_FAILURE(Take(1, {50.0f, 50.0f}));

        _board->ReleaseItem(1);

        EXPECT_FALSE(_board->IsMoving());
        ExpectCentre(1, 105.0f, 200.0f);
        EXPECT_EQ(ItemNode(1).GetLayer(), 0);

        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        _board->FinishMoves();
        _board->SetDurationScale(0.0f);
        ASSERT_NO_FATAL_FAILURE(Take(1, {50.0f, 50.0f}));
        _board->ReleaseItem(1);
        EXPECT_FALSE(_board->IsMoving());
        ExpectCentre(1, 100.0f, 50.0f);
        Step(0.25);
        EXPECT_EQ(_arrived, (Vector<uint32_t>{1})) << "of the move FinishMoves() landed";
    }

    TEST_F(ItemBoardGrabTest, AGrabEndsAMoveWithNoReportAndLetsGoWhatWaitedForIt) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0)});
        const IntrusivePtr<SceneNode> captured(&ItemNode(2));
        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        Step(0.25);
        const Vec2 onTheWay = CentreOf(1);

        ASSERT_TRUE(_board->GrabItem(1));

        EXPECT_FALSE(_board->IsMoving());
        EXPECT_FALSE(captured->IsVisible());
        Step(0.5);
        ExpectCentre(1, onTheWay.x, onTheWay.y);
        EXPECT_TRUE(_arrived.empty());
    }

    TEST_F(ItemBoardGrabTest, OnlyAnItemThatIsShownSeenAndFreeIsTaken) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0, {}, "Chip"_intern)});

        EXPECT_FALSE(_board->GrabItem(7));
        EXPECT_FALSE(_board->GrabItem(2)) << "an empty face on the root";
        ASSERT_TRUE(_board->GrabItem(1));
        EXPECT_FALSE(_board->GrabItem(1)) << "held already";

        _board->CarryItem(2, {50.0f, 0.0f, 0.0f});
        _board->CarryItem(7, {50.0f, 0.0f, 0.0f});
        _board->ReleaseItem(2);
        _board->ReleaseItem(7);
        ExpectCentre(2, 104.0f, 200.0f);

        _board->SetEnabled(false);
        EXPECT_FALSE(_board->GrabItem(1));
    }

    TEST_F(ItemBoardGrabTest, ABoardThatFallsAsleepDropsItsGrabsAndFinishingTheMovesLeavesThem) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        ASSERT_NO_FATAL_FAILURE(Take(1, {40.0f, 0.0f}));

        _board->FinishMoves();
        EXPECT_TRUE(_board->IsGrabbed(1));
        ExpectCentre(1, 140.0f, 50.0f);

        _board->SetEnabled(false);
        EXPECT_FALSE(_board->IsGrabbed(1));
        _board->SetEnabled(true);
        ExpectCentre(1, 100.0f, 50.0f);
        EXPECT_EQ(ItemNode(1).GetLayer(), 0);
        EXPECT_TRUE(_arrived.empty());
    }

    TEST_F(ItemBoardGrabTest, AHeldItemIsDrawnAndHitOverTheOthersAndItsSlotNamesNoItem) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0)});
        Draw();
        ASSERT_LT(GetScene().GetDrawRank(ItemNode(1)), GetScene().GetDrawRank(ItemNode(2)));

        ASSERT_NO_FATAL_FAILURE(Take(1, {5.0f, 150.0f}));
        Draw();

        EXPECT_GT(GetScene().GetDrawRank(ItemNode(1)), GetScene().GetDrawRank(ItemNode(2)));
        const auto first = [this](Vec2 point) { return Require(_board->HitTest(BoardRay::ThroughScenePoint(point), 0, [](const BoardHit&) { return true; })); };
        EXPECT_EQ(first({105.0f, 200.0f}).key, 1u);
        const BoardHit home = first({97.0f, 50.0f});
        EXPECT_EQ(home.zone, "Hand"_intern);
        EXPECT_EQ(home.index, 0);
        EXPECT_EQ(home.key, 0u);
    }

    TEST_F(ItemBoardGrabTest, FramesThatCarryAnItemAllocateNothing) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0)});
        ASSERT_TRUE(_board->GrabItem(1));
        float along = 0.0f;
        const auto frames = [this, &along] {
            for (int frame = 0; frame < 8; ++frame) {
                along += 1.0f;
                _board->CarryItem(1, {along, along, 0.0f});
                Step(0.25);
                Draw();
            }
        };
        frames();
        _renderer->calls.reserve(64);

        ExpectNoAllocations(frames);
    }

}  // namespace BECore::Tests
