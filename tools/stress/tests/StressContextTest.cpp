#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/LogRecorder.h>
#include <Common/SceneTestSupport.h>
#include <Stress/Components/StressStateComponent.h>
#include <Stress/StressContext.h>
#include <Stress/StressNames.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr uint32_t kCount = 50;

    }  // namespace

    class StressContextTest : public StressSceneFixture {
    protected:
        IntrusivePtr<StressStateComponent> AddStateTo(const char* sceneName, uint32_t count = kCount) {
            return AddStateComponent(sceneName, count);
        }

        const Scene& SpritesScene() const {
            return GetScene("StressSprites");
        }

        /// A scene manager with one scene called @p sceneName that holds a StressStateComponent, as a game that is not BagiStress writes it; returns the component
        StressStateComponent& LoadSceneWithState(const char* sceneName) {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(
                Format(
                    R"(<SceneManager><scenes><scene type="Scene" name="{}"><nodes><node name="State"><components><component type="StressStateComponent"/></components></node></nodes></scene></scenes></SceneManager>)",
                    sceneName)
                    .c_str()));
            _manager = BECore::Tests::LoadTestScenes(deserializer);
            EXPECT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            const auto component = GetScene(sceneName).GetRootNode().GetChildren()[0]->GetComponent<StressStateComponent>();
            EXPECT_TRUE(component);
            return *component;
        }
    };

    TEST_F(StressContextTest, TheActiveGamesContextWinsOverAComponent) {
        StartGame();
        const IntrusivePtr<StressStateComponent> component = AddStateTo("StressSprites");
        ASSERT_NE(component->GetContext(), nullptr);

        EXPECT_EQ(FindStressContext(SpritesScene()), &StressGame::GetActive()->GetContext());
        EXPECT_NE(FindStressContext(SpritesScene()), component->GetContext());
    }

    TEST_F(StressContextTest, TheGamesOldAccessorsReadTheContext) {
        StartGame({"--stress-count=7"});
        StressGame& game = *StressGame::GetActive();
        const StressContext* const context = FindStressContext(SpritesScene());

        EXPECT_EQ(&game.GetState(), &context->GetState());
        EXPECT_EQ(&game.GetSettings(), &context->GetSettings());
        EXPECT_EQ(context->GetState().GetCount(), 7u);
        game.SetReadyToMeasure(game.GetState().Version());
        EXPECT_EQ(game.IsReadyToMeasure(), context->IsReadyToMeasure());
        game.ReloadRmlUiDocuments();
        EXPECT_EQ(game.GetRmlUiReloadRequests(), context->GetRmlUiReloadRequests());
        EXPECT_EQ(context->GetRmlUiReloadRequests(), 1u);
    }

    TEST_F(StressContextTest, AComponentAnswersWithTheSceneKindOfItsScenesNameWhenNoGameIsActive) {
        StartGame();
        const IntrusivePtr<StressStateComponent> sprites = AddStateTo("StressSprites", 11);
        const IntrusivePtr<StressStateComponent> ui = AddStateTo("StressUi", 22);
        AppManager::GetInstance().Shutdown();

        const StressContext* const spritesContext = FindStressContext(SpritesScene());
        ASSERT_NE(spritesContext, nullptr);
        EXPECT_EQ(spritesContext, sprites->GetContext());
        EXPECT_EQ(spritesContext->GetState().GetScene(), StressScene::Sprites);
        EXPECT_EQ(spritesContext->GetState().GetCount(), 11u);

        const StressContext* const uiContext = FindStressContext(GetScene("StressUi"));
        ASSERT_NE(uiContext, nullptr);
        EXPECT_EQ(uiContext, ui->GetContext());
        EXPECT_EQ(uiContext->GetState().GetScene(), StressScene::Ui);
        EXPECT_EQ(uiContext->GetState().GetCount(), 22u);
    }

    TEST_F(StressContextTest, ASceneWithNeitherAGameNorAComponentAnswersNull) {
        StartGame();
        AppManager::GetInstance().Shutdown();

        EXPECT_EQ(FindStressContext(SpritesScene()), nullptr);
    }

    TEST_F(StressContextTest, ADetachedComponentIsNoLongerFound) {
        StartGame();
        const IntrusivePtr<StressStateComponent> component = AddStateTo("StressSprites");
        AppManager::GetInstance().Shutdown();
        ASSERT_NE(FindStressContext(SpritesScene()), nullptr);

        component->GetNode().RemoveComponent("StressStateComponent"_intern);

        EXPECT_EQ(FindStressContext(SpritesScene()), nullptr);
        EXPECT_EQ(component->GetContext(), nullptr);
    }

    TEST_F(StressContextTest, ASceneThatIsNotAStressSceneRegistersNothingAndLogsTheOneError) {
        const BECore::Tests::LogRecorder log;
        StressStateComponent& component = LoadSceneWithState("Elsewhere");

        EXPECT_EQ(component.GetContext(), nullptr);
        EXPECT_EQ(FindStressContext(GetScene("Elsewhere")), nullptr);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"Elsewhere", "is not a stress scene"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 1u);
    }

#ifdef STRESS_WITH_RMLUI

    TEST_F(StressContextTest, TheRmlUiSceneRegistersTheContextOfItsKindWhenTheBuildHasTheHost) {
        const BECore::Tests::LogRecorder log;
        StressStateComponent& component = LoadSceneWithState("StressRmlUi");

        ASSERT_NE(component.GetContext(), nullptr);
        EXPECT_EQ(component.GetContext()->GetState().GetScene(), StressScene::RmlUi);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

#else

    TEST_F(StressContextTest, TheRmlUiSceneOfTheSharedFileIsQuietInABuildWithoutTheHost) {
        const BECore::Tests::LogRecorder log;
        StressStateComponent& component = LoadSceneWithState("StressRmlUi");

        EXPECT_EQ(component.GetContext(), nullptr) << "the build cannot show the scene, so there is no state to read";
        EXPECT_EQ(FindStressContext(GetScene("StressRmlUi")), nullptr);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

#endif

    TEST_F(StressContextTest, ASecondComponentInASceneIsIgnored) {
        StartGame();
        AppManager::GetInstance().Shutdown();
        const IntrusivePtr<StressStateComponent> first = AddStateTo("StressSprites", 11);
        const IntrusivePtr<StressStateComponent> second = AddStateTo("StressSprites", 22);

        EXPECT_EQ(second->GetContext(), nullptr);
        EXPECT_EQ(FindStressContext(SpritesScene()), first->GetContext());
        EXPECT_EQ(first->GetContext()->GetState().GetCount(), 11u);
    }

    TEST_F(StressContextTest, AWriteOfTheCountMovesTheVersionOnceAndAnEqualOneNot) {
        StartGame();
        const IntrusivePtr<StressStateComponent> component = AddStateTo("StressSprites");
        const StressState& state = component->GetContext()->GetState();
        const uint64_t version = state.Version();

        component->OnPropertyWritten("count");
        EXPECT_EQ(state.Version(), version) << "the state already shows the field";

        component->_count = 80;
        component->OnPropertyWritten("count");
        EXPECT_EQ(state.GetCount(), 80u);
        EXPECT_EQ(state.Version(), version + 1);

        component->OnPropertyWritten("count");
        EXPECT_EQ(state.Version(), version + 1);
    }

    TEST_F(StressContextTest, TheSceneSystemNamesTheComponentThatOwnsTheContext) {
        StartGame();
        const IntrusivePtr<StressStateComponent> component = AddStateTo("StressSprites");
        const StressSceneSystem* const system = SpritesScene().FindSystem<StressSceneSystem>();
        ASSERT_NE(system, nullptr);
        EXPECT_EQ(system->GetOwner(), component.Get());

        component->GetNode().RemoveComponent("StressStateComponent"_intern);
        EXPECT_EQ(system->GetOwner(), nullptr);
    }

    TEST_F(StressContextTest, SetCountWritesTheFieldAndTheStateInTheRange) {
        StartGame();
        const IntrusivePtr<StressStateComponent> component = AddStateTo("StressSprites");
        const StressState& state = component->GetContext()->GetState();
        const uint64_t version = state.Version();

        component->SetCount(7);
        EXPECT_EQ(component->_count, 7u);
        EXPECT_EQ(state.GetCount(), 7u);
        EXPECT_EQ(state.Version(), version + 1);

        component->SetCount(7);
        EXPECT_EQ(state.Version(), version + 1);

        component->SetCount(0);
        EXPECT_EQ(component->_count, 1u);
        EXPECT_EQ(state.GetCount(), 1u);
        component->SetCount(kMaxCount + 1);
        EXPECT_EQ(component->_count, kMaxCount);
        EXPECT_EQ(state.GetCount(), kMaxCount);
    }

    TEST_F(StressContextTest, AWriteOfTheLanguageReachesTheState) {
        StartGame();
        const IntrusivePtr<StressStateComponent> component = AddStateTo("StressUi");

        component->_language = StressLanguage::Ru;
        component->OnPropertyWritten({});

        EXPECT_EQ(component->GetContext()->GetState().GetLanguage(), StressLanguage::Ru);
    }

    TEST(StressContextReadyTest, OnlyAPhysicsSceneWaitsForItsPileAndAChangeOfStateMakesItWaitAgain) {
        StressContext context;
        for (const StressScene scene : {StressScene::Sprites, StressScene::Crowd}) {
            context.GetState().SetScene(scene);
            EXPECT_TRUE(context.IsReadyToMeasure()) << ToFlagValue(scene).data();
        }
        for (const StressScene scene : {StressScene::Physics, StressScene::Physics3D}) {
            context.GetState().SetScene(scene);
            EXPECT_FALSE(context.IsReadyToMeasure()) << ToFlagValue(scene).data();
            context.SetReadyToMeasure(context.GetState().Version());
            EXPECT_TRUE(context.IsReadyToMeasure()) << ToFlagValue(scene).data();
            context.GetState().SetCount(context.GetState().GetCount() + 1);
            EXPECT_FALSE(context.IsReadyToMeasure()) << ToFlagValue(scene).data();
        }
    }

}  // namespace BECore::Stress::Tests
