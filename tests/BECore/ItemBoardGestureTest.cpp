#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Board/ItemGesturesComponent.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Input/PointerId.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
#include <Events/EventsByName.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A tile that the mark `hovered` shows 2 units higher
        constexpr StringView kCardItem = R"(<node name="Card"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/><component type="QuadRendererComponent"/>
  <component type="ItemStatesComponent"><states><state name="hovered" offsetY="-2"/></states></component>
</components></node>)";

        /**
         * A card of slot i of Hand stands with its centre at (105 + 10 i, 50), of Discard at (105 + 10 i, 200), of Other at (105 + 10 i, 300); a cell
         * of Grid is 10 x 20 from (300, 100). Above covers the top half of the first card of Hand and more, Below lies under everything
         */
        constexpr StringView kGestureBoardNodes = R"(<node name="Below" layer="-5"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="1000" height="1000"/><component type="ClickableComponent" actionName="gesture.below"/>
</components></node>
<node name="Table"><children><node name="Board"><components><component type="TransformComponent"/><component type="ItemBoardComponent" prefab="Card"><moves>
  <move from="Hand" to="Discard" duration="0.5" ease="Linear"/>
  <move from="Hand" to="Hand" duration="0.5" ease="Linear"/>
</moves></component><component type="ItemGesturesComponent" dragThreshold="4"><rules>
  <rule gesture="Tap" from="Hand" action="gesture.pick"/>
  <rule gesture="Tap" from="Grid" action="gesture.cell"/>
  <rule gesture="Drag" from="Hand" action="gesture.play"><to><zone value="Discard"/></to></rule>
  <rule gesture="Hover" from="Hand" state="hovered"/>
</rules></component></components><children>
  <node name="Hand"><components><component type="TransformComponent" x="100" y="50"/><component type="RowZoneComponent"/></components></node>
  <node name="Discard"><components><component type="TransformComponent" x="100" y="200"/><component type="RowZoneComponent"/></components></node>
  <node name="Other"><components><component type="TransformComponent" x="100" y="300"/><component type="RowZoneComponent" slotWidth="10" slotHeight="20"/></components></node>
  <node name="Grid"><components><component type="TransformComponent" x="300" y="100"/><component type="GridZoneComponent" columns="2" rows="2" slotWidth="10" slotHeight="20"/></components></node>
</children></node></children></node>
<node name="Above" layer="5"><components>
  <component type="TransformComponent" x="95" y="30"/><component type="RectComponent" width="8" height="15"/><component type="ClickableComponent" actionName="gesture.above"/>
</components></node>)";

        constexpr StringView kGestureEvents[] = {"tapped", "lifted", "dropped", "cancelled"};

        /// Every event of the gestures, as "event key@zone:index>targetKey@targetZone:targetIndex action"
        struct GestureLog {
            void Listen(ItemGesturesComponent& gestures) {
                for (const StringView name : kGestureEvents) {
                    const auto subscribed = subscriptions.Subscribe(TypedRef::Of(gestures), name, [this, name](const EventView& view) {
                        const ItemGesture gesture = Require(view.As<ItemGesture>());
                        entries.push_back(Format("{} {}@{}:{}>{}@{}:{} {}", name.data(), gesture.key, gesture.zone.CStr(), gesture.index, gesture.targetKey, gesture.targetZone.CStr(),
                                                 gesture.targetIndex, gesture.action.CStr()));
                        if (onEvent) {
                            onEvent(name);
                        }
                    });
                    EXPECT_TRUE(subscribed.has_value()) << name.data();
                }
            }

            Vector<String> entries;
            MoveOnlyFunction<void(StringView)> onEvent;
            EventSubscriptions subscriptions;
        };

    }  // namespace

    class ItemBoardGestureTest : public ItemBoardTestBase {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(ItemBoardTestBase::SetUp());
            _folder.Write("Card.xml", String(kCardItem));
            _gestures = Node("Board").GetComponent<ItemGesturesComponent>();
            ASSERT_NE(_gestures, nullptr);
            _log.emplace().Listen(*_gestures);
            Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)});
            Draw();
        }

        void TearDown() override {
            _log.reset();
            _gestures.Reset();
            ItemBoardTestBase::TearDown();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
        }

        StringView GetBoardNodes() const override {
            return kGestureBoardNodes;
        }

        static bool Press(float x, float y, uint32_t which = 0, uint8_t button = SDL_BUTTON_LEFT) {
            SDL_MouseButtonEvent event = Button(x, y, true, button);
            event.which = which;
            return CoreManager::GetUIInput().DispatchMouseButtonDown(event);
        }

        static bool Release(float x, float y, uint32_t which = 0, uint8_t button = SDL_BUTTON_LEFT) {
            SDL_MouseButtonEvent event = Button(x, y, false, button);
            event.which = which;
            return CoreManager::GetUIInput().DispatchMouseButtonUp(event);
        }

        static void Drag(float x, float y) {
            CoreManager::GetUIInput().DispatchMouseMotion(Motion(x, y, SDL_BUTTON_LMASK));
        }

        static void Hover(float x, float y, uint32_t which = 0) {
            SDL_MouseMotionEvent event = Motion(x, y);
            event.which = which;
            CoreManager::GetUIInput().DispatchMouseMotion(event);
        }

        static void Click(float x, float y) {
            Press(x, y);
            Release(x, y);
        }

        void Step(double seconds) {
            CoreManager::GetTime().Advance(seconds);
            Update();
        }

        [[nodiscard]] const Vector<String>& Entries() const {
            return _log->entries;
        }

        /// A drag of the card 1 that is under way, the pointer at (105, 80)
        void BeginDragOfTheFirstCard() {
            Press(105.0f, 50.0f);
            Drag(105.0f, 80.0f);
            ASSERT_TRUE(_board->IsGrabbed(1));
        }

        void RemoveBoardWhen(StringView event) {
            _log->onEvent = [this, event](StringView name) {
                if (name == event) {
                    SceneNode& node = Node("Board");
                    Require(node.GetParent()).RemoveChild(&node);
                }
            };
        }

        IntrusivePtr<ItemGesturesComponent> _gestures;
        Optional<GestureLog> _log;
    };

    TEST_F(ItemBoardGestureTest, ATapOnAnItemOrAnEmptySlotIsReportedAndEmitsTheActionOfItsRule) {
        const ActionLog actions;
        EXPECT_TRUE(CoreManager::GetActionsLibrary().Contains("gesture.play"_intern));

        Click(105.0f, 55.0f);
        EXPECT_EQ(actions.LastNode(), Node("Board").GetNodeId());
        Click(305.0f, 110.0f);

        EXPECT_EQ(Entries(), (Vector<String>{"tapped 1@Hand:0>0@:-1 gesture.pick", "tapped 0@Grid:0>0@:-1 gesture.cell"}));
        EXPECT_EQ(actions.Count("gesture.pick"), 1u);
        EXPECT_EQ(actions.Count("gesture.cell"), 1u);

        // A release on something else, and a button that is not the left one, which goes to what is below
        Press(105.0f, 55.0f);
        Release(115.0f, 55.0f);
        Press(305.0f, 110.0f, 0, SDL_BUTTON_RIGHT);
        Release(305.0f, 110.0f, 0, SDL_BUTTON_RIGHT);
        EXPECT_EQ(actions.Count("gesture.below"), 1u);
        EXPECT_EQ(Entries().size(), 2u);
    }

    TEST_F(ItemBoardGestureTest, APressThatStaysWithinTheThresholdIsATapAndOneThatPassedItIsNone) {
        Press(105.0f, 55.0f);
        Drag(105.0f, 58.0f);
        EXPECT_FALSE(_board->IsGrabbed(1));
        Release(105.0f, 58.0f);
        EXPECT_EQ(Entries(), (Vector<String>{"tapped 1@Hand:0>0@:-1 gesture.pick"}));

        // No drag rule for the grid, and back where it began
        Press(305.0f, 110.0f);
        Drag(305.0f, 118.0f);
        Drag(305.0f, 110.0f);
        Release(305.0f, 110.0f);
        EXPECT_EQ(Entries().size(), 1u);
    }

    TEST_F(ItemBoardGestureTest, ADraggedItemFollowsThePointerAndIsDroppedOnAnAllowedZone) {
        const ActionLog actions;
        ASSERT_NO_FATAL_FAILURE(BeginDragOfTheFirstCard());
        ExpectCentre(1, 105.0f, 80.0f);
        EXPECT_EQ(actions.Total(), 0u);

        Drag(105.0f, 200.0f);
        ExpectCentre(1, 105.0f, 200.0f);
        Release(105.0f, 200.0f);

        EXPECT_EQ(Entries(), (Vector<String>{"lifted 1@Hand:0>0@:-1 gesture.play", "dropped 1@Hand:0>0@Discard:0 gesture.play"}));
        EXPECT_EQ(actions.Count("gesture.play"), 1u);
        EXPECT_EQ(actions.LastNode(), Node("Board").GetNodeId());
        // Nobody published a view: the item goes back by the rule of its zone
        EXPECT_FALSE(_board->IsGrabbed(1));
        EXPECT_TRUE(_board->IsMoving(1));
    }

    TEST_F(ItemBoardGestureTest, ADropOnAZoneTheRuleLeavesOutIsCancelledAndOneOnAnItemNamesIt) {
        const ActionLog actions;
        ASSERT_NO_FATAL_FAILURE(BeginDragOfTheFirstCard());
        Release(105.0f, 300.0f);

        EXPECT_EQ(Entries().back(), "cancelled 1@Hand:0>0@:-1 gesture.play");
        EXPECT_EQ(actions.Total(), 0u);
        EXPECT_FALSE(_board->IsGrabbed(1));
        _board->FinishMoves();
        ExpectCentre(1, 105.0f, 50.0f);

        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(3, "Discard"_intern, 0)});
        Draw();
        ASSERT_NO_FATAL_FAILURE(BeginDragOfTheFirstCard());
        Release(105.0f, 200.0f);
        EXPECT_EQ(Entries().back(), "dropped 1@Hand:0>3@Discard:0 gesture.play");
    }

    TEST_F(ItemBoardGestureTest, AViewPublishedFromTheDropMovesTheItemFromWhereItWasDropped) {
        _log->onEvent = [this](StringView name) {
            if (name == "dropped") {
                EXPECT_TRUE(_board->IsGrabbed(1));
                Show({MakeBoardItem(1, "Discard"_intern, 0)});
            }
        };
        ASSERT_NO_FATAL_FAILURE(BeginDragOfTheFirstCard());

        Release(105.0f, 190.0f);

        EXPECT_FALSE(_board->IsGrabbed(1));
        ExpectCentre(1, 105.0f, 190.0f);
        Step(0.25);
        ExpectCentre(1, 105.0f, 195.0f);
    }

    TEST_F(ItemBoardGestureTest, ADragWhoseItemAViewTakesOrTheBoardRefusesIsCancelledOnce) {
        ASSERT_NO_FATAL_FAILURE(BeginDragOfTheFirstCard());
        Show({MakeBoardItem(1, "Discard"_intern, 0)});
        Step(0.0);
        Drag(105.0f, 120.0f);
        Release(105.0f, 200.0f);
        EXPECT_EQ(Entries(), (Vector<String>{"lifted 1@Hand:0>0@:-1 gesture.play", "cancelled 1@Hand:0>0@:-1 gesture.play"}));

        // A face-down chip cannot be seen, though its slot names it
        _board->FinishMoves();
        Show({MakeBoardItem(4, "Hand"_intern, 0, {}, "Chip"_intern)});
        Draw();
        Press(104.0f, 50.0f);
        Drag(104.0f, 90.0f);
        Release(104.0f, 200.0f);
        EXPECT_EQ(Entries().size(), 3u);
        EXPECT_EQ(Entries().back(), "cancelled 4@Hand:0>0@:-1 gesture.play");
    }

    TEST_F(ItemBoardGestureTest, AHoverMarksTheItemUnderThePointerUntilItLeaves) {
        Hover(105.0f, 55.0f);
        ExpectCentre(1, 105.0f, 48.0f);
        Hover(115.0f, 55.0f);
        ExpectCentre(1, 105.0f, 50.0f);
        ExpectCentre(2, 115.0f, 48.0f);
        Hover(500.0f, 500.0f);
        ExpectCentre(2, 115.0f, 50.0f);

        // A finger hovers over nothing, and its tap counts all the same
        Hover(105.0f, 55.0f, SDL_TOUCH_MOUSEID);
        ExpectCentre(1, 105.0f, 50.0f);
        Press(105.0f, 55.0f, SDL_TOUCH_MOUSEID);
        Release(105.0f, 55.0f, SDL_TOUCH_MOUSEID);
        EXPECT_EQ(Entries(), (Vector<String>{"tapped 1@Hand:0>0@:-1 gesture.pick"}));

        // A drag takes the mark away
        Hover(105.0f, 55.0f);
        ASSERT_NO_FATAL_FAILURE(BeginDragOfTheFirstCard());
        ExpectCentre(1, 105.0f, 80.0f);
    }

    TEST_F(ItemBoardGestureTest, ATargetDrawnAboveTakesThePressAndAPointNoRuleCoversGoesBelow) {
        const ActionLog actions;

        Click(100.0f, 42.0f);
        EXPECT_EQ(actions.Count("gesture.above"), 1u);
        EXPECT_TRUE(Entries().empty());

        // A slot of a zone with no rule
        Click(105.0f, 300.0f);
        EXPECT_EQ(actions.Count("gesture.below"), 1u);

        Click(105.0f, 55.0f);
        EXPECT_EQ(actions.Count("gesture.below"), 1u);
        EXPECT_EQ(Entries().size(), 1u);
    }

    TEST_F(ItemBoardGestureTest, AnotherPointerTakesNothingWhileOneIsPressing) {
        Press(105.0f, 55.0f);

        Press(115.0f, 55.0f, SDL_TOUCH_MOUSEID);
        Release(115.0f, 55.0f, SDL_TOUCH_MOUSEID);
        EXPECT_TRUE(Entries().empty());

        Release(105.0f, 55.0f);
        EXPECT_EQ(Entries(), (Vector<String>{"tapped 1@Hand:0>0@:-1 gesture.pick"}));
    }

    TEST_F(ItemBoardGestureTest, FallingAsleepCancelsWhatIsUnderWay) {
        Hover(115.0f, 55.0f);
        ASSERT_NO_FATAL_FAILURE(BeginDragOfTheFirstCard());

        _gestures->SetEnabled(false);

        EXPECT_FALSE(_board->IsGrabbed(1));
        EXPECT_EQ(Entries().back(), "cancelled 1@Hand:0>0@:-1 gesture.play");
        _board->FinishMoves();
        ExpectCentre(2, 115.0f, 50.0f);
        _gestures->SetEnabled(true);
        Release(105.0f, 200.0f);
        EXPECT_EQ(Entries().size(), 2u);

        Hover(115.0f, 55.0f);
        ExpectCentre(2, 115.0f, 48.0f);
        _gestures->SetEnabled(false);
        ExpectCentre(2, 115.0f, 50.0f);
    }

    TEST_F(ItemBoardGestureTest, AWriteOfTheRulesCancelsWhatIsUnderWay) {
        Hover(115.0f, 55.0f);
        ASSERT_NO_FATAL_FAILURE(BeginDragOfTheFirstCard());

        ASSERT_TRUE(SetProperty(TypedRef::Of(*_gestures), "rules[0].action", PropertyValue(String("gesture.other")), {.allowInterning = true}).has_value());
        _gestures->OnPropertyWritten("rules");

        EXPECT_FALSE(_board->IsGrabbed(1));
        EXPECT_EQ(Entries().back(), "cancelled 1@Hand:0>0@:-1 gesture.play");
        EXPECT_TRUE(CoreManager::GetActionsLibrary().Contains("gesture.other"_intern));
        _board->FinishMoves();
        ExpectCentre(2, 115.0f, 50.0f);
    }

    TEST_F(ItemBoardGestureTest, APressTheDispatcherLostIsCancelledAtTheNextUpdate) {
        ASSERT_NO_FATAL_FAILURE(BeginDragOfTheFirstCard());

        // The draw order moves, so the target registers anew
        Node("Board").SetLayer(10);
        Draw();
        Step(0.0);

        EXPECT_FALSE(_board->IsGrabbed(1));
        EXPECT_EQ(Entries().back(), "cancelled 1@Hand:0>0@:-1 gesture.play");
    }

    TEST_F(ItemBoardGestureTest, AListenerOfATapMayRemoveTheBoard) {
        RemoveBoardWhen("tapped");
        _gestures.Reset();
        Click(105.0f, 55.0f);
        Click(105.0f, 55.0f);
        Update();
        EXPECT_EQ(Entries().size(), 1u);
    }

    TEST_F(ItemBoardGestureTest, AListenerOfALiftMayRemoveTheBoard) {
        RemoveBoardWhen("lifted");
        _gestures.Reset();
        Press(105.0f, 55.0f);
        Drag(105.0f, 80.0f);
        Drag(105.0f, 90.0f);
        Release(105.0f, 200.0f);
        Update();
        EXPECT_EQ(Entries().size(), 1u);
    }

    TEST_F(ItemBoardGestureTest, AListenerOfACancelMayRemoveTheBoard) {
        RemoveBoardWhen("cancelled");
        _gestures.Reset();
        Press(105.0f, 55.0f);
        Drag(105.0f, 80.0f);
        Release(105.0f, 300.0f);
        Update();
        EXPECT_EQ(Entries().size(), 2u);
    }

    TEST_F(ItemBoardGestureTest, AListenerOfADropMayRemoveTheBoard) {
        const ActionLog actions;
        RemoveBoardWhen("dropped");
        _gestures.Reset();
        Press(105.0f, 55.0f);
        Drag(105.0f, 80.0f);
        Release(105.0f, 200.0f);
        Update();
        EXPECT_EQ(Entries().size(), 2u);
        EXPECT_EQ(actions.Count("gesture.play"), 1u);
    }

    TEST_F(ItemBoardGestureTest, WarmFramesOfHoverAndDragAllocateNothing) {
        const auto frames = [this] {
            for (int frame = 0; frame < 4; ++frame) {
                Hover(105.0f, 55.0f);
                Step(0.125);
                Draw();
                Hover(115.0f, 55.0f);
                Step(0.125);
                Draw();
            }
        };
        const auto drags = [this] {
            for (int frame = 0; frame < 4; ++frame) {
                Drag(105.0f, 100.0f + static_cast<float>(frame));
                Step(0.125);
                Draw();
                Drag(105.0f, 200.0f);
                Step(0.125);
                Draw();
            }
        };
        frames();
        frames();
        _renderer->calls.reserve(64);
        ExpectNoAllocations(frames);

        Press(105.0f, 55.0f);
        drags();
        ASSERT_TRUE(_board->IsGrabbed(1));
        drags();
        ExpectNoAllocations(drags);
    }

}  // namespace BECore::Tests
