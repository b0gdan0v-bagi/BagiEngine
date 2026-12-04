// The tour of the demo (config/DemoTutorial.xml, Components/DemoTutorialComponent.h) over the shipped scene: it is played through the buttons of the
// overlay's screen and the targets themselves. The demo's configs are not mounted in the test environment: the tour and its words are read from the
// source folder.

#include <BECore/Application/CommandLine.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/Tutorial/TutorialLibrary.h>
#include <BECore/Tutorial/TutorialOverlayComponent.h>
#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/UI/UIStrings.h>
#include <Common/Require.h>
#include <Common/UITestSupport.h>
#include <Demo/Components/DemoTutorialComponent.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    using BECore::Tests::ActionLog;
    using BECore::Tests::Require;

    namespace {

        constexpr const char* kOverlayNode = "Tutorial";
        constexpr const char* kNext = "TutorialNext";
        constexpr const char* kSkip = "TutorialSkip";
        // The frame around a target is four rects of the overlay's frame colour
        constexpr size_t kFrameSides = 4;

    }  // namespace

    class DemoTutorialTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            const auto arguments = CoreManager::GetCommandLine().GetArguments();
            _arguments.assign(arguments.begin(), arguments.end());

            auto strings = XmlConfig::Create();
            const Path file = DemoRoot() / "config" / "UIStrings.xml";
            ASSERT_TRUE(strings.LoadFromFile(file)) << file.CStr();
            ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(strings.GetRoot()).empty());
        }

        void TearDown() override {
            DemoSceneFixture::TearDown();
            CoreManager::GetUIStrings().Clear();
            CoreManager::GetCommandLine().Set({_arguments.data(), _arguments.size()});
        }

        /// The shipped scene, started with @p arguments, its component given the shipped tour
        void LoadTour(const Vector<String>& arguments = {}) {
            CoreManager::GetCommandLine().Set({arguments.data(), arguments.size()});
            ASSERT_NO_FATAL_FAILURE(LoadScene());

            XmlDeserializer reader;
            const Path file = DemoRoot() / "config" / "DemoTutorial.xml";
            ASSERT_TRUE(reader.LoadFromFile(file)) << file.CStr();
            auto library = ReadTutorialLibrary(reader, DemoNames::tutorialConfig);
            ASSERT_TRUE(library.has_value()) << library.error().front().c_str();
            Component<DemoTutorialComponent>(kOverlayNode).Use(std::move(*library));
        }

        /// Two frames: one applies what was asked or ends a step, the next shows what follows
        void Settle() {
            for (int i = 0; i < 2; ++i) {
                Update();
                Draw();
            }
        }

        /// The runner the component attached, null when it attached none
        static const TutorialRunner* Runner() {
            return CoreManager::GetTutorials().GetRunner();
        }

        static StringView ActiveStep() {
            const TutorialRunner* runner = Runner();
            return runner != nullptr && runner->GetPhase() == TutorialPhase::Active ? runner->GetStep()->id.ToStringView() : StringView();
        }

        UICanvasComponent& Screen() const {
            return Component<UICanvasComponent>(kOverlayNode);
        }

        void Press(const char* button) {
            ASSERT_NO_FATAL_FAILURE(ClickOn(Screen(), button));
            Settle();
        }

        String StepText() const {
            return BECore::Tests::ShownText(ElementOf(Screen(), "TutorialText"));
        }

        /// Whether the last draw framed a target: a target that was not found has no frame
        bool FramesATarget() const {
            size_t sides = 0;
            for (const auto& call : _renderer->calls) {
                const Color& color = call.color;
                const Color& frame = TutorialOverlayComponent::kFrameColor;
                sides += call.kind == BECore::Tests::DrawKind::Rect && color.r == frame.r && color.g == frame.g && color.b == frame.b ? 1 : 0;
            }
            return sides == kFrameSides;
        }

        static StringView Variable(PoolString name) {
            return CoreManager::GetUIVars().Get(name);
        }

        Vector<String> _arguments;
    };

    TEST_F(DemoTutorialTest, TheSwitchStartsTheTourAndItIsPlayedToItsEnd) {
        ASSERT_NO_FATAL_FAILURE(LoadTour({String(DemoNames::tutorialFlag)}));
        Settle();
        ASSERT_EQ(ActiveStep(), "welcome");
        EXPECT_TRUE(Screen()._visible);
        ASSERT_NO_FATAL_FAILURE(Press(kNext));

        // The step that takes the Burst button only: the rest of the panel is out of reach, and the button's own press ends it
        ASSERT_EQ(ActiveStep(), "burst");
        EXPECT_TRUE(FramesATarget());
        {
            const ActionLog actions;
            const float rate = Component<ParticleEmitterComponent>("Fountain")._effect.rate;
            ASSERT_NO_FATAL_FAILURE(Click("Emission", 0.9f));
            ASSERT_NO_FATAL_FAILURE(Click("Animate"));
            Settle();
            EXPECT_EQ(actions.Total(), 0u);
            EXPECT_EQ(Component<ParticleEmitterComponent>("Fountain")._effect.rate, rate);
            EXPECT_EQ(ActiveStep(), "burst");
        }
        ASSERT_NO_FATAL_FAILURE(Click("Burst"));
        Settle();

        ASSERT_EQ(ActiveStep(), "gem");
        EXPECT_TRUE(FramesATarget());
        ASSERT_NO_FATAL_FAILURE(Press(kNext));

        ASSERT_EQ(ActiveStep(), "fountain");
        EXPECT_TRUE(FramesATarget()) << "the rect the host names";
        EXPECT_EQ(StepText(), "This fountain is a looping emitter: 40 particles a second.");

        // The next step asks the host for running tweens, whatever the player left behind
        InputEvents::ActionEvent::Emit(DemoNames::animateAction, PoolString::Intern(DemoNames::off));
        ASSERT_EQ(TweensState(), "stopped"_intern);
        ASSERT_NO_FATAL_FAILURE(Press(kNext));
        ASSERT_EQ(ActiveStep(), "animate");
        EXPECT_EQ(TweensState(), "running"_intern);
        EXPECT_EQ(Variable(DemoNames::animateVar), DemoNames::on);
        EXPECT_TRUE(FramesATarget());
        {
            const ActionLog actions;
            ASSERT_NO_FATAL_FAILURE(Click("Burst"));
            Settle();
            EXPECT_EQ(actions.Total(), 0u);
        }
        ASSERT_NO_FATAL_FAILURE(Click("Animate"));
        Settle();

        ASSERT_EQ(ActiveStep(), "bye");
        EXPECT_EQ(TweensState(), "running"_intern);
        EXPECT_EQ(Variable(DemoNames::animateVar), DemoNames::on);
        ASSERT_NO_FATAL_FAILURE(Press(kNext));

        ASSERT_NE(Runner(), nullptr);
        EXPECT_EQ(Runner()->GetPhase(), TutorialPhase::Idle);
        EXPECT_FALSE(Screen()._visible);
        EXPECT_EQ(Require(Runner()->GetProgress().Find(DemoNames::tour)).state, TutorialRecordState::Completed);
        EXPECT_TRUE(CoreManager::GetUIStrings().GetMissing().empty()) << CoreManager::GetUIStrings().GetMissing().front().key.c_str();
    }

    TEST_F(DemoTutorialTest, WithoutTheSwitchNothingRunsAndAReplayRunsTheTourAgain) {
        ASSERT_NO_FATAL_FAILURE(LoadTour());
        Settle();
        ASSERT_NE(Runner(), nullptr);
        EXPECT_EQ(Runner()->GetPhase(), TutorialPhase::Idle);
        EXPECT_FALSE(Screen()._visible);

        InputEvents::ActionEvent::Emit(TutorialOverlayNames::start, PoolString::Intern(DemoNames::tour));
        Settle();
        ASSERT_EQ(ActiveStep(), "welcome");
        ASSERT_NO_FATAL_FAILURE(Press(kSkip));
        ASSERT_EQ(Runner()->GetPhase(), TutorialPhase::Idle);
        EXPECT_EQ(Require(Runner()->GetProgress().Find(DemoNames::tour)).state, TutorialRecordState::Skipped);

        InputEvents::ActionEvent::Emit(TutorialOverlayNames::replay, PoolString::Intern(DemoNames::tour));
        Settle();
        EXPECT_EQ(ActiveStep(), "welcome");
    }

    TEST_F(DemoTutorialTest, ASceneWhoseTourFileIsNotThereRunsWithoutATour) {
        const Vector<String> arguments{String(DemoNames::tutorialFlag)};
        CoreManager::GetCommandLine().Set({arguments.data(), arguments.size()});
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        Settle();
        EXPECT_EQ(CoreManager::GetTutorials().GetRunner(), nullptr);
        EXPECT_FALSE(Screen()._visible);
    }

}  // namespace BECore::Demo::Tests
