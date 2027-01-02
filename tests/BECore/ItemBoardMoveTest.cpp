#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Board/RowZoneComponent.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Events/EventsByName.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The zones of kBoardNodes, a stack to draw from, and two more rows; a Tile of slot i of a row stands with its centre at 5 + 10 i from the row's origin
        constexpr StringView kMoveBoardNodes = R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="Tile"><moves>
  <move from="Hand" to="Pile" duration="0"/>
  <move from="Wall" to="Hand" duration="0.5" ease="Linear" arc="20"/>
  <move from="Hand" to="Discard" duration="0.5" ease="Linear" arc="20"/>
  <move from="Discard" to="Hand" duration="0.5" ease="Linear"/>
  <move from="Discard" to="Discard" duration="0.5" ease="Linear"/>
  <move from="Hand" duration="1" ease="Linear"/>
</moves></component></components><children>
  <node name="Hand"><components><component type="TransformComponent" x="100" y="50"/><component type="RowZoneComponent"/></components></node>
  <node name="Discard"><components><component type="TransformComponent" x="100" y="200"/><component type="RowZoneComponent"/></components></node>
  <node name="Wall"><components><component type="TransformComponent" x="300" y="300"/><component type="StackZoneComponent"/></components></node>
  <node name="Side"><components><component type="TransformComponent" x="400" y="100"/><component type="RowZoneComponent" slotWidth="20" slotHeight="40"/></components></node>
  <node name="Pile"><components><component type="TransformComponent" x="500" y="400"/><component type="RowZoneComponent"/></components></node>
</children></node>)";

        BoardViewItem ComingFrom(BoardViewItem item, PoolString zone, int32_t index = 0) {
            item.from = zone;
            item.fromIndex = index;
            return item;
        }

        /// What a board reported, in order
        struct Arrivals {
            explicit Arrivals(ItemBoardComponent& board) {
                const auto subscribed = subscriptions.Subscribe(TypedRef::Of(board), "itemArrived", [this](const EventView& view) {
                    const ItemArrival arrival = Require(view.As<ItemArrival>());
                    list.push_back(arrival);
                    if (onArrival) {
                        onArrival(arrival);
                    }
                });
                EXPECT_TRUE(subscribed.has_value());
                list.reserve(16);
            }

            [[nodiscard]] Vector<uint32_t> Keys() const {
                Vector<uint32_t> keys;
                for (const ItemArrival& arrival : list) {
                    keys.push_back(arrival.key);
                }
                return keys;
            }

            Vector<ItemArrival> list;
            MoveOnlyFunction<void(const ItemArrival&)> onArrival;
            EventSubscriptions subscriptions;
        };

    }  // namespace

    class ItemBoardMoveTest : public ItemBoardTestBase {
    protected:
        void TearDown() override {
            ItemBoardTestBase::TearDown();
            CoreManager::GetTime().Reset();
        }

        StringView GetBoardNodes() const override {
            return kMoveBoardNodes;
        }

        /// A frame of @p seconds; powers of two keep the sums of a test exact
        void Step(double seconds) {
            CoreManager::GetTime().Advance(seconds);
            Update();
        }

        void WriteBoardField(StringView field, const PropertyValue& value) {
            ASSERT_TRUE(SetProperty(TypedRef::Of(*_board), field, value).has_value());
            _board->OnPropertyWritten(field);
        }

        [[nodiscard]] float HeightOf(uint32_t key) const {
            return ItemNode(key).FindTransform()->GetPosition().z;
        }

        [[nodiscard]] static int32_t LayerOfChild(const SceneNode& item, StringView name) {
            return Require(FindNodeBelow(item, name)).GetLayer();
        }
    };

    TEST_F(ItemBoardMoveTest, AnItemFliesAlongTheArcOfItsRuleOnRaisedLayersAndLandsExactlyOnItsSlot) {
        Arrivals arrivals(*_board);
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        EXPECT_FALSE(_board->IsMoving()) << "a new item that comes from nowhere appears on its slot";

        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        EXPECT_TRUE(_board->IsMoving(1));
        ExpectCentre(1, 105.0f, 50.0f);

        Step(0.125);
        ExpectCentre(1, 105.0f, 50.0f + 150.0f * 0.25f - 15.0f);
        Step(0.125);
        ExpectCentre(1, 105.0f, 125.0f - 20.0f);
        EXPECT_FLOAT_EQ(HeightOf(1), 20.0f);
        EXPECT_FLOAT_EQ(Require(_board->FindPlacement(1)).position.z, 20.0f);
        EXPECT_EQ(ItemNode(1).GetLayer(), 1);
        EXPECT_EQ(LayerOfChild(ItemNode(1), "Shadow"), 0);
        EXPECT_TRUE(arrivals.list.empty());

        Step(0.25);
        EXPECT_FALSE(_board->IsMoving());
        EXPECT_EQ(Require(_board->FindPlacement(1)).position, (Vec3{105.0f, 200.0f, 0.0f}));
        ExpectCentre(1, 105.0f, 200.0f);
        EXPECT_EQ(ItemNode(1).GetLayer(), 0);
        EXPECT_EQ(LayerOfChild(ItemNode(1), "Shadow"), -1);
        ASSERT_EQ(arrivals.list.size(), 1u);
        EXPECT_EQ(arrivals.list[0].key, 1u);
        EXPECT_EQ(arrivals.list[0].zone, "Discard"_intern);
        EXPECT_EQ(arrivals.list[0].index, 0);
    }

    TEST_F(ItemBoardMoveTest, TheFirstRuleThatMatchesTheTwoZonesCountsAndWithoutOneTheItemSnaps) {
        Arrivals arrivals(*_board);
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)});

        // Hand to Pile is a rule of no time, ahead of the one for anything from the hand; no rule leaves the wall for the pile
        Show({MakeBoardItem(1, "Pile"_intern, 0), MakeBoardItem(2, "Wall"_intern, 0)});

        EXPECT_FALSE(_board->IsMoving(1));
        ExpectCentre(1, 505.0f, 400.0f);
        EXPECT_TRUE(_board->IsMoving(2)) << "the rule for anything from the hand";

        Step(0.25);
        Step(0.25);
        ExpectCentre(2, (115.0f + 300.0f) * 0.5f, (50.0f + 300.0f) * 0.5f);
        Step(0.25);
        Step(0.25);

        Show({MakeBoardItem(1, "Pile"_intern, 0), MakeBoardItem(2, "Pile"_intern, 1)});
        EXPECT_FALSE(_board->IsMoving());
        ExpectCentre(2, 515.0f, 400.0f);
        EXPECT_EQ(arrivals.Keys(), (Vector<uint32_t>{2})) << "a snap is no move";
    }

    TEST_F(ItemBoardMoveTest, TheTurnAndTheScaleGoTheShortWayToThoseOfTheSlot) {
        Node("Side").FindTransform()->SetRotationDegrees(270.0f);
        Show({MakeBoardItem(1, "Hand"_intern, 0)});

        Show({MakeBoardItem(1, "Side"_intern, 0)});
        Step(0.25);
        Step(0.25);

        EXPECT_NEAR(ItemNode(1).FindTransform()->GetRotationDegrees(), -45.0f, kPlaceTolerance);
        EXPECT_NEAR(ItemNode(1).FindTransform()->GetScale2D().x, 1.5f, kPlaceTolerance);
        // The middle of the way from the hand to the middle of the first slot of the turned row
        ExpectCentre(1, (105.0f + 400.0f) * 0.5f, (50.0f + 90.0f) * 0.5f);

        Step(0.25);
        Step(0.25);
        EXPECT_NEAR(ItemNode(1).FindTransform()->GetRotationDegrees(), -90.0f, kPlaceTolerance);
        ExpectCentre(1, 400.0f, 90.0f);
    }

    TEST_F(ItemBoardMoveTest, ANewItemComesFromTheSlotItsViewNames) {
        LogRecorder log;

        Show({ComingFrom(MakeBoardItem(1, "Hand"_intern, 0), "Wall"_intern), MakeBoardItem(2, "Hand"_intern, 1), ComingFrom(MakeBoardItem(3, "Hand"_intern, 2), "Nowhere"_intern),
              ComingFrom(MakeBoardItem(4, "Hand"_intern, 3), "Nowhere"_intern)});
        LogEvent::Flush();

        ExpectCentre(1, 300.0f, 300.0f);
        ExpectCentre(2, 115.0f, 50.0f);
        ExpectCentre(3, 125.0f, 50.0f);
        EXPECT_TRUE(_board->IsMoving(1));
        EXPECT_FALSE(_board->IsMoving(3));
        EXPECT_EQ(log.Count(LogLevel::Error, {"no zone 'Nowhere'"}), 1u);

        Step(0.25);
        ExpectCentre(1, (300.0f + 105.0f) * 0.5f, 175.0f - 20.0f);
        Step(0.25);
        ExpectCentre(1, 105.0f, 50.0f);

        // Only a key that is new comes from anywhere
        Show({ComingFrom(MakeBoardItem(1, "Hand"_intern, 0), "Wall"_intern)});
        EXPECT_FALSE(_board->IsMoving());
        ExpectCentre(1, 105.0f, 50.0f);
    }

    TEST_F(ItemBoardMoveTest, ANewSlotStartsFromWhereTheItemIsAndTheSameOneGoesOn) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        Step(0.25);

        // The same slot again, with another prefab: the new instance takes over the way
        Show({MakeBoardItem(1, "Discard"_intern, 0, {}, "Corner"_intern)});
        EXPECT_EQ(ItemNode(1).GetSourceRef(), "Corner"_intern);
        EXPECT_EQ(ItemNode(1).GetLayer(), 1);
        ExpectCentre(1, 105.0f, 105.0f);
        Step(0.125);
        ExpectCentre(1, 105.0f, 162.5f - 15.0f);

        Show({MakeBoardItem(1, "Hand"_intern, 1, {}, "Corner"_intern)});
        ExpectCentre(1, 105.0f, 147.5f);
        Step(0.25);
        ExpectCentre(1, 110.0f, (147.5f + 50.0f) * 0.5f);
        EXPECT_FLOAT_EQ(HeightOf(1), 7.5f);
        Step(0.25);
        ExpectCentre(1, 115.0f, 50.0f);
        EXPECT_FALSE(_board->IsMoving());
    }

    TEST_F(ItemBoardMoveTest, WhatTheSceneMovesUnderAMoveBendsItsWayAndPlacesARestingItemAtOnce) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Pile"_intern, 0)});
        const BoardView next = MakeBoardView({MakeBoardItem(1, "Discard"_intern, 0), MakeBoardItem(2, "Pile"_intern, 0)});
        _board->Show(next);
        Step(0.25);

        Node("Discard").FindTransform()->SetPosition2D({200.0f, 200.0f});
        Step(0.0);
        ExpectCentre(1, (105.0f + 205.0f) * 0.5f, 105.0f);

        // A view published before the board's next update finds the zones moved by the scene, not by the view
        Node("Discard").FindTransform()->SetPosition2D({300.0f, 200.0f});
        Node("Pile").FindTransform()->SetPosition2D({600.0f, 400.0f});
        _board->Show(next);

        EXPECT_FALSE(_board->IsMoving(2));
        ExpectCentre(2, 605.0f, 400.0f);
        ExpectCentre(1, (105.0f + 305.0f) * 0.5f, 105.0f);
        Step(0.25);
        EXPECT_FALSE(_board->IsMoving());
        ExpectCentre(1, 305.0f, 200.0f);
    }

    TEST_F(ItemBoardMoveTest, AnItemThatLeftStaysUnderTheOneThatTakesItsSlotUntilTheMovesOfThatViewHaveLanded) {
        // No lift, so that the draw keys alone say who is on top
        ASSERT_NO_FATAL_FAILURE(WriteBoardField("flightLayer", int32_t{0}));
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0)});
        const IntrusivePtr<SceneNode> captured(&ItemNode(2));

        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        Draw();

        EXPECT_TRUE(captured->IsVisible());
        EXPECT_EQ(_board->GetItemCount(), 1u);
        EXPECT_EQ(_board->FindItemNode(2), nullptr);
        EXPECT_LT(GetScene().GetDrawRank(*captured), GetScene().GetDrawRank(ItemNode(1)));

        // The key is free for another instance while the former one waits, and a view that begins nothing does not end the wait
        Step(0.25);
        Show({MakeBoardItem(1, "Discard"_intern, 0), MakeBoardItem(2, "Pile"_intern, 0)});
        EXPECT_NE(&ItemNode(2), captured.Get());
        EXPECT_TRUE(captured->IsVisible());

        Step(0.25);
        EXPECT_FALSE(captured->IsVisible());

        // A view that begins no move lets go at once
        const IntrusivePtr<SceneNode> other(&ItemNode(2));
        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        EXPECT_FALSE(other->IsVisible());
    }

    TEST_F(ItemBoardMoveTest, FinishMovesLandsEveryItemAndLetsTheLeavingOnesGo) {
        Arrivals arrivals(*_board);
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0)});
        const IntrusivePtr<SceneNode> captured(&ItemNode(2));
        Show({MakeBoardItem(1, "Discard"_intern, 0), ComingFrom(MakeBoardItem(3, "Hand"_intern, 0), "Wall"_intern)});

        _board->FinishMoves();

        EXPECT_FALSE(_board->IsMoving());
        EXPECT_FALSE(captured->IsVisible());
        ExpectCentre(1, 105.0f, 200.0f);
        ExpectCentre(3, 105.0f, 50.0f);
        EXPECT_EQ(ItemNode(3).GetLayer(), 0);
        EXPECT_EQ(arrivals.Keys(), (Vector<uint32_t>{1, 3}));
    }

    TEST_F(ItemBoardMoveTest, TheDurationScaleStretchesTheRunningMovesAndZeroMakesNone) {
        Arrivals arrivals(*_board);
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        _board->SetDurationScale(2.0f);
        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        Step(0.25);
        Step(0.25);
        ExpectCentre(1, 105.0f, 105.0f);

        _board->SetDurationScale(0.0f);
        Step(0.0);
        EXPECT_FALSE(_board->IsMoving());
        ExpectCentre(1, 105.0f, 200.0f);
        EXPECT_EQ(arrivals.Keys(), (Vector<uint32_t>{1}));

        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        EXPECT_FALSE(_board->IsMoving());
        ExpectCentre(1, 105.0f, 50.0f);
        EXPECT_EQ(arrivals.list.size(), 1u);
    }

    TEST_F(ItemBoardMoveTest, AListenerOfAnArrivalSeesTheBoardSettledAndMayPublishTheNextView) {
        Arrivals arrivals(*_board);
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        arrivals.onArrival = [this, &arrivals](const ItemArrival& arrival) {
            EXPECT_FALSE(_board->IsMoving(arrival.key));
            if (arrivals.list.size() == 1) {
                ExpectCentre(1, 105.0f, 200.0f);
                Show({MakeBoardItem(1, "Hand"_intern, 0)});
                EXPECT_TRUE(_board->IsMoving(1));
                // Lands at once, and its report waits for this call to return
                _board->FinishMoves();
                EXPECT_EQ(arrivals.list.size(), 1u);
            }
        };
        Show({MakeBoardItem(1, "Discard"_intern, 0)});

        Step(0.25);
        Step(0.25);

        ASSERT_EQ(arrivals.list.size(), 2u);
        EXPECT_EQ(arrivals.list[1].zone, "Hand"_intern);
        ExpectCentre(1, 105.0f, 50.0f);
    }

    TEST_F(ItemBoardMoveTest, ABoardThatFallsAsleepLandsItsMovesAndMakesNoneAsleep) {
        Arrivals arrivals(*_board);
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        Show({MakeBoardItem(1, "Discard"_intern, 0)});

        _board->SetEnabled(false);

        EXPECT_FALSE(_board->IsMoving());
        EXPECT_EQ(arrivals.Keys(), (Vector<uint32_t>{1}));
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        EXPECT_FALSE(_board->IsMoving());
        _board->SetEnabled(true);
        ExpectCentre(1, 105.0f, 50.0f);
    }

    TEST_F(ItemBoardMoveTest, AMovingBoardAsksForFramesUntilItHasLanded) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        EXPECT_FALSE(AsksForFrames());

        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        EXPECT_TRUE(AsksForFrames());

        _board->FinishMoves();
        EXPECT_FALSE(AsksForFrames());
    }

    TEST_F(ItemBoardMoveTest, AHeldMoveStandsAsksForNoFramesAndGoesOnFromThere) {
        Arrivals arrivals(*_board);
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        Step(0.25);

        _board->SetMotionHeld(true);

        EXPECT_FALSE(AsksForFrames(0.25));
        ExpectCentre(1, 105.0f, 105.0f);
        EXPECT_FLOAT_EQ(HeightOf(1), 20.0f);
        EXPECT_EQ(ItemNode(1).GetLayer(), 1);
        EXPECT_TRUE(_board->IsMoving(1));
        EXPECT_TRUE(arrivals.list.empty());

        _board->SetMotionHeld(false);

        EXPECT_TRUE(WantsFrame()) << "a loop that sleeps is woken by letting go";
        Step(0.125);
        ExpectCentre(1, 105.0f, 162.5f - 15.0f);
        EXPECT_TRUE(_board->IsMoving(1));
        Step(0.125);
        ExpectCentre(1, 105.0f, 200.0f);
        EXPECT_FALSE(_board->IsMoving());
        EXPECT_EQ(arrivals.Keys(), (Vector<uint32_t>{1}));
    }

    TEST_F(ItemBoardMoveTest, AViewPublishedWhileTheMotionIsHeldBeginsMovesThatStand) {
        Arrivals arrivals(*_board);
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 1), MakeBoardItem(4, "Pile"_intern, 0)});
        const IntrusivePtr<SceneNode> captured(&ItemNode(2));
        Show({MakeBoardItem(1, "Discard"_intern, 0), MakeBoardItem(2, "Discard"_intern, 1), MakeBoardItem(4, "Pile"_intern, 0)});
        Step(0.25);
        _board->SetMotionHeld(true);

        // 3 comes from the wall, no rule takes 4 from the pile to the side, and 2 leaves
        Show({MakeBoardItem(1, "Discard"_intern, 0), ComingFrom(MakeBoardItem(3, "Hand"_intern, 0), "Wall"_intern), MakeBoardItem(4, "Side"_intern, 0)});

        EXPECT_FALSE(AsksForFrames(0.25));
        ExpectCentre(1, 105.0f, 105.0f);
        ExpectCentre(3, 300.0f, 300.0f);
        ExpectCentre(4, 410.0f, 100.0f);
        EXPECT_FALSE(_board->IsMoving(4));
        EXPECT_TRUE(captured->IsVisible());

        // An item that stands and is sent elsewhere starts again from where it stands
        Show({MakeBoardItem(1, "Hand"_intern, 1), MakeBoardItem(3, "Hand"_intern, 0), MakeBoardItem(4, "Side"_intern, 0)});

        EXPECT_FALSE(AsksForFrames(0.25));
        ExpectCentre(1, 105.0f, 105.0f);
        EXPECT_TRUE(captured->IsVisible());
        EXPECT_TRUE(arrivals.list.empty());

        _board->SetMotionHeld(false);
        Step(0.25);
        ExpectCentre(1, 110.0f, 77.5f);
        Step(0.25);
        ExpectCentre(1, 115.0f, 50.0f);
        ExpectCentre(3, 105.0f, 50.0f);
        EXPECT_FALSE(_board->IsMoving());
        EXPECT_FALSE(captured->IsVisible());
        EXPECT_EQ(arrivals.Keys(), (Vector<uint32_t>{3, 1}));
    }

    TEST_F(ItemBoardMoveTest, FinishMovesAndSleepLandAHeldBoardAndTheHoldStays) {
        Arrivals arrivals(*_board);
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        _board->SetMotionHeld(true);
        Show({MakeBoardItem(1, "Discard"_intern, 0)});

        _board->FinishMoves();

        ExpectCentre(1, 105.0f, 200.0f);
        EXPECT_EQ(arrivals.Keys(), (Vector<uint32_t>{1}));

        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        Step(0.25);
        ExpectCentre(1, 105.0f, 200.0f);
        EXPECT_TRUE(_board->IsMoving(1));

        _board->SetEnabled(false);

        EXPECT_FALSE(_board->IsMoving());
        EXPECT_EQ(arrivals.Keys(), (Vector<uint32_t>{1, 1}));
        _board->SetEnabled(true);
        EXPECT_TRUE(_board->IsMotionHeld());
        ExpectCentre(1, 105.0f, 50.0f);
    }

    TEST_F(ItemBoardMoveTest, AnItemReleasedWhileTheMotionIsHeldStandsWhereItWasDropped) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        _board->SetMotionHeld(true);

        ASSERT_TRUE(_board->GrabItem(1));
        _board->CarryItem(1, {20.0f, 30.0f, 0.0f});
        _board->ReleaseItem(1);

        EXPECT_FALSE(AsksForFrames(0.25));
        ExpectCentre(1, 125.0f, 80.0f);
        EXPECT_TRUE(_board->IsMoving(1));

        _board->SetMotionHeld(false);
        Step(0.25);
        Step(0.25);
        ExpectCentre(1, 115.0f, 65.0f);
    }

    TEST_F(ItemBoardMoveTest, AWarmBoardRunsItsMovesWithoutAllocating) {
        Arrivals arrivals(*_board);
        const BoardView there = MakeBoardView({MakeBoardItem(1, "Discard"_intern, 0)});
        const BoardView back = MakeBoardView({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 0)});
        // One round: an item flies there, over the one that leaves, and back while another one appears
        const auto round = [this, &there, &back, &arrivals] {
            arrivals.list.clear();
            _board->Show(there);
            Step(0.25);
            Draw();
            Step(0.25);
            _board->Show(back);
            Step(0.25);
            Draw();
            Step(0.25);
        };
        _board->Show(back);
        round();
        round();
        ASSERT_EQ(arrivals.list.size(), 2u);
        _renderer->calls.reserve(64);

        ExpectNoAllocations(round);
    }

}  // namespace BECore::Tests
