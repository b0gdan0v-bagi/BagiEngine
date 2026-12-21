// Where the target of a step is on the screen (Tutorial/TutorialTarget.h): elements, world nodes and rects of the game over a drawn scene,
// every way a thing is not there, and the rect `tutorial_state` reports as a point to click.

#include <BECore/Control/ControlService.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Tutorial/TutorialControl.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/Tutorial/TutorialTarget.h>
#include <BECore/TutorialTestSupport.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // The view is 400 x 300 units in a 1000 x 600 output: scene units are twice as large on screen and the view starts 100 px from the left
        constexpr float kOutputWidth = 1000.0f;
        constexpr float kOutputHeight = 600.0f;

        // "Panel": a Screen canvas at twice its units, with an element "Burst" in "Plate" and an earlier one in "Other". "Board": a SceneView canvas
        constexpr StringView kScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main" viewWidth="400" viewHeight="300"><nodes>
    <node name="Panel"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ScaleWithScreen" referenceWidth="500" referenceHeight="300">
        <elements>
          <element type="UIElement" name="Other" x="300" y="200" width="100" height="80">
            <children><element type="UIElement" name="Burst" x="0" y="0" width="10" height="10"/></children>
          </element>
          <element type="UIElement" name="Plate" x="10" y="20" width="200" height="100">
            <children>
              <element type="UIElement" name="Burst" x="5" y="5" width="60" height="40" blocksInput="true">
                <components><component type="UIInputClicker" action="TutorialTargetBurst"/></components>
              </element>
              <element type="UIElement" name="Ghost" x="0" y="50" width="20" height="20" visible="false"/>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
    <node name="Board"><components>
      <component type="UICanvasComponent" space="SceneView">
        <elements><element type="UIElement" name="Cell" x="10" y="20" width="30" height="40"/></elements>
      </component>
    </components></node>
    <node name="Sprites"><components/><children>
      <node name="Gem"><components><component type="TransformComponent" x="100" y="50"/><component type="RectComponent" width="40" height="20"/></components></node>
      <node name="TurnedGemWithANameTooLongToBeInline"><components><component type="TransformComponent" x="100" y="50"><rotation x="0" y="0" z="0.70710678" w="0.70710678"/></component><component type="RectComponent" width="40" height="20"/></components></node>
      <node name="Flat"><components><component type="TransformComponent" x="100" y="50"/><component type="RectComponent" width="0" height="20"/></components></node>
      <node name="Bare"><components/></node>
    </children></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr StringView kPressTheBurst = R"(
            <tutorial id="press"><steps>
                <step id="burst" confirm="true" input="Target"><target canvas="Panel" element="Plate/Burst"/></step>
            </steps></tutorial>)";

        TutorialTarget OnCanvas(StringView canvas, StringView element) {
            TutorialTarget target;
            target.canvas = String(canvas);
            target.element = String(element);
            return target;
        }

        TutorialTarget OnNode(StringView node) {
            TutorialTarget target;
            target.node = String(node);
            return target;
        }

        TutorialTarget Named(PoolString rect) {
            TutorialTarget target;
            target.rect = rect;
            return target;
        }

        class TutorialTargetTest : public UISceneFixture {
        protected:
            void SetUp() override {
                UISceneFixture::SetUp();
                _renderer->width = kOutputWidth;
                _renderer->height = kOutputHeight;
                ASSERT_NO_FATAL_FAILURE(LoadScene(kScene));
                Draw();
            }

            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                UISceneFixture::TearDown();
            }

            Scene& Main() const {
                return Require(_manager->GetSceneByName("Main"_intern));
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(Main().GetRootNode(), name));
            }

            Optional<Rect> Find(const TutorialTarget& target) {
                return FindTutorialTargetRect(Main(), target, game, scratch);
            }

            const TutorialLibrary library = RequireTutorials(TutorialDocument(kPressTheBurst));
            ScriptedTutorialGame game{library};
            String scratch;
        };

    }  // namespace

    TEST_F(TutorialTargetTest, AnElementIsFoundInTheOutputPixelsOfItsCanvas) {
        ExpectRect(Require(Find(OnCanvas("Panel", "Plate/Burst"))), 30.0f, 50.0f, 120.0f, 80.0f);
        // A name alone is the first element of that name, depth first
        ExpectRect(Require(Find(OnCanvas("Panel", "Burst"))), 600.0f, 400.0f, 20.0f, 20.0f);
        ExpectRect(Require(Find(OnCanvas("Board", "Cell"))), 120.0f, 40.0f, 60.0f, 80.0f);
    }

    TEST_F(TutorialTargetTest, ANodeIsTheBoxAroundItsTransformUnderTheViewFit) {
        ExpectRect(Require(Find(OnNode("Sprites/Gem"))), 300.0f, 100.0f, 80.0f, 40.0f);
        ExpectRect(Require(Find(OnNode("Sprites/TurnedGemWithANameTooLongToBeInline"))), 320.0f, 80.0f, 40.0f, 80.0f);
    }

    TEST_F(TutorialTargetTest, ANodeScaledIsTheBoxAroundItsCornersAndOneScaledToNothingIsNoTarget) {
        TransformComponent& turned = Require(Node("TurnedGemWithANameTooLongToBeInline").FindTransform());
        turned.SetScale2D({2.0f, 1.0f});
        // 80 x 20 about (120, 60), turned by a quarter
        ExpectRect(Require(Find(OnNode("Sprites/TurnedGemWithANameTooLongToBeInline"))), 320.0f, 40.0f, 40.0f, 160.0f);

        turned.SetScale2D({0.0f, 1.0f});

        EXPECT_FALSE(Find(OnNode("Sprites/TurnedGemWithANameTooLongToBeInline")).has_value());
    }

    TEST_F(TutorialTargetTest, ARectTheGameNamesIsInSceneUnits) {
        game.spot = Rect{10.0f, 20.0f, 30.0f, 40.0f};
        ExpectRect(Require(Find(Named("spot"_intern))), 120.0f, 40.0f, 60.0f, 80.0f);
        // Past the output is still where the thing is
        game.spot = Rect{-100.0f, 290.0f, 30.0f, 40.0f};
        ExpectRect(Require(Find(Named("spot"_intern))), -100.0f, 580.0f, 60.0f, 80.0f);
    }

    TEST_F(TutorialTargetTest, WhatIsNotOnScreenHasNoRect) {
        EXPECT_FALSE(Find(TutorialTarget{}).has_value());
        EXPECT_FALSE(Find(Named("spot"_intern)).has_value()) << "the game says it is not there";
        game.spot = Rect{10.0f, 20.0f, 0.0f, 40.0f};
        EXPECT_FALSE(Find(Named("spot"_intern)).has_value()) << "no area";

        EXPECT_FALSE(Find(OnNode("Sprites/Nothing")).has_value());
        EXPECT_FALSE(Find(OnNode(R"(Sprites\x)")).has_value()) << "a text that is no path";
        EXPECT_FALSE(Find(OnNode("Sprites/Flat")).has_value());
        EXPECT_FALSE(Find(OnNode("Sprites/Bare")).has_value());

        EXPECT_FALSE(Find(OnCanvas("Nothing", "Plate")).has_value());
        EXPECT_FALSE(Find(OnCanvas("Sprites/Gem", "Plate")).has_value()) << "a node with no canvas";
        EXPECT_FALSE(Find(OnCanvas("Panel", "Plate/Ghost")).has_value()) << "a hidden element";
        EXPECT_FALSE(Find(OnCanvas("Panel", "Plate/Other")).has_value()) << "not below the element before it";
        EXPECT_FALSE(Find(OnCanvas("Panel", "Plate//Burst")).has_value());
        EXPECT_FALSE(Find(OnCanvas("Panel", "Plate/")).has_value());
    }

    TEST_F(TutorialTargetTest, ATargetIsNeverInterned) {
        const String name = FreshText("TutorialTargetNobody");
        EXPECT_FALSE(Find(OnCanvas("Panel", name)).has_value());
        EXPECT_FALSE(Find(OnCanvas(name, "Plate")).has_value());
        EXPECT_FALSE(Find(OnNode(name)).has_value());
        EXPECT_FALSE(PoolString::Find(name).has_value());
    }

    TEST_F(TutorialTargetTest, AHiddenNodeHidesItsTargetsAndThoseBelow) {
        Node("Sprites").SetEditorFlags(EditorFlags::Hidden);
        EXPECT_FALSE(Find(OnNode("Sprites/Gem")).has_value()) << "an ancestor is hidden";
        Node("Panel").SetEditorFlags(EditorFlags::Hidden);
        EXPECT_FALSE(Find(OnCanvas("Panel", "Plate")).has_value());
    }

    TEST_F(TutorialTargetTest, ANodeThatIsNotVisibleHidesItsTargetsAndThoseBelow) {
        Node("Sprites").SetVisible(false);
        EXPECT_FALSE(Find(OnNode("Sprites/Gem")).has_value()) << "an ancestor is not visible";
        Node("Panel").SetVisible(false);
        EXPECT_FALSE(Find(OnCanvas("Panel", "Plate")).has_value());
    }

    TEST_F(TutorialTargetTest, AnElementOfACanvasThatIsNotShownHasNoRect) {
        const IntrusivePtr<UICanvasComponent> panel = Canvas("Panel"_intern);
        ASSERT_TRUE(panel);
        panel->_visible = false;
        EXPECT_FALSE(Find(OnCanvas("Panel", "Plate")).has_value());
        panel->_visible = true;
        panel->SetEnabled(false);
        EXPECT_FALSE(Find(OnCanvas("Panel", "Plate")).has_value());

        ASSERT_NO_FATAL_FAILURE(LoadScene(kScene));
        EXPECT_FALSE(Find(OnCanvas("Panel", "Plate")).has_value()) << "a canvas with no layout yet";
    }

    TEST_F(TutorialTargetTest, ALookWithAKeptBufferAllocatesNothing) {
        game.spot = Rect{10.0f, 20.0f, 30.0f, 40.0f};
        const TutorialTarget element = OnCanvas("Panel", "Plate/Burst");
        const TutorialTarget node = OnNode("Sprites/TurnedGemWithANameTooLongToBeInline");
        const TutorialTarget rect = Named("spot"_intern);
        const auto look = [&] {
            EXPECT_TRUE(Find(element).has_value());
            EXPECT_TRUE(Find(node).has_value());
            EXPECT_TRUE(Find(rect).has_value());
        };
        look();
        ExpectNoAllocations(look);
    }

    TEST_F(TutorialTargetTest, AClickAtTheCentreOfTheReportedTargetHitsIt) {
        EngineEnvironment::UseSceneManager(_manager);
        TutorialHub hub;
        ControlService service;
        RegisterTutorialControl(service, hub);
        TutorialProgress progress;
        TutorialRunner runner(library, game, progress, game.strings);
        runner.AttachTo(hub);
        ASSERT_TRUE(runner.Start("press").has_value());
        runner.Update();

        const ControlReply state = CallControlText(service, 1, "tutorial_state");
        const JsonView target = MemberOf(state.Result(), "target");
        const Rect reported{static_cast<float>(NumberOf(target, "x")), static_cast<float>(NumberOf(target, "y")), static_cast<float>(NumberOf(target, "w")), static_cast<float>(NumberOf(target, "h"))};
        ExpectRect(reported, 30.0f, 50.0f, 120.0f, 80.0f);
        const ActionLog actions;
        PressLeftAt(reported.x + reported.w * 0.5f, reported.y + reported.h * 0.5f);
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(reported.x + reported.w * 0.5f, reported.y + reported.h * 0.5f, false));
        ASSERT_EQ(actions.Total(), 1u);
        EXPECT_EQ(actions.All()[0].action, "TutorialTargetBurst"_intern);

        const IntrusivePtr<UICanvasComponent> panel = Canvas("Panel"_intern);
        ASSERT_TRUE(panel);
        panel->_visible = false;
        const ControlReply gone = CallControlText(service, 2, "tutorial_state");
        EXPECT_EQ(StringOf(gone.Result(), "input"), "target");
        EXPECT_EQ(RawOf(gone.Result(), "target"), "") << String(gone.Text()).c_str();
    }

}  // namespace BECore::Tests
