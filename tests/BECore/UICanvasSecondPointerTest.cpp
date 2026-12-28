#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputActions.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Input/PointerId.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIScrollView.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <Common/Printers.h>
#include <Common/UIInputEvents.h>
#include <Common/UITestSupport.h>
#include <Events/SDLEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kOwner = kFingerPointerBase;
        constexpr uint32_t kSecond = kFingerPointerBase + 1;
        constexpr uint32_t kThird = kFingerPointerBase + 2;

        CORE_ENUM(Target, uint8_t, Held, Button, Slider, Toggle, TextField, ScrollView)
        CORE_ENUM(Goes, uint8_t, Stays, ElementHidden, AncestorHidden, NodeHidden, ParentNodeHidden, CanvasHidden, Disabled)

        // The target is at (0, 0) 200x100 in a box, Other is at (400, 0), nothing is at (600, 400). The target's XML goes between the two parts
        constexpr const char* kSceneHead = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Parent"><children><node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UIElement" name="Box" x="0" y="0" width="200" height="100">
            <children>)";

        constexpr const char* kSceneTail = R"(</children>
          </element>
          <element type="UIElement" name="Other" x="400" y="0" width="100" height="100">
            <components><component type="UIInputClicker" action="Other"/></components>
          </element>
        </elements>
      </component>
    </components></node></children></node>
  </nodes></scene>
</scenes></SceneManager>)";

        [[nodiscard]] const char* TargetXml(Target target) {
            switch (target) {
                case Target::Held:
                    return R"(<element type="UIElement" name="Target" width="200" height="100"><components><component type="UITouchButtonComponent" action="Target"/></components></element>)";
                case Target::Button:
                    return R"(<element type="UIElement" name="Target" width="200" height="100"><components><component type="UIInputClicker" action="Target"/></components></element>)";
                case Target::Slider:
                    return R"(<element type="UIElement" name="Target" width="200" height="100"><components>
                        <component type="UIInputClicker" stateLook="false"/>
                        <component type="UISliderComponent" bind="secondPointerVolume" action="Target" minValue="0" maxValue="100" step="1"/></components></element>)";
                case Target::Toggle:
                    return R"(<element type="UIElement" name="Target" width="200" height="100"><components>
                        <component type="UIInputClicker"/><component type="UIToggleComponent" bind="secondPointerToggle" action="Target"/></components></element>)";
                case Target::TextField:
                    return R"(<element type="UIElement" name="Target" width="200" height="100"><components>
                        <component type="UITextFieldComponent" bind="secondPointerText" action="Target"/></components></element>)";
                case Target::ScrollView:
                    return R"(<element type="UIScrollView" name="Target" width="200" height="100"><children><element type="UIElement" width="200" height="1000"/></children></element>)";
            }
            return "";
        }

        class GameRecorder : public SubscriptionHolder {
        public:
            GameRecorder() {
                Subscribe<SDLEvents::MouseButtonDownEvent, &GameRecorder::OnDown>(this);
                Subscribe<SDLEvents::MouseMotionEvent, &GameRecorder::OnMotion>(this);
                Subscribe<SDLEvents::MouseButtonUpEvent, &GameRecorder::OnUp>(this);
            }

            /// What the game got of the pointer @p which since the last call: `d` down, `m` motion, `u` up
            [[nodiscard]] String Take(uint32_t which) {
                String letters;
                for (const auto& [pointer, letter] : _events) {
                    if (pointer == which) {
                        letters += letter;
                    }
                }
                _events.clear();
                return letters;
            }

        private:
            void OnDown(const SDLEvents::MouseButtonDownEvent& event) {
                _events.push_back({event.button.which, 'd'});
            }
            void OnMotion(const SDLEvents::MouseMotionEvent& event) {
                _events.push_back({event.motion.which, 'm'});
            }
            void OnUp(const SDLEvents::MouseButtonUpEvent& event) {
                _events.push_back({event.button.which, 'u'});
            }

            Vector<Pair<uint32_t, char>> _events;
        };

        void Move(uint32_t which, Pair<float, float> to, SDL_MouseButtonFlags held = SDL_BUTTON_LMASK) {
            SDL_MouseMotionEvent event = Motion(to.first, to.second, held);
            event.which = which;
            CoreManager::GetUIInput().DispatchMouseMotion(event);
        }

        /// A finger as the window delivers it: the arrival, then the press
        void Touch(uint32_t which, Pair<float, float> at) {
            Move(which, at, 0);
            SDL_MouseButtonEvent event = Button(at.first, at.second, true);
            event.which = which;
            CoreManager::GetUIInput().DispatchMouseButtonDown(event);
        }

        void Lift(uint32_t which, Pair<float, float> at) {
            SDL_MouseButtonEvent event = Button(at.first, at.second, false);
            event.which = which;
            CoreManager::GetUIInput().DispatchMouseButtonUp(event);
            CoreManager::GetUIInput().EndHover(which);
        }

        constexpr Pair<float, float> kGame{600.0f, 400.0f};
        constexpr Pair<float, float> kGameFurther{610.0f, 400.0f};
        constexpr Pair<float, float> kOther{450.0f, 50.0f};
        constexpr Pair<float, float> kOtherFurther{460.0f, 50.0f};

    }  // namespace

    class UICanvasSecondPointerTest : public UISceneFixture, public ::testing::WithParamInterface<Tuple<Target, Goes>> {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            // The map holds and emits only an action it knows
            InputActions bindings;
            bindings._actions.resize(1);
            bindings._actions[0]._action = "Target"_intern;
            bindings._actions[0]._key = "Space";
            CoreManager::GetInputMap().SetBindings(bindings);
            const String xml = Format("{}{}{}", kSceneHead, TargetXml(GetTarget()), kSceneTail);
            ASSERT_NO_FATAL_FAILURE(LoadScene(xml));
            Scene* main = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(main, nullptr);
            _parent = main->GetRootNode().GetChildren().front();
            _canvas = _parent->GetChildren().front()->GetComponent<UICanvasComponent>();
            ASSERT_TRUE(_canvas);
            Draw();
        }

        void TearDown() override {
            CoreManager::GetUIInput().GetTextInput().Blur();
            CoreManager::GetInputMap().Reload();
            _parent.Reset();
            UISceneFixture::TearDown();
        }

        [[nodiscard]] static Target GetTarget() {
            return std::get<0>(GetParam());
        }

        [[nodiscard]] static Goes GetGoes() {
            return std::get<1>(GetParam());
        }

        /// Where the owner's finger goes down and where it drags to: a scroll view scrolls up, everything else is dragged to the right
        [[nodiscard]] static Pair<float, float> Start() {
            return GetTarget() == Target::ScrollView ? Pair<float, float>{50.0f, 80.0f} : Pair<float, float>{50.0f, 50.0f};
        }
        [[nodiscard]] static Pair<float, float> End() {
            return GetTarget() == Target::ScrollView ? Pair<float, float>{50.0f, 20.0f} : Pair<float, float>{150.0f, 50.0f};
        }

        [[nodiscard]] static bool CanvasGoes() {
            const Goes goes = GetGoes();
            return goes == Goes::NodeHidden || goes == Goes::ParentNodeHidden || goes == Goes::CanvasHidden;
        }

        [[nodiscard]] float Offset() const {
            const UIScrollView* view = El("Target").AsScrollView();
            return view ? view->GetOffset() : 0.0f;
        }

        [[nodiscard]] bool IsEdited() const {
            const auto* field = El("Target").GetComponent<UITextFieldComponent>();
            return field && field->IsEdited();
        }

        /// Everything a pointer can change of the target
        [[nodiscard]] String Snapshot(const ActionLog& log) const {
            const UIElement& target = El("Target");
            return Format("pressed={} held={} offset={} edited={} actions={} [{}]", target.pressed, target.held, Offset(), IsEdited(), log.Count("Target"), log.Values("Target"));
        }

        /// The second finger presses, moves and lifts over the game and over Other, and drags the game across the target. The game gets exactly what is over no canvas, and the target is as it was
        void SecondPointer(const ActionLog& log, GameRecorder& game, bool gone) {
            const bool canvasGone = gone && CanvasGoes();
            const String before = Snapshot(log);
            static_cast<void>(game.Take(kSecond));

            Touch(kSecond, kGame);
            Move(kSecond, kGameFurther);
            Lift(kSecond, kGameFurther);
            EXPECT_EQ(game.Take(kSecond), "mdmu") << "over the game";

            Touch(kSecond, kOther);
            Move(kSecond, kOtherFurther);
            Lift(kSecond, kOtherFurther);
            EXPECT_EQ(game.Take(kSecond), canvasGone ? "mdmu" : "") << "over another element";

            Touch(kSecond, kGame);
            Move(kSecond, Start());
            Move(kSecond, kGame);
            Lift(kSecond, kGame);
            EXPECT_EQ(game.Take(kSecond), "mdmmu") << "a drag of the game across the target";

            EXPECT_EQ(Snapshot(log), before);
        }

        void Go(bool gone) {
            switch (GetGoes()) {
                case Goes::Stays:
                    break;
                case Goes::ElementHidden:
                    _canvas->SetElementVisible("Target"_intern, !gone);
                    break;
                case Goes::AncestorHidden:
                    _canvas->SetElementVisible("Box"_intern, !gone);
                    break;
                case Goes::NodeHidden:
                    _canvas->GetNode().SetVisible(!gone);
                    break;
                case Goes::ParentNodeHidden:
                    _parent->SetVisible(!gone);
                    break;
                case Goes::CanvasHidden:
                    _canvas->_visible = !gone;
                    break;
                case Goes::Disabled:
                    El("Target").groupDisabled = gone;
                    break;
            }
            // A frame: a hidden node is not drawn, so the update is what tells its canvas
            _manager->GetSceneByName("Main"_intern)->Update();
            Draw();
        }

        IntrusivePtr<SceneNode> _parent;
    };

    TEST_P(UICanvasSecondPointerTest, OnlyTheOwnerChangesTheTarget) {
        const Target target = GetTarget();
        const bool stays = GetGoes() == Goes::Stays;
        ActionLog log;
        GameRecorder game;

        Touch(kOwner, Start());
        {
            SCOPED_TRACE("while the owner presses");
            SecondPointer(log, game, false);
            // Only a held control leaves the canvas's one press free for another finger
            EXPECT_EQ(log.Count("Other"), target == Target::Held ? 1u : 0u);
        }
        Move(kOwner, End());
        if (target == Target::ScrollView) {
            EXPECT_GT(Offset(), 0.0f) << "the owner's drag scrolls";
        }

        if (!stays) {
            Go(true);
        }
        const size_t actions = log.Count("Target");
        const float offset = Offset();
        {
            SCOPED_TRACE("after the target goes");
            SecondPointer(log, game, !stays);
        }
        Move(kOwner, Start());
        Move(kOwner, End());
        Lift(kOwner, End());
        // A target that stayed has no owner now, and a press elsewhere is free to take a text focus away
        if (!stays) {
            SCOPED_TRACE("after the owner lifts");
            SecondPointer(log, game, true);
        }
        EXPECT_FALSE(El("Target").pressed);
        EXPECT_FALSE(El("Target").held);

        if (stays) {
            const bool clicks = target == Target::Button || target == Target::Toggle;
            EXPECT_EQ(log.Count("Target"), actions + (clicks ? 1u : 0u) + (target == Target::Slider ? 2u : 0u));
            EXPECT_EQ(IsEdited(), target == Target::TextField);
        } else {
            EXPECT_EQ(log.Count("Target"), actions);
            EXPECT_EQ(Offset(), offset);
            EXPECT_FALSE(IsEdited());
            Go(false);
        }

        const size_t before = log.Count("Target");
        const float offsetBefore = Offset();
        static_cast<void>(game.Take(kThird));
        Touch(kThird, Start());
        Move(kThird, End());
        Lift(kThird, End());
        EXPECT_EQ(game.Take(kThird), "") << "a new press is the target's";
        if (target == Target::ScrollView) {
            EXPECT_NE(Offset(), offsetBefore);
        } else if (target == Target::TextField) {
            EXPECT_TRUE(IsEdited());
        } else {
            EXPECT_GT(log.Count("Target"), before);
        }
    }

    INSTANTIATE_TEST_SUITE_P(Targets, UICanvasSecondPointerTest,
                             ::testing::Combine(::testing::Values(Target::Held, Target::Button, Target::Slider, Target::Toggle, Target::TextField, Target::ScrollView),
                                                ::testing::Values(Goes::Stays, Goes::ElementHidden, Goes::AncestorHidden, Goes::NodeHidden, Goes::ParentNodeHidden, Goes::CanvasHidden,
                                                                  Goes::Disabled)),
                             [](const ::testing::TestParamInfo<Tuple<Target, Goes>>& info) {
                                 const String name = Format("{}{}", EnumUtils<Target>::ToString(std::get<0>(info.param)), EnumUtils<Goes>::ToString(std::get<1>(info.param)));
                                 return std::string(name.c_str());  //-NoStd: gtest names a case with std::string
                             });

}  // namespace BECore::Tests
