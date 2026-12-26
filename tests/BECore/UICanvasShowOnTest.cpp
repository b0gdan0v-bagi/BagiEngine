#include <BECore/Control/ControlService.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/PointerId.h>
#include <BECore/Input/UIInput.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Tutorial/TutorialHost.h>
#include <BECore/Tutorial/TutorialTarget.h>
#include <BECore/UI/UIControl.h>
#include <BECore/UI/UIEnvironment.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <Common/RecordingTextWindow.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kFinger = kFingerPointerBase;

        constexpr const char* kShowOnXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Pad" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" showOn="Touch">
        <elements>
          <element type="UIElement" name="Jump" x="0" y="0" width="100" height="100" color="40,90,60,255">
            <components><component type="UITouchButtonComponent" action="Jump"/></components>
          </element>
        </elements>
      </component>
    </components></node>
    <node name="Hud" layer="5"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Menu" x="200" y="0" width="100" height="100" color="40,90,60,255">
            <components><component type="UIInputClicker" action="Menu"/></components>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        /// A window of a machine that is a touch one by itself
        class TouchWindow : public RecordingTextWindow {
        public:
            bool IsTouchDevice() const override {
                return true;
            }
        };

        /// A target that names a canvas element asks the game nothing
        class SilentTutorialGame : public ITutorialHost {
        public:
            const Context* GetTutorialContext() override {
                return nullptr;
            }
        };

        void Press() {
            SDL_MouseButtonEvent event = Button(50.0f, 50.0f, true);
            event.which = kFinger;
            CoreManager::GetUIInput().DispatchMouseButtonDown(event);
        }

        bool IsJumpDown() {
            return CoreManager::GetInputMap().IsDown("Jump"_intern);
        }

        UIEnvironment& Environment() {
            return CoreManager::GetUIEnvironment();
        }

    }  // namespace

    class UICanvasShowOnTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            Environment().SetFingerSeen(false);  // other cases of the process touch the screen
            InputActions bindings;
            bindings._actions.resize(1);
            bindings._actions[0]._action = "Jump"_intern;
            bindings._actions[0]._key = "Space";
            CoreManager::GetInputMap().SetBindings(bindings);
            LoadScene(kShowOnXml);
            Draw();
        }

        void TearDown() override {
            Environment().SetTouchDeviceOverride(std::nullopt);
            Environment().SetFingerSeen(false);
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetMainWindowManager().SetMainWindow(IntrusivePtr<IMainWindow>());
            UISceneFixture::TearDown();
            CoreManager::GetInputMap().Reload();
        }

        void Draw() {
            _renderer->ClearCalls();
            _manager->DrawAll();
        }
    };

    TEST_F(UICanvasShowOnTest, ATouchCanvasIsAsAHiddenOneOnADesktop) {
        EXPECT_FALSE(_canvas->IsShown());
        EXPECT_FALSE(_canvas->TakesInput());
        Press();
        EXPECT_FALSE(IsJumpDown());

        ControlService service;
        RegisterUIControl(service);
        EngineEnvironment::UseSceneManager(_manager);
        const ControlReply click = CallControlText(service, 1, "ui_click", R"({"name":"Jump"})");
        EXPECT_FALSE(click.IsOk());
        EXPECT_EQ(click.ErrorCode(), "not_clickable");
        EngineEnvironment::UseSceneManager({});

        const IntrusivePtr<UICanvasComponent> hud = Canvas("Hud"_intern);
        ASSERT_TRUE(hud);
        EXPECT_TRUE(hud->IsShown()) << "`Always` is the default";
        EXPECT_TRUE(hud->TakesInput());
    }

    TEST_F(UICanvasShowOnTest, ATouchDeviceShowsItAndLosingThatEndsTheHold) {
        Environment().SetTouchDeviceOverride(true);
        Draw();
        EXPECT_TRUE(_canvas->IsShown());
        Press();
        EXPECT_TRUE(IsJumpDown());

        Environment().SetTouchDeviceOverride(false);
        Draw();
        EXPECT_FALSE(_canvas->IsShown());
        EXPECT_FALSE(IsJumpDown());
    }

    TEST_F(UICanvasShowOnTest, TheLayoutOfAHiddenTouchCanvasIsNoTargetOfAPickOrATutorial) {
        Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
        TutorialTarget target;
        target.canvas = "Pad";
        target.element = "Jump";
        SilentTutorialGame game;
        String scratch;
        Environment().SetTouchDeviceOverride(true);
        Draw();
        EXPECT_NE(ScenePick::PickAt(scene, 50.0f, 50.0f).element, nullptr);
        EXPECT_TRUE(FindTutorialTargetRect(scene, target, game, scratch).has_value());

        Environment().SetTouchDeviceOverride(false);
        Draw();
        ASSERT_TRUE(_canvas->GetLayout().HasLayout());
        EXPECT_EQ(ScenePick::PickAt(scene, 50.0f, 50.0f).node, nullptr);
        EXPECT_FALSE(FindTutorialTargetRect(scene, target, game, scratch).has_value());
    }

    TEST_F(UICanvasShowOnTest, AFingerOnTheWindowOrATouchWindowShowsItWhileNoOverrideSaysOtherwise) {
        Environment().SetFingerSeen(true);
        Draw();
        EXPECT_TRUE(_canvas->IsShown());

        Environment().SetTouchDeviceOverride(false);
        Draw();
        EXPECT_FALSE(_canvas->IsShown()) << "a preview of a device that is not played by touch";

        Environment().SetTouchDeviceOverride(std::nullopt);
        Environment().SetFingerSeen(false);
        CoreManager::GetMainWindowManager().SetMainWindow(New<TouchWindow>());
        Draw();
        EXPECT_TRUE(_canvas->IsShown());
    }

    TEST_F(UICanvasShowOnTest, ItShowsWhileTheScenesAreEdited) {
        CoreManager::GetPlaySession().BeginEditing();
        Draw();
        EXPECT_TRUE(_canvas->IsShown());
    }

}  // namespace BECore::Tests
