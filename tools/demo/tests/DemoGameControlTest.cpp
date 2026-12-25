#include <Apps/AppText.h>
#include <Apps/IControllableApp.h>
#include <Common/Printers.h>
#include <Events/InputEvents.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kToBoard = R"({"scene":"BoardScene","type":"switch_scene"})";
        constexpr const char* kToShowcase = R"({"scene":"DemoShowcase","type":"switch_scene"})";
        constexpr const char* kToDemo = R"({"scene":"DemoScene","type":"switch_scene"})";
        constexpr const char* kToPhysics = R"({"scene":"DemoPhysics","type":"switch_scene"})";
        constexpr const char* kToPhysics3D = R"({"scene":"DemoPhysics3D","type":"switch_scene"})";
        constexpr const char* kToMeadow = R"({"scene":"DemoMeadow","type":"switch_scene"})";
        constexpr const char* kToTerrain = R"({"scene":"DemoTerrain","type":"switch_scene"})";

        /// The switch actions of the stress scenes this build offers, which every list of the demo's own scenes ends with
        String ToStress() {
            String text;
            for (const DemoStressScene& row : DemoStressNames::scenes) {
                if (!DemoStressNames::IsOffered(PoolString::Intern(row.scene))) {
                    continue;
                }
                text += Format(R"({}{{"scene":"{}","type":"switch_scene"}})", text.empty() ? "" : ",", row.scene);
            }
            return text;
        }

    }  // namespace

    /// The control API of the demo over the shipped scenes
    class DemoGameControlTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            LoadScene();
            const auto game = AppManager::GetInstance().GetActive();
            ASSERT_NE(game, nullptr);
            _control = game->AsControllable();
            ASSERT_NE(_control, nullptr);
        }

        IControllableApp& Control() const {
            return *_control;
        }

        /// The state with no count, while the scene @p scene shows
        static String StateOn(StringView scene) {
            return Format(R"({{"scene":"{}","scenes":[{}]}})", scene, ScenesText());
        }

        String State() const {
            return BECore::Tests::Require(StateText(Control()));
        }

        IControllableApp* _control = nullptr;
    };

    TEST_F(DemoGameControlTest, TheListedActionSwitchesAwayAndBack) {
        EXPECT_EQ(State(), StateOn("DemoScene"));
        EXPECT_EQ(BECore::Tests::Require(ActionsText(Control())), Format("[{},{},{},{},{},{},{}]", kToShowcase, kToBoard, kToPhysics, kToPhysics3D, kToMeadow, kToTerrain, ToStress()));

        const uint64_t before = Control().GetStateVersion();
        EXPECT_EQ(BECore::Tests::Require(PerformActionText(Control(), kToBoard)), R"({"scene":"BoardScene"})");
        EXPECT_EQ(GetScene().GetName(), DemoBoardNames::scene);
        EXPECT_EQ(State(), StateOn("BoardScene"));
        EXPECT_EQ(BECore::Tests::Require(ActionsText(Control())), Format("[{},{},{},{},{},{},{}]", kToShowcase, kToDemo, kToPhysics, kToPhysics3D, kToMeadow, kToTerrain, ToStress()));
        const uint64_t onBoard = Control().GetStateVersion();
        EXPECT_GT(onBoard, before);

        ASSERT_TRUE(PerformActionText(Control(), kToDemo).has_value());
        EXPECT_EQ(State(), StateOn("DemoScene"));
        EXPECT_GT(Control().GetStateVersion(), onBoard);
    }

    TEST_F(DemoGameControlTest, AChoiceOfTheDropdownMovesTheVersion) {
        const uint64_t before = Control().GetStateVersion();
        InputEvents::ActionEvent::Emit(DemoSwitcherNames::action, DemoBoardNames::scene);

        EXPECT_EQ(State(), StateOn("BoardScene"));
        EXPECT_GT(Control().GetStateVersion(), before);
    }

    TEST_F(DemoGameControlTest, ARefusedOrEmptyActionChangesNothing) {
        const uint64_t before = Control().GetStateVersion();
        const auto expectRefused = [&](const char* action, StringView code) {
            const auto outcome = PerformActionText(Control(), action);
            ASSERT_FALSE(outcome.has_value()) << action;
            EXPECT_EQ(StringView(outcome.error().code), code) << action;
        };
        expectRefused(R"({"scene":"NoSuchScene","type":"switch_scene"})", ControlErrors::kInvalidParams);
        expectRefused(R"({"type":"switch_scene"})", ControlErrors::kInvalidParams);
        expectRefused(R"({"scene":"BoardScene"})", ControlErrors::kInvalidParams);
        expectRefused(R"({"scene":"BoardScene","type":"jump"})", AppControlErrors::kIllegalAction);
        EXPECT_TRUE(PerformActionText(Control(), kToDemo).has_value()) << "the scene that shows is accepted";

        EXPECT_EQ(State(), StateOn("DemoScene"));
        EXPECT_EQ(Control().GetStateVersion(), before);
    }

    /// The scene of the file that a build without the RmlUi host cannot show: the list leaves it out and an action naming it is refused, not shown empty
    TEST_F(DemoGameControlTest, ASceneThatNeedsTheRmlUiHostIsListedAndSwitchedToOnlyWhereTheHostIs) {
        constexpr StringView kToRmlUi = R"({"scene":"StressRmlUi","type":"switch_scene"})";
        const bool listed = BECore::Tests::Require(ActionsText(Control())).find(kToRmlUi.data()) != String::npos;
        EXPECT_EQ(listed, DemoStressNames::hasRmlUiHost);
        EXPECT_NE(_manager->GetSceneByName(Stress::StressNames::rmlui), nullptr) << "the file has it in every build";

        const uint64_t before = Control().GetStateVersion();
        const auto outcome = PerformActionText(Control(), kToRmlUi.data());
        if (DemoStressNames::hasRmlUiHost) {
            EXPECT_TRUE(outcome.has_value());
            return;
        }
        ASSERT_FALSE(outcome.has_value());
        EXPECT_EQ(StringView(outcome.error().code), ControlErrors::kInvalidParams);
        EXPECT_NE(String(outcome.error().message).find("not offered by this build"), String::npos);
        EXPECT_EQ(GetScene().GetName(), DemoNames::scene);
        EXPECT_EQ(State(), StateOn("DemoScene"));
        EXPECT_EQ(Control().GetStateVersion(), before);

        InputEvents::ActionEvent::Emit(DemoSwitcherNames::action, Stress::StressNames::rmlui);
        EXPECT_EQ(GetScene().GetName(), DemoNames::scene) << "the dropdown's action is held to the same rule";
    }

    TEST_F(DemoGameControlTest, ResetShowsTheStartScene) {
        ASSERT_TRUE(PerformActionText(Control(), kToBoard).has_value());
        const uint64_t onBoard = Control().GetStateVersion();

        ASSERT_TRUE(ResetText(Control()).has_value());
        EXPECT_EQ(State(), StateOn("DemoScene"));
        EXPECT_GT(Control().GetStateVersion(), onBoard);
    }

    TEST_F(DemoGameControlTest, TheActionSwitchesToThe3DPhysicsSceneAndItsStateNamesIt) {
        EXPECT_EQ(BECore::Tests::Require(PerformActionText(Control(), kToPhysics3D)), R"({"scene":"DemoPhysics3D"})");

        EXPECT_EQ(GetScene().GetName(), DemoPhysics3DNames::scene);
        EXPECT_EQ(State(), StateOn("DemoPhysics3D"));
        EXPECT_EQ(BECore::Tests::Require(ActionsText(Control())), Format("[{},{},{},{},{},{},{}]", kToShowcase, kToDemo, kToBoard, kToPhysics, kToMeadow, kToTerrain, ToStress()));
    }

#if BE_WITH_EDITOR
    TEST_F(DemoGameControlTest, TheDemoAsksAgentsToEditItsContent) {
        EXPECT_TRUE(AppManager::GetInstance().GetActive()->AgentsEditContent());
    }
#endif

}  // namespace BECore::Demo::Tests
