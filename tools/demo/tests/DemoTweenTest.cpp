#include <BECore/Animation/TweenManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <Demo/Components/DemoTweenComponent.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kMover = "SlidingStar";
        constexpr int kSomeFrames = 24;
        constexpr float kTolerance = 1e-3f;

    }  // namespace

    class DemoTweenTest : public DemoSceneFixture {
    protected:
        void Run(int frames) {
            for (int i = 0; i < frames; ++i) {
                Update();
            }
        }

        void SetAnimate(StringView value) {
            CoreManager::GetUIVars().Set(DemoNames::animateVar, value);
        }
    };

    TEST_F(DemoTweenTest, TheTweenMovesAndTurnsItsNodeAndKeepsAHandEdit) {
        LoadScene();
        auto& transform = Component<TransformComponent>(kMover);
        const float authoredX = transform.GetPosition2D().x;

        Run(kSomeFrames);
        const float added = transform.GetPosition2D().x - authoredX;
        ASSERT_GT(added, 1.0f);
        EXPECT_GT(transform.GetRotationDegrees(), 1.0f);
        const auto run = Component<DemoTweenComponent>(kMover).GetTween();
        ASSERT_TRUE(run);

        constexpr float kTyped = 300.0f;
        transform.SetPosition2D({kTyped, transform.GetPosition2D().y});  // a drag or a typed x in the editor
        Update();
        // One frame of the way further, from the typed value and not from the authored one
        const float nextAdded = added + (transform.GetPosition2D().x - kTyped);
        EXPECT_NE(transform.GetPosition2D().x, kTyped);
        EXPECT_GT(nextAdded, added);
        EXPECT_LT(nextAdded - added, Component<DemoTweenComponent>(kMover)._offsetX * 0.1f);
        EXPECT_EQ(Component<DemoTweenComponent>(kMover).GetTween(), run) << "an unchanged frame starts nothing";

        SetAnimate(DemoNames::off);
        Update();
        EXPECT_NEAR(transform.GetPosition2D().x, kTyped - added, kTolerance) << "the edit stays, without what the tween had added then";
    }

    TEST_F(DemoTweenTest, SwitchedOffItGivesTheAuthoredPlaceBack) {
        LoadScene();
        auto& transform = Component<TransformComponent>(kMover);
        const float x = transform.GetPosition2D().x;
        const float y = transform.GetPosition2D().y;
        const float rotation = transform.GetRotationDegrees();
        Run(kSomeFrames);
        ASSERT_NE(transform.GetPosition2D().x, x);

        SetAnimate(DemoNames::off);
        Update();
        EXPECT_EQ(transform.GetPosition2D().x, x);
        EXPECT_EQ(transform.GetPosition2D().y, y);
        EXPECT_EQ(transform.GetRotationDegrees(), rotation);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), kClipTweens);
        Run(kSomeFrames);
        EXPECT_EQ(transform.GetPosition2D().x, x);

        SetAnimate(DemoNames::on);
        Run(kSomeFrames);
        EXPECT_GT(transform.GetPosition2D().x, x);
    }

    TEST_F(DemoTweenTest, AnEditedDurationTakesEffect) {
        LoadScene();
        auto& transform = Component<TransformComponent>(kMover);
        auto& tween = Component<DemoTweenComponent>(kMover);
        const float authoredX = transform.GetPosition2D().x;
        Run(kSomeFrames);

        tween._duration = 0.5f;
        tween._ease = EaseType::Linear;
        Update();  // the new run starts at the authored place
        EXPECT_NEAR(transform.GetPosition2D().x, authoredX, kTolerance);
        Run(8);  // a quarter of a second: half of the new way
        EXPECT_NEAR(transform.GetPosition2D().x, authoredX + tween._offsetX * 0.5f, kTolerance);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 3u + kClipTweens) << "the old run is cancelled";
    }

    TEST_F(DemoTweenTest, ADestroyedSceneLeavesNoRunningTween) {
        LoadScene();
        Update();
        ASSERT_GT(CoreManager::GetTweens().GetActiveCount(), 0u);

        BECore::Tests::EngineEnvironment::UseSceneManager({});
        _manager.Reset();
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), 0u);
    }

}  // namespace BECore::Demo::Tests
