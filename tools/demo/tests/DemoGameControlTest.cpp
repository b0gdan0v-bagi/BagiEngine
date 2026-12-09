#include <Common/Printers.h>
#include <Events/InputEvents.h>
#include <Games/GameText.h>
#include <Games/IControllableGame.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kStateOnDemo = R"({"scene":"DemoScene","scenes":["DemoScene","BoardScene","DemoPhysics","StressSprites","StressEntities","StressUi","StressPhysics"]})";
        constexpr const char* kStateOnBoard = R"({"scene":"BoardScene","scenes":["DemoScene","BoardScene","DemoPhysics","StressSprites","StressEntities","StressUi","StressPhysics"]})";
        constexpr const char* kToBoard = R"({"scene":"BoardScene","type":"switch_scene"})";
        constexpr const char* kToDemo = R"({"scene":"DemoScene","type":"switch_scene"})";
        constexpr const char* kToPhysics = R"({"scene":"DemoPhysics","type":"switch_scene"})";

        /// The switch actions of the stress scenes, which every list of the demo's own scenes ends with
        constexpr const char* kToStress =
            R"({"scene":"StressSprites","type":"switch_scene"},{"scene":"StressEntities","type":"switch_scene"},{"scene":"StressUi","type":"switch_scene"},{"scene":"StressPhysics","type":"switch_scene"})";

    }  // namespace

    /// The control API of the demo over the shipped scenes
    class DemoGameControlTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            LoadScene();
            const auto game = GameManager::GetInstance().GetActive();
            ASSERT_NE(game, nullptr);
            _control = game->AsControllable();
            ASSERT_NE(_control, nullptr);
        }

        IControllableGame& Control() const {
            return *_control;
        }

        String State() const {
            return BECore::Tests::Require(StateText(Control()));
        }

        IControllableGame* _control = nullptr;
    };

    TEST_F(DemoGameControlTest, TheListedActionSwitchesAwayAndBack) {
        EXPECT_EQ(State(), kStateOnDemo);
        EXPECT_EQ(BECore::Tests::Require(ActionsText(Control())), Format("[{},{},{}]", kToBoard, kToPhysics, kToStress));

        const uint64_t before = Control().GetStateVersion();
        EXPECT_EQ(BECore::Tests::Require(PerformActionText(Control(), kToBoard)), R"({"scene":"BoardScene"})");
        EXPECT_EQ(GetScene().GetName(), DemoBoardNames::scene);
        EXPECT_EQ(State(), kStateOnBoard);
        EXPECT_EQ(BECore::Tests::Require(ActionsText(Control())), Format("[{},{},{}]", kToDemo, kToPhysics, kToStress));
        const uint64_t onBoard = Control().GetStateVersion();
        EXPECT_GT(onBoard, before);

        ASSERT_TRUE(PerformActionText(Control(), kToDemo).has_value());
        EXPECT_EQ(State(), kStateOnDemo);
        EXPECT_GT(Control().GetStateVersion(), onBoard);
    }

    TEST_F(DemoGameControlTest, AChoiceOfTheDropdownMovesTheVersion) {
        const uint64_t before = Control().GetStateVersion();
        InputEvents::ActionEvent::Emit(DemoSwitcherNames::action, DemoBoardNames::scene);

        EXPECT_EQ(State(), kStateOnBoard);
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
        expectRefused(R"({"scene":"BoardScene","type":"jump"})", GameControlErrors::kIllegalAction);
        EXPECT_TRUE(PerformActionText(Control(), kToDemo).has_value()) << "the scene that shows is accepted";

        EXPECT_EQ(State(), kStateOnDemo);
        EXPECT_EQ(Control().GetStateVersion(), before);
    }

    TEST_F(DemoGameControlTest, ResetShowsTheStartScene) {
        ASSERT_TRUE(PerformActionText(Control(), kToBoard).has_value());
        const uint64_t onBoard = Control().GetStateVersion();

        ASSERT_TRUE(ResetText(Control()).has_value());
        EXPECT_EQ(State(), kStateOnDemo);
        EXPECT_GT(Control().GetStateVersion(), onBoard);
    }

}  // namespace BECore::Demo::Tests
