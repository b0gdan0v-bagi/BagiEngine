#include <BECore/AgentEditTestScene.h>
#include <BECore/FakeControlEndpoint.h>
#include <Common/EngineEnvironment.h>
#include <Widgets/RemoteEditor/RemoteSession.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/Terminal/TerminalRevert.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTab = "terminal-1";
        constexpr StringView kOtherTab = "terminal-2";
        constexpr StringView kPerson = "editor";
        constexpr StringView kRemoteAddress = "ws://127.0.0.1:8765";

    }  // namespace

    /// The rule of a tab's Revert over the real edit history of a scene, whose steps name their author as the control API does
    class TerminalRevertTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        size_t Find(StringView client = kTab) {
            return FindRevertableSteps(AgentEditTestScene::History(), &_scene.GetScene(), client);
        }

        AgentEditTestScene _scene;
    };

    TEST_F(TerminalRevertTest, OneStepOfTheClientIsOneAndTwoInARowAreTwo) {
        EXPECT_EQ(Find(), 0u) << "an empty history";
        _scene.AddStep("A", kTab);
        EXPECT_EQ(Find(), 1u);
        _scene.AddStep("B", kTab);
        EXPECT_EQ(Find(), 2u);
    }

    TEST_F(TerminalRevertTest, APersonsStepBetweenTwoEndsTheRunAtTheNewestOnly) {
        _scene.AddStep("A", kTab);
        _scene.AddStep("Mine", kPerson);
        _scene.AddStep("B", kTab);
        EXPECT_EQ(Find(), 1u);
    }

    TEST_F(TerminalRevertTest, AStepOfAnotherAuthorOnTopIsZero) {
        _scene.AddStep("A", kTab);
        _scene.AddStep("Mine", kPerson);
        EXPECT_EQ(Find(), 0u);

        _scene.AddStep("Theirs", kOtherTab);
        EXPECT_EQ(Find(), 0u) << "another tab's step is not this tab's";
        EXPECT_EQ(Find(kOtherTab), 1u);
    }

    TEST_F(TerminalRevertTest, AKeptStepEndsTheRun) {
        _scene.AddStep("A", kTab);
        _scene.AddStep("B", kTab);
        AgentEditTestScene::History().MarkKept(0, 1);
        EXPECT_EQ(Find(), 1u);
        AgentEditTestScene::History().MarkKept(1, 1);
        EXPECT_EQ(Find(), 0u);
    }

    TEST_F(TerminalRevertTest, AnUndoneStepIsNotCounted) {
        _scene.AddStep("A", kTab);
        _scene.AddStep("B", kTab);
        ASSERT_EQ(AgentEditTestScene::History().Undo(_scene.GetScene()), EditResult::Applied);
        EXPECT_EQ(Find(), 1u);
        ASSERT_EQ(AgentEditTestScene::History().Undo(_scene.GetScene()), EditResult::Applied);
        EXPECT_EQ(Find(), 0u);
    }

    TEST_F(TerminalRevertTest, AnOpenGroupIsZero) {
        _scene.AddStep("A", kTab);
        ASSERT_EQ(Find(), 1u);
        AgentEditTestScene::History().BeginGroup(_scene.GetScene(), "Agent terminal-1");
        EXPECT_EQ(Find(), 0u);
        AgentEditTestScene::History().EndGroup();
        EXPECT_EQ(Find(), 1u);
    }

    TEST_F(TerminalRevertTest, AHistoryBoundToAnotherSceneIsZero) {
        _scene.AddStep("A", kTab);
        ASSERT_EQ(Find(), 1u);
        AgentEditTestScene other;  // clears the history and takes the author source: bind it to its scene with a step of its own
        other.AddStep("B", kTab);
        EXPECT_EQ(FindRevertableSteps(AgentEditTestScene::History(), &_scene.GetScene(), kTab), 0u);
        EXPECT_EQ(FindRevertableSteps(AgentEditTestScene::History(), &other.GetScene(), kTab), 1u);
    }

    TEST_F(TerminalRevertTest, NoSceneAndNoClientNameAreZero) {
        _scene.AddStep("A", kTab);
        EXPECT_EQ(FindRevertableSteps(AgentEditTestScene::History(), nullptr, kTab), 0u);
        EXPECT_EQ(Find(""), 0u);
    }

    TEST_F(TerminalRevertTest, ARemoteProgramAttachedIsZero) {
        _scene.AddStep("A", kTab);
        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession remote(endpoint.Factory());
        const RemoteSessionHandle handle = RemoteSessionRegistry::GetInstance().Register(remote);
        ASSERT_TRUE(remote.Attach(kRemoteAddress).has_value());
        EXPECT_EQ(Find(), 0u);

        remote.Detach();
        EXPECT_EQ(Find(), 1u);
    }

    TEST_F(TerminalRevertTest, RevertTakesTheRunBackAndLeavesItInRedo) {
        _scene.AddStep("Mine", kPerson);
        _scene.AddStep("A", kTab);
        _scene.AddStep("B", kTab);
        const size_t count = Find();
        ASSERT_EQ(count, 2u);

        EXPECT_TRUE(RevertClientSteps(AgentEditTestScene::History(), _scene.GetScene(), count));

        EXPECT_EQ(_scene.Find("A"), nullptr);
        EXPECT_EQ(_scene.Find("B"), nullptr);
        EXPECT_NE(_scene.Find("Mine"), nullptr) << "the person's step below the run stays";
        EXPECT_EQ(AgentEditTestScene::History().GetSteps().GetPosition(), 1u);
        EXPECT_EQ(Find(), 0u);

        ASSERT_EQ(AgentEditTestScene::History().JumpTo(_scene.GetScene(), 3), EditResult::Applied);
        EXPECT_NE(_scene.Find("A"), nullptr);
        EXPECT_NE(_scene.Find("B"), nullptr);
    }

    TEST_F(TerminalRevertTest, RevertOfNothingOrOfMoreThanTheHistoryHoldsDoesNothing) {
        _scene.AddStep("A", kTab);
        EXPECT_FALSE(RevertClientSteps(AgentEditTestScene::History(), _scene.GetScene(), 0));
        EXPECT_FALSE(RevertClientSteps(AgentEditTestScene::History(), _scene.GetScene(), 2));
        EXPECT_NE(_scene.Find("A"), nullptr);
    }

}  // namespace BECore::Tests
