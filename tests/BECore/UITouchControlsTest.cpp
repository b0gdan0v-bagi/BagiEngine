#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/PointerId.h>
#include <BECore/Input/UIInput.h>
#include <BECore/UI/UIControl.h>
#include <BECore/UI/UIEnvironment.h>
#include <BECore/UI/UITouchButtonComponent.h>
#include <BECore/UI/UITouchLookComponent.h>
#include <BECore/UI/UITouchStickComponent.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <Events/InputEvents.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kFirstFinger = kFingerPointerBase;
        constexpr uint32_t kSecondFinger = kFingerPointerBase + 1;
        constexpr float kTolerance = 1e-4f;

        // The stick's centre is (100, 300) and its base has a radius of 50; Jump is (400..500, 250..350); Away has an axis bound to the mouse and an action the map lacks
        constexpr const char* kTouchXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Stick" x="50" y="250" width="100" height="100">
            <components><component type="UITouchStickComponent" axisX="MoveX" axisY="MoveY"/></components>
          </element>
          <element type="UIElement" name="Jump" x="400" y="250" width="100" height="100" color="40,90,60,255">
            <components><component type="UITouchButtonComponent" action="Jump"/></components>
          </element>
          <element type="UIElement" name="Away" x="600" y="250" width="100" height="100">
            <components><component type="UITouchStickComponent" axisX="LookX" axisY="NoSuch"/><component type="UITouchButtonComponent" action="NoSuch"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
  <scene type="Scene" name="Other"/>
</scenes></SceneManager>)";

        // The look area is below the stick (centre (200, 400), radius 50), Jump (550..650, 350..450) and Both (350..450, 150..250), a button that is a look area too
        constexpr const char* kLookXml = R"(
<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Hud"><components>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
    <elements>
      <element type="UIElement" name="Look" x="100" y="100" width="600" height="400">
        <components><component type="UITouchLookComponent" sensitivity="2"/></components>
      </element>
      <element type="UIElement" name="Stick" x="150" y="350" width="100" height="100">
        <components><component type="UITouchStickComponent" axisX="MoveX" axisY="MoveY"/></components>
      </element>
      <element type="UIElement" name="Jump" x="550" y="350" width="100" height="100">
        <components><component type="UITouchButtonComponent" action="Jump"/></components>
      </element>
      <element type="UIElement" name="Both" x="350" y="150" width="100" height="100">
        <components><component type="UITouchButtonComponent" action="Jump"/><component type="UITouchLookComponent"/></components>
      </element>
    </elements>
  </component>
</components></node></nodes></scene></scenes></SceneManager>)";

        constexpr const char* kTouchOnlyLookXml = R"(
<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Hud"><components>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" showOn="Touch">
    <elements>
      <element type="UIElement" name="Look" x="0" y="0" width="400" height="400">
        <components><component type="UITouchLookComponent"/></components>
      </element>
    </elements>
  </component>
</components></node></nodes></scene></scenes></SceneManager>)";

        bool Down(uint32_t which, float x, float y) {
            SDL_MouseButtonEvent event = Button(x, y, true);
            event.which = which;
            return CoreManager::GetUIInput().DispatchMouseButtonDown(event);
        }

        bool Up(uint32_t which, float x, float y) {
            SDL_MouseButtonEvent event = Button(x, y, false);
            event.which = which;
            return CoreManager::GetUIInput().DispatchMouseButtonUp(event);
        }

        bool Move(uint32_t which, float x, float y) {
            SDL_MouseMotionEvent event = Motion(x, y, SDL_BUTTON_LMASK);
            event.which = which;
            return CoreManager::GetUIInput().DispatchMouseMotion(event);
        }

        InputMap& Map() {
            return CoreManager::GetInputMap();
        }

        float MoveX() {
            return Map().GetAxis("MoveX"_intern);
        }

        float MoveY() {
            return Map().GetAxis("MoveY"_intern);
        }

        bool IsJumpDown() {
            return Map().IsDown("Jump"_intern);
        }

        /// What the mouse axes read in the next game frame
        Vec2 Latch() {
            Map().LatchMouseMovement();
            return {Map().GetAxis("LookX"_intern), Map().GetAxis("LookY"_intern)};
        }

        /// Switches the scene from the handler of the action, as a "next level" button does
        class SceneSwitcher : public SubscriptionHolder {
        public:
            explicit SceneSwitcher(SceneManager& manager) : _manager(manager) {
                Subscribe<InputEvents::ActionEvent, &SceneSwitcher::OnAction>(this);
            }

        private:
            void OnAction() {
                _manager.SetActiveScene("Other"_intern);
            }

            SceneManager& _manager;
        };

    }  // namespace

    class UITouchControlsTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            InputActions bindings;
            bindings._actions.resize(1);
            bindings._actions[0]._action = "Jump"_intern;
            bindings._actions[0]._key = "Space";
            bindings._axes.resize(4);
            bindings._axes[0]._axis = "MoveX"_intern;
            bindings._axes[0]._gamepadAxis = "leftx";
            bindings._axes[1]._axis = "MoveY"_intern;
            bindings._axes[1]._gamepadAxis = "lefty";
            bindings._axes[2]._axis = "LookX"_intern;
            bindings._axes[2]._mouse = "x";
            bindings._axes[3]._axis = "LookY"_intern;
            bindings._axes[3]._mouse = "y";
            Map().SetBindings(bindings);
            Latch();  // what an earlier case of the process moved
            LoadScene(kTouchXml);
            Draw();
        }

        void TearDown() override {
            UISceneFixture::TearDown();
            Map().Reload();
        }

        void Draw() {
            _manager->DrawAll();
        }
    };

    class UITouchLookTest : public UITouchControlsTest {
    protected:
        void SetUp() override {
            UITouchControlsTest::SetUp();
            LoadScene(kLookXml);
            Draw();
        }

        void TearDown() override {
            CoreManager::GetUIEnvironment().SetTouchDeviceOverride(std::nullopt);
            UITouchControlsTest::TearDown();
        }
    };

    TEST(UITouchLookGeometryTest, AMovementThatIsNotFiniteIsDropped) {
        constexpr float kInfinity = std::numeric_limits<float>::infinity();
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        EXPECT_EQ(UITouchLookComponent::MovementOf({1.0f, 1.0f}, {2.0f, 2.0f}, kNan), Vec2(0.0f, 0.0f));
        EXPECT_EQ(UITouchLookComponent::MovementOf({0.0f, 0.0f}, {kInfinity, 1.0f}, 1.0f), Vec2(0.0f, 0.0f));
        EXPECT_EQ(UITouchLookComponent::MovementOf({0.0f, 0.0f}, {1.0f, 1.0f}, kInfinity), Vec2(0.0f, 0.0f));
    }

    TEST_F(UITouchLookTest, ThePressMovesNothingAndTheDragAddsUpTimesTheSensitivity) {
        EXPECT_TRUE(Down(kFirstFinger, 300.0f, 200.0f));
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f));
        Move(kFirstFinger, 310.0f, 205.0f);
        Move(kFirstFinger, 330.0f, 215.0f);
        EXPECT_EQ(Latch(), Vec2(60.0f, 30.0f));
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f)) << "a finger that rests turns nothing";
    }

    TEST_F(UITouchLookTest, ANegativeSensitivityInvertsBothDirections) {
        El("Look").GetComponent<UITouchLookComponent>()->sensitivity = -1.0f;
        Down(kFirstFinger, 300.0f, 200.0f);
        Move(kFirstFinger, 310.0f, 180.0f);
        EXPECT_EQ(Latch(), Vec2(-10.0f, 20.0f));
    }

    TEST_F(UITouchLookTest, TheDragGoesOnOutsideTheAreaAndTheNextPressStartsAfresh) {
        Down(kFirstFinger, 300.0f, 200.0f);
        Move(kFirstFinger, 20.0f, 580.0f);
        EXPECT_EQ(Latch(), Vec2(-560.0f, 760.0f));
        Up(kFirstFinger, 20.0f, 580.0f);
        Move(kFirstFinger, 50.0f, 580.0f);
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f)) << "released";

        Down(kFirstFinger, 500.0f, 300.0f);
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f)) << "no jump from where the last drag ended";
    }

    TEST_F(UITouchLookTest, ASecondFingerOnTheAreaTurnsNothing) {
        Down(kFirstFinger, 300.0f, 200.0f);
        EXPECT_TRUE(Down(kSecondFinger, 500.0f, 300.0f));
        Move(kSecondFinger, 600.0f, 300.0f);
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f));
        Up(kSecondFinger, 600.0f, 300.0f);
        Move(kFirstFinger, 310.0f, 200.0f);
        EXPECT_EQ(Latch(), Vec2(20.0f, 0.0f));
    }

    TEST_F(UITouchLookTest, AStickAndAButtonAboveTheAreaKeepTheirFingers) {
        constexpr uint32_t kThirdFinger = kFingerPointerBase + 2;
        Down(kFirstFinger, 240.0f, 400.0f);
        Down(kSecondFinger, 300.0f, 200.0f);
        Down(kThirdFinger, 600.0f, 400.0f);
        EXPECT_NEAR(MoveX(), 0.75f, kTolerance);
        EXPECT_TRUE(IsJumpDown());
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f));

        // Each finger crosses what the others hold
        Move(kFirstFinger, 600.0f, 400.0f);
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f)) << "the stick's finger turns nothing";
        Move(kSecondFinger, 200.0f, 400.0f);
        Move(kSecondFinger, 600.0f, 400.0f);
        EXPECT_EQ(Latch(), Vec2(600.0f, 400.0f));
        Move(kThirdFinger, 300.0f, 200.0f);
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f)) << "the button's finger turns nothing";
        EXPECT_NEAR(MoveX(), 1.0f, kTolerance);
        EXPECT_TRUE(IsJumpDown());

        Up(kFirstFinger, 600.0f, 400.0f);
        Up(kSecondFinger, 600.0f, 400.0f);
        Up(kThirdFinger, 300.0f, 200.0f);
        EXPECT_FALSE(Map().IsAnyHeld());
    }

    TEST_F(UITouchLookTest, AButtonAndALookOnOneElementHoldTheActionAndTurn) {
        Down(kFirstFinger, 400.0f, 200.0f);
        EXPECT_TRUE(IsJumpDown());
        Move(kFirstFinger, 420.0f, 200.0f);
        EXPECT_EQ(Latch(), Vec2(20.0f, 0.0f));
        EXPECT_TRUE(IsJumpDown());
        Up(kFirstFinger, 420.0f, 200.0f);
        EXPECT_FALSE(IsJumpDown());
    }

    TEST_F(UITouchLookTest, ADragThatEndsBeforeItsFrameIsReadWhole) {
        Down(kFirstFinger, 300.0f, 200.0f);
        Move(kFirstFinger, 320.0f, 200.0f);
        Move(kFirstFinger, 325.0f, 210.0f);
        Up(kFirstFinger, 325.0f, 210.0f);
        EXPECT_EQ(Latch(), Vec2(50.0f, 20.0f));
    }

    TEST_F(UITouchLookTest, ATouchCanvasThatDoesNotShowTakesNoDrag) {
        CoreManager::GetUIEnvironment().SetTouchDeviceOverride(false);
        LoadScene(kTouchOnlyLookXml);
        Draw();
        Down(kFirstFinger, 100.0f, 100.0f);
        Move(kFirstFinger, 150.0f, 100.0f);
        Up(kFirstFinger, 150.0f, 100.0f);
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f));

        CoreManager::GetUIEnvironment().SetTouchDeviceOverride(true);
        Draw();
        Down(kFirstFinger, 100.0f, 100.0f);
        Move(kFirstFinger, 150.0f, 100.0f);
        EXPECT_EQ(Latch(), Vec2(50.0f, 0.0f));
    }

    TEST_F(UITouchLookTest, AHeldDragAllocatesNothing) {
        Down(kFirstFinger, 300.0f, 200.0f);
        Move(kFirstFinger, 310.0f, 200.0f);
        Latch();
        ExpectNoAllocations([this] {
            Move(kFirstFinger, 320.0f, 210.0f);
            Latch();
        });
    }

    TEST_F(UITouchLookTest, TheControlApiShowsTheSensitivityAndAClickTurnsNothing) {
        ControlService service;
        RegisterUIControl(service);
        EngineEnvironment::UseSceneManager(_manager);

        const ControlReply tree = CallControlText(service, 1, "ui_tree");
        ASSERT_TRUE(tree.IsOk()) << tree.ErrorMessage().c_str();
        const String text(tree.Text().data(), tree.Text().size());
        EXPECT_NE(text.find(R"("sensitivity":2)"), String::npos) << text.c_str();

        const ControlReply click = CallControlText(service, 2, "ui_click", R"({"name":"Look"})");
        ASSERT_TRUE(click.IsOk()) << click.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(click.Result(), "action"), "");
        EXPECT_EQ(Latch(), Vec2(0.0f, 0.0f));

        EngineEnvironment::UseSceneManager({});
    }

    TEST(UITouchStickGeometryTest, TheOffsetIsInRadiiOfTheBaseAndNoLongerThanOne) {
        const Rect area{0.0f, 0.0f, 200.0f, 100.0f};  // the base is the square 50..150
        EXPECT_EQ(UITouchStickComponent::OffsetAt(area, 100.0f, 50.0f), Vec2(0.0f, 0.0f));
        EXPECT_EQ(UITouchStickComponent::OffsetAt(area, 125.0f, 50.0f), Vec2(0.5f, 0.0f));
        EXPECT_EQ(UITouchStickComponent::OffsetAt(area, 100.0f, 500.0f), Vec2(0.0f, 1.0f));
        const Vec2 corner = UITouchStickComponent::OffsetAt(area, 500.0f, 450.0f);
        EXPECT_NEAR(std::hypot(corner.x, corner.y), 1.0f, kTolerance);
        EXPECT_NEAR(corner.x, corner.y, kTolerance);
        EXPECT_EQ(UITouchStickComponent::OffsetAt({10.0f, 10.0f, 0.0f, 50.0f}, 40.0f, 20.0f), Vec2(0.0f, 0.0f));
    }

    TEST(UITouchStickGeometryTest, TheDeadzoneIsRadialAndTheRestOfTheWayRescaled) {
        EXPECT_EQ(UITouchStickComponent::ApplyDeadzone({0.1f, 0.1f}, 0.2f), Vec2(0.0f, 0.0f));
        const Vec2 half = UITouchStickComponent::ApplyDeadzone({0.6f, 0.0f}, 0.2f);
        EXPECT_NEAR(half.x, 0.5f, kTolerance);
        EXPECT_EQ(half.y, 0.0f);
        const Vec2 full = UITouchStickComponent::ApplyDeadzone({0.0f, -1.0f}, 0.2f);
        EXPECT_NEAR(full.y, -1.0f, kTolerance);
        // Radial: a part of the offset inside the zone counts when the whole is outside it
        EXPECT_GT(UITouchStickComponent::ApplyDeadzone({0.9f, 0.1f}, 0.2f).y, 0.0f);
        EXPECT_EQ(UITouchStickComponent::ApplyDeadzone({1.0f, 0.0f}, 1.0f), Vec2(0.0f, 0.0f));
    }

    TEST(UITouchStickGeometryTest, TheKnobStaysInsideTheBase) {
        const Rect area{0.0f, 0.0f, 100.0f, 100.0f};
        for (const Vec2 offset : {Vec2(1.0f, 0.0f), Vec2(-1.0f, 0.0f), Vec2(0.0f, 1.0f), Vec2(0.0f, -1.0f), Vec2(0.0f, 0.0f)}) {
            EXPECT_TRUE(RectInside(UITouchStickComponent::KnobRect(area, offset), area));
        }
    }

    TEST_F(UITouchControlsTest, AStickFeedsItsAxesUntilItsFingerLifts) {
        EXPECT_TRUE(Down(kFirstFinger, 140.0f, 300.0f));
        EXPECT_NEAR(MoveX(), 0.75f, kTolerance);  // 0.8 of the radius, past the deadzone of 0.2
        EXPECT_NEAR(MoveY(), 0.0f, kTolerance);

        EXPECT_TRUE(Move(kFirstFinger, 100.0f, 900.0f));  // far off the rect
        EXPECT_NEAR(MoveX(), 0.0f, kTolerance);
        EXPECT_NEAR(MoveY(), 1.0f, kTolerance);

        Move(kFirstFinger, 100.0f, 302.0f);  // back to rest inside the deadzone
        EXPECT_EQ(MoveY(), 0.0f);

        Move(kFirstFinger, 50.0f, 300.0f);
        EXPECT_NEAR(MoveX(), -1.0f, kTolerance);
        Up(kFirstFinger, 50.0f, 300.0f);
        EXPECT_EQ(MoveX(), 0.0f);
        EXPECT_FALSE(Map().IsAnyHeld());
    }

    TEST_F(UITouchControlsTest, AButtonHoldsItsActionBesideAStickAndEmitsItOnce) {
        const ActionLog actions;
        Down(kFirstFinger, 140.0f, 300.0f);
        Move(kFirstFinger, 300.0f, 300.0f);
        Down(kSecondFinger, 450.0f, 300.0f);
        EXPECT_TRUE(IsJumpDown());
        EXPECT_NEAR(MoveX(), 1.0f, kTolerance);
        Move(kSecondFinger, 700.0f, 100.0f);  // off the button, still held
        EXPECT_TRUE(IsJumpDown());
        EXPECT_EQ(actions.Count("Jump"), 1u);

        Up(kSecondFinger, 700.0f, 100.0f);
        EXPECT_FALSE(IsJumpDown());
        EXPECT_NEAR(MoveX(), 1.0f, kTolerance) << "the other finger keeps its stick";
        Up(kFirstFinger, 300.0f, 300.0f);
        EXPECT_FALSE(Map().IsAnyHeld());
    }

    TEST_F(UITouchControlsTest, ControlsDestroyedWhileHeldLeaveNothingHeld) {
        Down(kFirstFinger, 140.0f, 300.0f);
        Down(kSecondFinger, 450.0f, 300.0f);
        ASSERT_TRUE(Map().IsAnyHeld());
        _canvas.Reset();
        _manager.Reset();
        EXPECT_FALSE(Map().IsAnyHeld());
    }

    TEST_F(UITouchControlsTest, AComponentTakenOffItsElementWhileHeldReleasesWhatItFed) {
        Down(kFirstFinger, 450.0f, 300.0f);
        ASSERT_TRUE(IsJumpDown());
        El("Jump").components.clear();
        EXPECT_FALSE(IsJumpDown());
    }

    TEST_F(UITouchControlsTest, AButtonThatSwitchesTheSceneLeavesNothingHeldAndItsLateEndTakesNoNewHold) {
        {
            const SceneSwitcher switcher(*_manager);
            Down(kFirstFinger, 450.0f, 300.0f);
        }
        EXPECT_FALSE(IsJumpDown());

        // The same pointer number holds something elsewhere before the old canvas hears of the end of its hold
        _manager->SetActiveScene("Main"_intern);
        Map().SetPointerAction(kFirstFinger, "Jump"_intern, true);
        Draw();
        EXPECT_TRUE(IsJumpDown());
        Map().ReleasePointer(kFirstFinger);
    }

    TEST_F(UITouchControlsTest, AMouseAxisOrAnUnknownNameIsNotFed) {
        Down(kFirstFinger, 700.0f, 300.0f);
        EXPECT_FALSE(Map().IsAnyHeld());
        EXPECT_EQ(Map().GetAxis("LookX"_intern), 0.0f);
        Up(kFirstFinger, 700.0f, 300.0f);
    }

    TEST_F(UITouchControlsTest, TheControlApiShowsTheNamesAndAClickPressesTheButton) {
        ControlService service;
        RegisterUIControl(service);
        EngineEnvironment::UseSceneManager(_manager);
        const ActionLog actions;

        const ControlReply tree = CallControlText(service, 1, "ui_tree");
        ASSERT_TRUE(tree.IsOk()) << tree.ErrorMessage().c_str();
        const String text(tree.Text().data(), tree.Text().size());
        EXPECT_NE(text.find(R"("axisX":"MoveX","axisY":"MoveY")"), String::npos) << text.c_str();
        EXPECT_NE(text.find(R"("action":"Jump")"), String::npos) << text.c_str();

        const ControlReply click = CallControlText(service, 2, "ui_click", R"({"name":"Jump"})");
        ASSERT_TRUE(click.IsOk()) << click.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(click.Result(), "action"), "Jump");
        EXPECT_EQ(actions.Count("Jump"), 1u);
        EXPECT_FALSE(IsJumpDown()) << "the press and the release are one call";

        EngineEnvironment::UseSceneManager({});
    }

}  // namespace BECore::Tests
