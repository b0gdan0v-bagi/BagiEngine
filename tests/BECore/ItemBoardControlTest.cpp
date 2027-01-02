// How data reaches a board: a bindings document alone connects a model to it, and the control method `board_state` tells what it shows.

#include "ItemBoardControlTest.h"

#include <BECore/Bindings/BindingsComponent.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/Board/BoardControl.h>
#include <BECore/Board/ItemGesturesComponent.h>
#include <BECore/Format/Format.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Time/Time.h>
#include <Common/ControlTestSupport.h>
#include <Common/LogRecorder.h>
#include <Common/UIInputEvents.h>
#include <Events/InputEvents.h>
#include <Generated/ItemBoardControlTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A card that the state `hovered` shows 2 units higher, and that takes a mark `held`
        constexpr StringView kStateItem = R"(<node name="Card"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/><component type="QuadRendererComponent"/>
  <component type="ItemStatesComponent"><states><state name="hovered" offsetY="-2"/><state name="held"/></states></component>
</components></node>)";

        /// A board twice its size at (1000, 0): a card of slot i of Hand has its centre at (1210 + 20 i, 100), of Discard at (1210 + 20 i, 400). Pile has an area
        constexpr StringView kWiredNodes = R"(<node name="Table"><children><node name="Board"><components>
  <component type="TransformComponent" x="1000" scaleX="2" scaleY="2"/>
  <component type="ItemBoardComponent" prefab="Card"><moves>
    <move from="Hand" to="Discard" duration="0.5" ease="Linear"/>
  </moves></component>
  <component type="ItemGesturesComponent" dragThreshold="4"><rules>
    <rule gesture="Tap" from="Hand" action="board.pick"/>
    <rule gesture="Drag" from="Hand" action="board.play"><to><zone value="Discard"/></to></rule>
  </rules></component>
</components><children>
  <node name="Hand"><components><component type="TransformComponent" x="100" y="50"/><component type="RowZoneComponent"/></components></node>
  <node name="Discard"><components><component type="TransformComponent" x="100" y="200"/><component type="RowZoneComponent" slotWidth="10" slotHeight="20"/></components></node>
  <node name="Pile"><components>
    <component type="TransformComponent" x="100" y="300"/><component type="RectComponent" width="40" height="20" pivotX="0" pivotY="0"/><component type="StackZoneComponent"/>
  </components></node>
</children></node></children></node>
<node name="Logic"><components><component type="BoardModelTestComponent"/><component type="BindingsComponent"/></components></node>)";

        constexpr StringView kDocument = R"(<Bindings>
  <context model="BoardModelTestComponent" board="ItemBoardComponent" gestures="ItemGesturesComponent"/>
  <bindings>
    <binding on="model.published" call="board.Show" args="model.view"/>
    <binding on="board.itemArrived" call="model.Hear" args="'arrived', event.key"/>
    <binding on="gestures.tapped" when="event.action == 'board.pick'" call="model.Hear" args="'tapped', event.key"/>
    <binding on="gestures.lifted" when="event.action == 'board.play'" call="board.SetItemState" args="event.key, 'held', true"/>
    <binding on="gestures.dropped" when="event.action == 'board.play'" call="model.Move" args="event.key, event.targetZone, event.targetIndex"/>
    <binding on="gestures.cancelled" when="event.action == 'board.play'" call="model.Hear" args="'cancelled', event.key"/>
    <binding on="ActionEvent" when="event.action == 'Rush'" call="board.SetDurationScale" args="0.5"/>
    <binding on="ActionEvent" when="event.action == 'Settle'" call="board.FinishMoves"/>
    <binding on="ActionEvent" when="event.action == 'Pause'" call="board.SetMotionHeld" args="true"/>
    <binding on="ActionEvent" when="event.action == 'Resume'" call="board.SetMotionHeld" args="false"/>
  </bindings>
  <machines>
    <machine id="table" initial="dealt"><states>
      <state id="dealt"><enter><action call="board.Show" args="model.view"/></enter></state>
    </states></machine>
  </machines>
</Bindings>)";

    }  // namespace

    class ItemBoardControlTest : public ItemBoardTestBase {
    protected:
        void SetUp() override {
            ASSERT_NO_FATAL_FAILURE(ItemBoardTestBase::SetUp());
            _folder.Write("Card.xml", String(kStateItem));
            _manager->SetActiveScene("Main"_intern);
            EngineEnvironment::UseSceneManager(_manager);
            RegisterBoardControl(_service);
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            ItemBoardTestBase::TearDown();
            CoreManager::GetTime().Reset();
        }

        StringView GetBoardNodes() const override {
            return kWiredNodes;
        }

        void Step(double seconds) {
            CoreManager::GetTime().Advance(seconds);
            Update();
        }

        [[nodiscard]] BoardModelTestComponent& Model() const {
            return Require(Node("Logic").GetComponent<BoardModelTestComponent>());
        }

        void Wire() {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(kDocument));
            const auto linked = ReadBindings(reader, "board.xml");
            ASSERT_TRUE(linked.has_value()) << (linked.has_value() ? "" : linked.error().front().c_str());
            Require(Node("Logic").GetComponent<BindingsComponent>()).Use(*linked);
        }

        static void Press(float x, float y) {
            CoreManager::GetUIInput().DispatchMouseButtonDown(Button(x, y, true));
        }

        static void Release(float x, float y) {
            CoreManager::GetUIInput().DispatchMouseButtonUp(Button(x, y, false));
        }

        static void Drag(float x, float y) {
            CoreManager::GetUIInput().DispatchMouseMotion(Motion(x, y, SDL_BUTTON_LMASK));
        }

        /// The result of `board_state` as it was written
        String State() {
            const ControlReply reply = CallControlText(_service, ++_nextId, "board_state");
            return String(reply.Result().Raw());
        }

        ControlService _service;
        int _nextId = 0;
    };

    TEST_F(ItemBoardControlTest, ABindingsDocumentAloneShowsTheViewOfAModelAndAnswersTheBoard) {
        using Heard = BoardModelTestComponent::Heard;
        Model()._view = MakeBoardView({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)});
        ASSERT_NO_FATAL_FAILURE(Wire());
        LogRecorder log;

        Update();
        Draw();

        ASSERT_EQ(_board->GetItemCount(), 2u) << "the enter action";

        Press(1210.0f, 100.0f);
        Release(1210.0f, 100.0f);

        EXPECT_EQ(Model().heard, (Vector<Heard>{{"tapped"_intern, 1}}));

        Press(1230.0f, 100.0f);
        Drag(1230.0f, 250.0f);
        Release(1230.0f, 250.0f);

        EXPECT_EQ(Model().heard.back(), (Heard{"cancelled"_intern, 2}));

        Model().heard.clear();
        Press(1210.0f, 100.0f);
        Drag(1210.0f, 400.0f);
        EXPECT_NE(State().find(R"("marks":["held"])"), String::npos) << State().c_str();
        Release(1210.0f, 400.0f);

        EXPECT_TRUE(_board->IsMoving(1)) << "the answer of the model flies the card from where it was dropped";

        InputEvents::ActionEvent::Emit("Rush"_intern);
        EXPECT_FLOAT_EQ(_board->GetDurationScale(), 0.5f);

        InputEvents::ActionEvent::Emit("Settle"_intern);

        EXPECT_FALSE(_board->IsMoving());
        EXPECT_EQ(Model().heard, (Vector<Heard>{{"arrived"_intern, 1}}));
        ExpectCentre(1, 1210.0f, 400.0f);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"board.xml"}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

    TEST_F(ItemBoardControlTest, ABindingsDocumentHoldsTheMotionOfTheBoardAndLetsItGo) {
        ASSERT_NO_FATAL_FAILURE(Wire());
        Update();

        InputEvents::ActionEvent::Emit("Pause"_intern);
        EXPECT_TRUE(_board->IsMotionHeld());

        InputEvents::ActionEvent::Emit("Resume"_intern);
        EXPECT_FALSE(_board->IsMotionHeld());
    }

    TEST_F(ItemBoardControlTest, TheStateTellsWhereTheZonesAreAndHowEveryItemShownStands) {
        BoardViewItem raised = MakeBoardItem(1, "Hand"_intern, 0, "A"_intern);
        raised.states.push_back("hovered"_intern);
        const BoardViewItem hidden = MakeBoardItem(2, "Hand"_intern, 1, {}, "Chip"_intern);
        Show({MakeBoardItem(3, "Hand"_intern, 2), hidden, raised});
        _board->SetItemState(1, "held"_intern, true);
        Show({MakeBoardItem(3, "Discard"_intern, 0), hidden, raised});
        Step(0.25);

        const String state = State();

        EXPECT_EQ(state, Format(R"({{"boards":[{{"enabled":true,"items":[{},{},{}],"moving":true,"node":"Table/Board","zones":[{},{},{}]}}]}})",
                                R"({"centre":{"x":1210.0,"y":96.0},"face":"A","grabbed":false,"index":0,"key":1,"marks":["held"],"moving":false,"size":{"height":40.0,"width":20.0},)"
                                R"("states":["hovered"],"visible":true,"zone":"Hand"})",
                                R"({"centre":{"x":1224.0,"y":100.0},"face":"","grabbed":false,"index":1,"key":2,"marks":[],"moving":false,"size":{"height":16.0,"width":16.0},)"
                                R"("states":[],"visible":false,"zone":"Hand"})",
                                R"({"centre":{"x":1230.0,"y":250.0},"face":"","grabbed":false,"index":0,"key":3,"marks":[],"moving":true,"size":{"height":40.0,"width":20.0},)"
                                R"("states":[],"visible":true,"zone":"Discard"})",
                                R"({"items":2,"name":"Hand","node":"Table/Board/Hand"})", R"({"items":1,"name":"Discard","node":"Table/Board/Discard"})",
                                R"({"bounds":{"height":40.0,"width":80.0,"x":1200.0,"y":600.0},"items":0,"name":"Pile","node":"Table/Board/Pile"})"));
        // The centre it reports is where a pointer finds the item, also one that a state lifted
        const auto hit = _board->HitTest(BoardRay::ThroughScenePoint({1210.0f, 96.0f}), 0, [](const BoardHit&) { return true; });
        EXPECT_EQ(Require(hit).key, 1u);
    }

    TEST_F(ItemBoardControlTest, WithoutABoardOrASceneTheStateIsAnEmptyList) {
        Node("Table").RemoveChild(&Node("Board"));
        _board.Reset();
        EXPECT_EQ(State(), R"({"boards":[]})");

        EngineEnvironment::UseSceneManager({});
        EXPECT_EQ(State(), R"({"boards":[]})");
    }

}  // namespace BECore::Tests
