// The screen over a tutorial (Tutorial/TutorialOverlayComponent.h, assets/ui/tutorial.ui.xml): a scene with the overlay on a top layer drives the
// runner attached to the engine, shows dim, frame, arrow and plate, and answers its actions.

#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/Tutorial/TutorialOverlayComponent.h>
#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/TutorialTestSupport.h>
#include <BECore/UI/UIDocument.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UIInputEvents.h>
#include <Common/UIScreenTestSupport.h>
#include <Common/UITestSupport.h>
#include <Events/InputEvents.h>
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
    <node name="Gem"><components><component type="TransformComponent" x="900" y="200" width="40" height="40"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr StringView kTutorials = R"(
            <tutorial id="tour"><steps>
                <step id="hello" confirm="true" dim="true" text="tut.hello"><when expr="view.canPung"/></step>
                <step id="gem" dim="true" text="tut.take"><done expr="view.melds > 0"/><target node="Gem"/><args><arg name="what"><word from="view.suit"/></arg></args></step>
                <step id="bye" confirm="true" text="tut.hello"/>
            </steps></tutorial>
            <tutorial id="other"><steps><step id="only" confirm="true"/></steps></tutorial>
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
                regions.Set(TutorialOverlayNames::plateRegion, TutorialOverlayComponent::GetPlateRegion(resolved, overlay.LayOut(resolved, output, target, targeted, true)));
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
    }

}  // namespace BECore::Tests
