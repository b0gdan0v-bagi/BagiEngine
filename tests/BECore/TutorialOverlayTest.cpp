// The screen over a tutorial (Tutorial/TutorialOverlayComponent.h, assets/ui/tutorial.ui.xml): a scene with the overlay on a top layer drives the
// runner attached to the engine, shows dim, frame, arrow and plate, answers its actions and keeps the input of a step on its target.

#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/Tutorial/TutorialOverlayComponent.h>
#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/TutorialTestSupport.h>
#include <BECore/UI/UIControl.h>
#include <BECore/UI/UIDocument.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/FrameLoopHarness.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIInputEvents.h>
#include <Common/UIScreenTestSupport.h>
#include <Common/UITestSupport.h>
#include <Events/InputEvents.h>
#include <Events/SDLEvents.h>
#include <Events/SubscriptionHolder.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kOutputWidth = 1280.0f;
        constexpr float kOutputHeight = 720.0f;
        constexpr StringView kScreenFile = "assets/ui/tutorial.ui.xml";
        // The fill of the plate in that file
        constexpr int kPlateRed = 24;
        constexpr int kPlateGreen = 28;
        constexpr int kPlateBlue = 40;

        // Points of the output: the two buttons of `Panel`, the node `Gem` and, for either target, a spot with nothing on it
        constexpr Vec2 kOnBurst{160.0f, 130.0f};
        constexpr Vec2 kOnOther{660.0f, 130.0f};
        constexpr Vec2 kOnGem{920.0f, 220.0f};
        constexpr Vec2 kBareRight{1000.0f, 600.0f};
        constexpr Vec2 kBareLeft{100.0f, 600.0f};
        // Where the plate goes for a step that points at `Gem`, in scene units
        constexpr Rect kUnderTheGem{600.0f, 260.0f, 640.0f, 100.0f};

        // The overlay on a top layer; under it a button "Burst", another one "Other" and a world node "Gem"
        constexpr StringView kScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Tutorial" layer="100"><components>
      <component type="TutorialOverlayComponent"/>
      <component type="UICanvasComponent" source="assets/ui/tutorial.ui.xml" scaleMode="ScaleWithScreen" referenceWidth="1280" referenceHeight="720" minScale="0.7" useSafeArea="true" visible="false"/>
    </components></node>
    <node name="Panel"><components>
      <component type="UICanvasComponent">
        <elements>
          <element type="UIElement" name="Burst" x="100" y="100" width="120" height="60">
            <components><component type="UIInputClicker" action="TutorialOverlayTestBurst"/></components>
          </element>
          <element type="UIElement" name="Other" x="600" y="100" width="120" height="60">
            <components><component type="UIInputClicker" action="TutorialOverlayTestOther"/></components>
          </element>
        </elements>
      </component>
    </components></node>
    <node name="Gem"><components><component type="TransformComponent" x="900" y="200"/><component type="RectComponent" width="40" height="40"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr StringView kTutorials = R"(
            <tutorial id="tour"><steps>
                <step id="hello" confirm="true" dim="true" text="tut.hello"><when expr="view.canPung"/></step>
                <step id="gem" dim="true" text="tut.take"><done expr="view.melds > 0"/><target node="Gem"/><args><arg name="what"><word from="view.suit"/></arg></args></step>
                <step id="bye" confirm="true" text="tut.hello"/>
            </steps></tutorial>
            <tutorial id="other"><steps><step id="only" confirm="true"/></steps></tutorial>
            <tutorial id="press"><steps><step id="burst" confirm="true" input="Target"><target canvas="Panel" element="Burst"/></step></steps></tutorial>
            <tutorial id="poke"><steps><step id="gem" confirm="true" input="Target" dim="true"><target node="Gem"/></step></steps></tutorial>
            <tutorial id="free"><steps><step id="gem" confirm="true" dim="true"><target node="Gem"/></step></steps></tutorial>
            <tutorial id="hand"><steps><step id="gem" confirm="true"><target node="Gem"/><keepClear rect="spot"/></step></steps></tutorial>
            <tutorial id="lost"><steps><step id="nowhere" confirm="true" input="Target" dim="true"><target node="Nowhere"/></step></steps></tutorial>
            <tutorial id="chain"><steps>
                <step id="a"><done expr="view.canPung"/></step>
                <step id="b"><done expr="view.canPung"/></step>
                <step id="c"><done expr="view.canPung"/></step>
                <step id="d"><done expr="view.canPung"/></step>
            </steps></tutorial>
            <tutorial id="deal"><steps>
                <step id="first" confirm="true"/>
                <step id="second" confirm="true"><situation name="deal"/></step>
            </steps></tutorial>)";

        constexpr StringView kStrings = R"(<UIStrings default="en">
  <language id="en">
    <string key="tutorial.next" text="Next"/>
    <string key="tutorial.skip" text="Skip the tutorial"/>
    <string key="tut.hello" text="Welcome"/>
    <string key="tut.take" text="Take {what}"/>
    <string key="tut.long" text="Every turn you draw one tile from the wall and then discard one. A pung is three tiles of one kind: when somebody else discards the third, you may claim it, even out of your turn."/>
  </language>
  <language id="ru">
    <string key="tutorial.next" text="Продолжить"/>
    <string key="tutorial.skip" text="Пропустить обучение"/>
    <string key="tut.hello" text="Добро пожаловать"/>
    <string key="tut.take" text="Возьмите {what}"/>
    <string key="tut.long" text="Каждый ход вы берёте одну кость из стены и затем сбрасываете одну. Панг — это три одинаковые кости: когда кто-то сбрасывает третью, вы можете забрать её, даже не в свой ход."/>
  </language>
</UIStrings>)";

        bool SameColor(const Color& a, const Color& b) {
            return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
        }

        /// The mouse events that reach game code
        class RawInput : public SubscriptionHolder {
        public:
            RawInput() {
                Subscribe<SDLEvents::MouseButtonDownEvent, &RawInput::OnDown>(this);
                Subscribe<SDLEvents::MouseButtonUpEvent, &RawInput::OnUp>(this);
                Subscribe<SDLEvents::MouseMotionEvent, &RawInput::OnMotion>(this);
                Subscribe<SDLEvents::MouseWheelEvent, &RawInput::OnWheel>(this);
            }

            int downs = 0;
            int ups = 0;
            int motions = 0;
            int wheels = 0;

        private:
            void OnDown(const SDLEvents::MouseButtonDownEvent&) {
                ++downs;
            }
            void OnUp(const SDLEvents::MouseButtonUpEvent&) {
                ++ups;
            }
            void OnMotion(const SDLEvents::MouseMotionEvent&) {
                ++motions;
            }
            void OnWheel(const SDLEvents::MouseWheelEvent&) {
                ++wheels;
            }
        };

        SDL_MouseWheelEvent Wheel(const Vec2& at) {
            SDL_MouseWheelEvent event{};
            event.type = SDL_EVENT_MOUSE_WHEEL;
            event.y = 1.0f;
            event.mouse_x = at.x;
            event.mouse_y = at.y;
            return event;
        }

        bool Press(const Vec2& at) {
            return CoreManager::GetUIInput().DispatchMouseButtonDown(Button(at.x, at.y, true));
        }

        bool Release(const Vec2& at) {
            return CoreManager::GetUIInput().DispatchMouseButtonUp(Button(at.x, at.y, false));
        }

        UIClick ClickAt(const Vec2& at) {
            const bool pressed = Press(at);
            const bool released = Release(at);
            return {pressed, released};
        }

        bool MoveTo(const Vec2& at) {
            return CoreManager::GetUIInput().DispatchMouseMotion(Motion(at.x, at.y));
        }

        bool Scroll(const Vec2& at) {
            return CoreManager::GetUIInput().DispatchMouseWheel(Wheel(at));
        }

        Vec2 CentreOf(const UIElement& element) {
            return {element.rect.x + element.rect.w * 0.5f, element.rect.y + element.rect.h * 0.5f};
        }

        class TutorialOverlayTest : public UISceneFixture {
        protected:
            void SetUp() override {
                UISceneFixture::SetUp();
                auto config = XmlConfig::Create();
                ASSERT_TRUE(config.LoadFromString(kStrings));
                ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(config.GetRoot()).empty());
                _renderer->width = kOutputWidth;
                _renderer->height = kOutputHeight;
                MakeRunner();
                ASSERT_NO_FATAL_FAILURE(LoadScene(kScene));
                Draw();
            }

            void TearDown() override {
                runner.reset();
                UISceneFixture::TearDown();
            }

            void MakeRunner() {
                runner = MakeUnique<TutorialRunner>(library, game, progress, CoreManager::GetUIStrings());
                runner->AttachTo(CoreManager::GetTutorials());
            }

            /// One frame of the game: the update, then the draw
            void Frame() {
                _manager->UpdateAll();
                Draw();
            }

            void Start(StringView tutorial) {
                ASSERT_TRUE(runner->Start(tutorial).has_value());
                Frame();
            }

            /// The step `hello` of `tour`, active and on screen
            void ShowHello() {
                game.view.canPung = true;
                ASSERT_NO_FATAL_FAILURE(Start("tour"));
                ASSERT_EQ(runner->GetPhase(), TutorialPhase::Active);
            }

            /// The first step of @p tutorial anew, active and on screen
            void Show(StringView tutorial) {
                runner->Stop();
                ASSERT_TRUE(runner->Replay(tutorial).has_value());
                Frame();
                ASSERT_EQ(runner->GetPhase(), TutorialPhase::Active);
            }

            /// Whether a click on `Other`, a button that is no step's target, gets to it
            bool ReachesOther() const {
                const ActionLog actions;
                ClickAt(kOnOther);
                return actions.Count("TutorialOverlayTestOther") == 1u;
            }

            UIElement& PanelElement(PoolString name) const {
                return Require(Require(Canvas("Panel"_intern)).GetRoot().FindByName(name));
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(Main().GetRootNode(), name));
            }

            Scene& Main() const {
                return Require(_manager->GetSceneByName("Main"_intern));
            }

            TutorialOverlayComponent& Overlay() const {
                return Require(Require(FindNodeBelow(Main().GetRootNode(), "Tutorial")).GetComponent<TutorialOverlayComponent>());
            }

            bool IsShown() const {
                return _canvas->_visible;
            }

            /// What the screen shows as the text of the step
            String StepText() const {
                return ShownText(El("TutorialText"));
            }

            static void Emit(PoolString action, PoolString value = {}) {
                InputEvents::ActionEvent::Emit(action, value);
            }

            size_t CountRects(const Color& color) const {
                size_t count = 0;
                for (const DrawCall& call : _renderer->calls) {
                    count += call.kind == DrawKind::Rect && SameColor(call.color, color) ? 1 : 0;
                }
                return count;
            }

            size_t CountArrows() const {
                size_t count = 0;
                for (const DrawCall& call : _renderer->calls) {
                    count += call.kind == DrawKind::Geometry && call.texture == nullptr && SameColor(call.color, TutorialOverlayComponent::kFrameColor) ? 1 : 0;
                }
                return count;
            }

            const TutorialLibrary library = RequireTutorials(TutorialDocument(kTutorials));
            ScriptedTutorialGame game{library};
            TutorialProgress progress;
            UniquePtr<TutorialRunner> runner;
        };

    }  // namespace

    TEST_F(TutorialOverlayTest, TheShippedScreenLoadsWithNoError) {
        const auto document = CoreManager::GetResourceManager().Load<UIDocument>(kScreenFile);
        ASSERT_TRUE(document);
        UIScreenContent content;
        EXPECT_TRUE(document->Instantiate(content));
        for (const char* name : {"TutorialText", "TutorialNext", "TutorialSkip"}) {
            EXPECT_NE(FindElement(name), nullptr) << name;
        }
    }

    TEST_F(TutorialOverlayTest, TheScreenIsHiddenWhileNoStepIsActive) {
        Frame();
        EXPECT_FALSE(IsShown()) << "no tutorial runs";
        EXPECT_EQ(CountRects(TutorialOverlayComponent::kDimColor), 0u);

        ASSERT_NO_FATAL_FAILURE(Start("tour"));
        EXPECT_EQ(runner->GetPhase(), TutorialPhase::Waiting);
        EXPECT_FALSE(IsShown()) << "the step waits";
        EXPECT_EQ(CountRects(TutorialOverlayComponent::kDimColor), 0u);

        // The overlay drives the runner: nothing else calls Update
        game.view.canPung = true;
        Frame();
        EXPECT_EQ(runner->GetPhase(), TutorialPhase::Active);
        EXPECT_TRUE(IsShown());
        EXPECT_EQ(StepText(), "Welcome");
        EXPECT_EQ(CountRects(TutorialOverlayComponent::kDimColor), 1u) << "a step with no target dims the whole screen";
        EXPECT_EQ(CountArrows(), 0u);
        // The plate is where the layout put it: at the bottom, in the middle
        ExpectRect(El("TutorialPlate").rect, 360.0f, 500.0f, 560.0f, 220.0f);
    }

    TEST_F(TutorialOverlayTest, ATargetIsFramedPointedAtAndLeftBright) {
        game.view.suit = "dots"_intern;
        ASSERT_NO_FATAL_FAILURE(ShowHello());
        runner->Advance();
        Frame();
        ASSERT_EQ(runner->GetPhase(), TutorialPhase::Active);

        EXPECT_EQ(CountRects(TutorialOverlayComponent::kDimColor), TutorialOverlayLayout::kMaxDimRects);
        EXPECT_EQ(CountRects(TutorialOverlayComponent::kFrameColor), 4u);
        EXPECT_EQ(CountArrows(), 1u);
        // Below the node: its bottom edge, the padding, the gap
        ExpectRect(El("TutorialPlate").rect, 640.0f, 280.0f, 560.0f, 220.0f);
        // The dim lies under the plate: the overlay draws before the canvas of its node
        size_t lastDim = 0;
        size_t plate = 0;
        for (size_t i = 0; i < _renderer->calls.size(); ++i) {
            const Color& color = _renderer->calls[i].color;
            lastDim = SameColor(color, TutorialOverlayComponent::kDimColor) ? i : lastDim;
            plate = plate == 0 && color.r == kPlateRed && color.g == kPlateGreen && color.b == kPlateBlue ? i : plate;
        }
        EXPECT_GT(plate, lastDim);

        // A target that left the screen takes the dim and the frame with it
        Require(FindNodeBelow(Main().GetRootNode(), "Gem")).SetEditorFlags(EditorFlags::Hidden);
        Frame();
        EXPECT_EQ(CountRects(TutorialOverlayComponent::kDimColor), 0u);
        EXPECT_EQ(CountRects(TutorialOverlayComponent::kFrameColor), 0u);
        EXPECT_EQ(CountArrows(), 0u);
        EXPECT_TRUE(IsShown());
        ExpectRect(El("TutorialPlate").rect, 360.0f, 500.0f, 560.0f, 220.0f);
    }

    TEST_F(TutorialOverlayTest, ThePlateKeepsClearOfWhatItsStepNamesWhileThatIsOnScreen) {
        game.spot = kUnderTheGem;
        ASSERT_NO_FATAL_FAILURE(Show("hand"));
        // Past the rect, the gap away
        ExpectRect(El("TutorialPlate").rect, 640.0f, 392.0f, 560.0f, 220.0f);
        EXPECT_EQ(CountArrows(), 1u);

        game.spot.reset();
        Frame();
        ExpectRect(El("TutorialPlate").rect, 640.0f, 280.0f, 560.0f, 220.0f);
    }

    TEST_F(TutorialOverlayTest, TheTextFollowsTheStepAndKeepsItsBraces) {
        game.view.suit = "{#tutorial.next} {what} {{ }"_intern;
        ASSERT_NO_FATAL_FAILURE(ShowHello());
        runner->Advance();
        Frame();
        EXPECT_EQ(runner->GetText(), "Take {#tutorial.next} {what} {{ }");
        EXPECT_EQ(StepText(), "Take {#tutorial.next} {what} {{ }");

        game.view.suit = "bamboo"_intern;
        Frame();
        EXPECT_EQ(StepText(), "Take bamboo");

        ASSERT_TRUE(CoreManager::GetUIStrings().SetLanguage("ru"_intern));
        Frame();
        EXPECT_EQ(StepText(), "Возьмите bamboo");
    }

    TEST_F(TutorialOverlayTest, NextIsThereOnlyForAStepThatIsConfirmed) {
        ASSERT_NO_FATAL_FAILURE(ShowHello());
        EXPECT_FALSE(El("TutorialNext").rect.IsEmpty());
        runner->Advance();
        Frame();
        EXPECT_TRUE(El("TutorialNext").rect.IsEmpty());
        EXPECT_FALSE(El("TutorialSkip").rect.IsEmpty());
        runner->Advance();
        Frame();
        EXPECT_FALSE(El("TutorialNext").rect.IsEmpty());
    }

    TEST_F(TutorialOverlayTest, TheButtonsActAtTheNextUpdate) {
        ASSERT_NO_FATAL_FAILURE(ShowHello());
        const UIElement& next = El("TutorialNext");
        PressLeftAt(next.rect.x + next.rect.w * 0.5f, next.rect.y + next.rect.h * 0.5f);
        CoreManager::GetUIInput().DispatchMouseButtonUp(Button(next.rect.x + next.rect.w * 0.5f, next.rect.y + next.rect.h * 0.5f, false));
        EXPECT_EQ(runner->GetStep()->id, "hello"_intern) << "an action is only noted";
        _manager->UpdateAll();
        EXPECT_EQ(runner->GetStep()->id, "gem"_intern);
        // The request took the place of that frame's update
        EXPECT_EQ(runner->GetPhase(), TutorialPhase::Waiting);

        // The last request of a frame wins
        Emit(TutorialOverlayNames::skip);
        Emit(TutorialOverlayNames::start, "other"_intern);
        LogRecorder log;
        _manager->UpdateAll();
        LogEvent::Flush();
        EXPECT_EQ(runner->GetTutorial()->id, "tour"_intern) << "a tutorial runs, so no other starts";
        EXPECT_EQ(log.Count(LogLevel::Warning, {"TutorialOverlayComponent"}), 1u);

        Emit(TutorialOverlayNames::skip);
        _manager->UpdateAll();
        EXPECT_EQ(runner->GetPhase(), TutorialPhase::Idle);
        ASSERT_NE(progress.Find("tour"), nullptr);
        EXPECT_EQ(progress.Find("tour")->state, TutorialRecordState::Skipped);

        Emit(TutorialOverlayNames::start, "other"_intern);
        _manager->UpdateAll();
        ASSERT_EQ(runner->GetPhase(), TutorialPhase::Waiting);
        EXPECT_EQ(runner->GetTutorial()->id, "other"_intern);
        runner->Stop();

        // A finished tutorial: only the replay starts it
        Emit(TutorialOverlayNames::start, "tour"_intern);
        _manager->UpdateAll();
        LogEvent::Flush();
        EXPECT_EQ(runner->GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"TutorialOverlayComponent"}), 2u);
        Emit(TutorialOverlayNames::replay, "tour"_intern);
        _manager->UpdateAll();
        EXPECT_EQ(runner->GetTutorial()->id, "tour"_intern);

        // A refusal is said once, not each frame
        Emit(TutorialOverlayNames::next);
        Frame();
        Frame();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"TutorialOverlayComponent"}), 3u);
    }

    TEST_F(TutorialOverlayTest, AGameThatLeavesTheRunFromInsideLeavesTheScreenEmpty) {
        game.situations = {"deal"_intern};
        game.prepare = [this] {
            runner->Skip();
            return true;
        };
        ASSERT_NO_FATAL_FAILURE(Start("deal"));
        ASSERT_EQ(runner->GetPhase(), TutorialPhase::Active);
        Emit(TutorialOverlayNames::next);
        Frame();
        EXPECT_EQ(runner->GetPhase(), TutorialPhase::Idle);
        EXPECT_FALSE(IsShown());
    }

    TEST_F(TutorialOverlayTest, ARunnerThatIsGoneLeavesTheScreenHidden) {
        ASSERT_NO_FATAL_FAILURE(ShowHello());
        ASSERT_TRUE(IsShown());
        runner.reset();
        LogRecorder log;
        Frame();
        EXPECT_FALSE(IsShown());
        Emit(TutorialOverlayNames::next);
        Frame();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"TutorialOverlayComponent"}), 1u);

        // The next one is found without being told: the overlay asks the engine each time
        progress = {};
        MakeRunner();
        ASSERT_NO_FATAL_FAILURE(ShowHello());
        EXPECT_TRUE(IsShown());
    }

    TEST_F(TutorialOverlayTest, ADisabledOverlayTakesItsScreenAway) {
        ASSERT_NO_FATAL_FAILURE(ShowHello());
        Overlay().SetEnabled(false);
        EXPECT_FALSE(IsShown());
        Frame();
        EXPECT_FALSE(IsShown());
        EXPECT_EQ(CountRects(TutorialOverlayComponent::kDimColor), 0u);
        Overlay().SetEnabled(true);
        Frame();
        EXPECT_TRUE(IsShown());
    }

    TEST_F(TutorialOverlayTest, AnIdleOverlayWritesNothingASceneSaveHolds) {
        const String before = AuthoredNodesText(Main().GetRootNode());
        runner.reset();
        Frame();
        EXPECT_EQ(AuthoredNodesText(Main().GetRootNode()), before);

        MakeRunner();
        ASSERT_NO_FATAL_FAILURE(ShowHello());
        runner->Advance();
        Frame();
        runner->Skip();
        Frame();
        EXPECT_EQ(AuthoredNodesText(Main().GetRootNode()), before) << "the elements of the screen are of its file";
    }

    TEST_F(TutorialOverlayTest, TheScreenFitsEveryOutputWithALongTextInBothLanguages) {
        ASSERT_NO_FATAL_FAILURE(ShowHello());
        ComponentOf<UITextComponent>("TutorialText").text = "{#tut.long}";
        _canvas->Invalidate();
        UICanvasLayout& layout = _canvas->GetLayout();
        const TutorialOverlayComponent& overlay = Overlay();

        // The target of a step: none, or a small one in a corner, so the plate goes beside it
        for (const bool targeted : {false, true}) {
            const auto publish = [&](UIRegionSet& regions, const UICanvasResolved& resolved) {
                const Vec2 output{resolved.bounds.w * resolved.scale, resolved.bounds.h * resolved.scale};
                const Optional<Rect> target = targeted ? Optional<Rect>(Rect{8.0f, 8.0f, 40.0f, 40.0f}) : Optional<Rect>{};
                regions.Set(TutorialOverlayNames::plateRegion, TutorialOverlayComponent::GetPlateRegion(resolved, overlay.LayOut(resolved, output, target, targeted, true, TutorialPlateSide::Below)));
            };
            UILayoutValidatorOptions options;
            options.minTouchSize = CoreManager::GetUIEnvironment().GetSettings().minTouchSize;
            ForEachLanguage([&](PoolString language) {
                SCOPED_TRACE(Format("{} {}", language.ToStringView(), targeted ? "with a target" : "with no target").c_str());
                const Vector<UIMatrixFailure> failures = ValidateOnMatrix(layout, options, {}, {}, publish);
                EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();

                const UIRegionSet published = layout.regions;
                for (const UIMatrixCase& matrixCase : UILayoutMatrix()) {
                    layout.regions.Clear();
                    publish(layout.regions, UICanvasScaler::Resolve(layout.params, matrixCase.context));
                    layout.Update(matrixCase.context);
                    const String problems = Problems(layout);
                    ASSERT_TRUE(problems.empty()) << matrixCase.label.c_str() << "\n" << problems.c_str();
                }
                layout.regions = published;
                layout.Invalidate();
            });
        }
    }

    TEST_F(TutorialOverlayTest, ASteadyFrameLaysNothingOutAndAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Start("tour"));
        Frame();
        ASSERT_EQ(runner->GetPhase(), TutorialPhase::Waiting);
        ExpectNoAllocations([this] { Frame(); });

        game.view.canPung = true;
        game.view.suit = "{a suit with a name too long to be inline}"_intern;
        runner->Advance();
        Frame();
        Frame();
        ASSERT_EQ(runner->GetPhase(), TutorialPhase::Active);
        ASSERT_EQ(runner->GetStep()->id, "gem"_intern);
        const uint32_t layouts = _canvas->GetLayout().GetLayoutRuns();
        ExpectNoAllocations([this] { Frame(); });
        EXPECT_EQ(_canvas->GetLayout().GetLayoutRuns(), layouts) << "a plate that stays is not laid out again";

        game.spot = kUnderTheGem;
        ASSERT_NO_FATAL_FAILURE(Show("hand"));
        Frame();
        ExpectNoAllocations([this] { Frame(); });
    }

    TEST_F(TutorialOverlayTest, APressOutsideTheTargetReachesNeitherAButtonNorTheGame) {
        ASSERT_NO_FATAL_FAILURE(Show("press"));
        const RawInput raw;
        const ActionLog actions;
        EXPECT_TRUE(ClickAt(kOnOther));
        EXPECT_TRUE(ClickAt(kBareRight));
        EXPECT_EQ(actions.Total(), 0u);
        EXPECT_EQ(raw.downs + raw.ups, 0);

        EXPECT_TRUE(ClickAt(kOnBurst));
        EXPECT_EQ(actions.Count("TutorialOverlayTestBurst"), 1u);
    }

    TEST_F(TutorialOverlayTest, HoverAndWheelStopAtTheSameLine) {
        ASSERT_NO_FATAL_FAILURE(Show("press"));
        const RawInput raw;
        EXPECT_TRUE(MoveTo(kOnOther));
        EXPECT_FALSE(PanelElement("Other"_intern).hovered);
        EXPECT_TRUE(MoveTo(kOnBurst));
        EXPECT_TRUE(PanelElement("Burst"_intern).hovered);
        EXPECT_TRUE(MoveTo(kBareRight));
        EXPECT_FALSE(PanelElement("Burst"_intern).hovered) << "the pointer left it for the gate";
        EXPECT_TRUE(Scroll(kBareRight));
        EXPECT_EQ(raw.motions + raw.wheels, 0);

        // A target with nothing of the UI on it: the game gets what happens there
        ASSERT_NO_FATAL_FAILURE(Show("poke"));
        EXPECT_FALSE(ClickAt(kOnGem).pressed);
        EXPECT_FALSE(MoveTo(kOnGem));
        EXPECT_FALSE(Scroll(kOnGem));
        EXPECT_EQ(raw.downs, 1);
        EXPECT_EQ(raw.motions, 1);
        EXPECT_EQ(raw.wheels, 1);
        EXPECT_TRUE(Scroll(kBareLeft));
        EXPECT_EQ(raw.wheels, 1);
    }

    TEST_F(TutorialOverlayTest, TheRightAndBottomEdgesOfTheTargetAreOutsideIt) {
        ASSERT_NO_FATAL_FAILURE(Show("poke"));
        const Rect gem{900.0f, 200.0f, 40.0f, 40.0f};
        EXPECT_FALSE(Press({gem.x, gem.y}));
        Release({gem.x, gem.y});
        EXPECT_TRUE(Press({gem.x + gem.w, kOnGem.y}));
        Release({gem.x + gem.w, kOnGem.y});
        EXPECT_TRUE(Press({kOnGem.x, gem.y + gem.h}));
        Release({kOnGem.x, gem.y + gem.h});
    }

    TEST_F(TutorialOverlayTest, APressFromBeforeTheStepEndsWhereItBegan) {
        const ActionLog actions;
        const RawInput raw;
        // Held by a button
        ASSERT_TRUE(Press(kOnOther));
        ASSERT_NO_FATAL_FAILURE(Show("press"));
        EXPECT_TRUE(Release(kOnOther));
        EXPECT_EQ(actions.Count("TutorialOverlayTestOther"), 1u);

        // Held by nobody: the game's own, so is its release, on a spot the gate would take a press on
        runner->Stop();
        Frame();
        ASSERT_FALSE(Press(kBareRight));
        ASSERT_NO_FATAL_FAILURE(Show("press"));
        EXPECT_FALSE(Release(kBareRight));
        EXPECT_EQ(raw.downs, 1);
        EXPECT_EQ(raw.ups, 1);
    }

    TEST_F(TutorialOverlayTest, NextAndSkipWorkWhateverTheOrderOfTheComponents) {
        constexpr StringView kOverlay = R"(<component type="TutorialOverlayComponent"/>)";
        String swapped(kScene);
        ASSERT_NO_FATAL_FAILURE(Replace(swapped, kOverlay, ""));
        ASSERT_NO_FATAL_FAILURE(Replace(swapped, R"(visible="false"/>)", Format(R"(visible="false"/>{})", kOverlay)));
        for (const StringView scene : {kScene, StringView(swapped)}) {
            const bool canvasFirst = scene != kScene;
            SCOPED_TRACE(canvasFirst ? "the canvas first" : "the overlay first");
            LogRecorder log;
            ASSERT_NO_FATAL_FAILURE(LoadScene(scene));
            Draw();
            for (const PoolString button : {PoolString(TutorialOverlayNames::next), PoolString(TutorialOverlayNames::skip)}) {
                ASSERT_NO_FATAL_FAILURE(Show("press"));
                // With the canvas drawn first, the plate takes its place at the next draw
                Frame();
                EXPECT_FALSE(ReachesOther());
                EXPECT_TRUE(ClickAt(CentreOf(Require(_canvas->GetRoot().FindByName(button)))));
                Frame();
                EXPECT_EQ(runner->GetPhase(), TutorialPhase::Idle);
                EXPECT_EQ(Require(progress.Find("press")).state, button == TutorialOverlayNames::next ? TutorialRecordState::Completed : TutorialRecordState::Skipped);
            }
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Warning, {"lists the canvas before the overlay"}), canvasFirst ? 1u : 0u);
        }
    }

    TEST_F(TutorialOverlayTest, ATargetThatIsNotOnScreenLocksNothing) {
        ASSERT_NO_FATAL_FAILURE(Show("lost"));
        EXPECT_TRUE(ReachesOther()) << "no node there";

        ASSERT_NO_FATAL_FAILURE(Show("poke"));
        EXPECT_FALSE(ReachesOther());
        Node("Gem").SetEditorFlags(EditorFlags::Hidden);
        Frame();
        EXPECT_TRUE(ReachesOther()) << "hidden";

        Node("Gem").SetEditorFlags(EditorFlags::None);
        Frame();
        EXPECT_FALSE(ReachesOther());
        MoveToX(Require(Node("Gem").GetComponent<TransformComponent>()), -500.0f);
        Frame();
        EXPECT_TRUE(ReachesOther()) << "off the output";
    }

    TEST_F(TutorialOverlayTest, AnOverlayOrAScreenThatIsOffLocksNothing) {
        ASSERT_NO_FATAL_FAILURE(Show("press"));
        ASSERT_FALSE(ReachesOther());

        // Switched off between two draws
        Overlay().SetEnabled(false);
        EXPECT_TRUE(ReachesOther()) << "a disabled overlay";
        Overlay().SetEnabled(true);
        Frame();
        EXPECT_FALSE(ReachesOther());

        Node("Tutorial").SetEditorFlags(EditorFlags::Hidden);
        Frame();
        EXPECT_TRUE(ReachesOther()) << "a node that is not drawn";
        Node("Tutorial").SetEditorFlags(EditorFlags::None);
        Frame();
        EXPECT_FALSE(ReachesOther());

        LogRecorder log;
        _canvas->SetEnabled(false);
        EXPECT_TRUE(ReachesOther()) << "a disabled canvas";
        Frame();
        EXPECT_TRUE(ReachesOther());
        _canvas->SetEnabled(true);
        Frame();
        EXPECT_FALSE(ReachesOther());

        _canvas->_inputEnabled = false;
        EXPECT_TRUE(ReachesOther()) << "a screen that takes no input has no way out";
        _canvas->_inputEnabled = true;

        ASSERT_TRUE(_canvas->SetElementVisible(TutorialOverlayNames::skip, false));
        Frame();
        EXPECT_TRUE(ReachesOther()) << "no button to skip with";
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"offers no 'TutorialSkip' button"}), 1u);
    }

    TEST_F(TutorialOverlayTest, ARunThatMovedOnIsNotGatedBeforeItIsDrawn) {
        ASSERT_NO_FATAL_FAILURE(Show("press"));
        ASSERT_FALSE(ReachesOther());
        runner->Advance();
        EXPECT_TRUE(ReachesOther());

        ASSERT_NO_FATAL_FAILURE(Show("press"));
        ASSERT_FALSE(ReachesOther());
        runner->Skip();
        EXPECT_TRUE(ReachesOther());

        ASSERT_NO_FATAL_FAILURE(Show("press"));
        ASSERT_FALSE(ReachesOther());
        runner.reset();
        EXPECT_TRUE(ReachesOther());
    }

    TEST_F(TutorialOverlayTest, AStepThatTakesAllInputIsDimmedAndOpen) {
        ASSERT_NO_FATAL_FAILURE(Show("free"));
        ASSERT_GT(CountRects(TutorialOverlayComponent::kDimColor), 0u);
        const RawInput raw;
        EXPECT_TRUE(ReachesOther());
        EXPECT_FALSE(Scroll(kBareLeft));
        EXPECT_EQ(raw.wheels, 1);
    }

    TEST_F(TutorialOverlayTest, AClickOfTheControlApiTellsThatTheGateTookIt) {
        ASSERT_NO_FATAL_FAILURE(Show("press"));
        EngineEnvironment::UseSceneManager(_manager);
        ControlService service;
        RegisterUIControl(service);
        const ControlReply blocked = CallControlText(service, 1, "ui_click", R"({"name":"Other","canvas":"Panel"})");
        EXPECT_EQ(StringOf(blocked.Result(), "takenBy"), "target") << String(blocked.Text()).c_str();
        const ControlReply allowed = CallControlText(service, 2, "ui_click", R"({"name":"Burst","canvas":"Panel"})");
        EXPECT_EQ(StringOf(allowed.Result(), "takenBy"), "element") << String(allowed.Text()).c_str();
        EngineEnvironment::UseSceneManager({});
    }

    TEST_F(TutorialOverlayTest, ALoopOnDemandRunsAChainOfStepsToItsEnd) {
        FrameLoopHarness loop(kScene);
        ASSERT_TRUE(loop.Settle());
        ASSERT_TRUE(runner->Start("chain").has_value());
        WakeMainLoop();
        ASSERT_TRUE(loop.Settle()) << "a step that waits asks for no frames";
        ASSERT_EQ(runner->GetPhase(), TutorialPhase::Active);

        // More changes of phase than the settle frames of one wake
        game.view.canPung = true;
        WakeMainLoop();
        ASSERT_TRUE(loop.Settle());
        EXPECT_EQ(runner->GetPhase(), TutorialPhase::Idle);
    }

    TEST_F(TutorialOverlayTest, ABlockedDispatchAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Show("press"));
        const auto poke = [] {
            EXPECT_TRUE(MoveTo(kBareRight));
            EXPECT_TRUE(ClickAt(kBareRight));
            EXPECT_TRUE(Scroll(kBareRight));
        };
        poke();
        ExpectNoAllocations(poke);
    }

}  // namespace BECore::Tests
