#include <BECore/Animation/TweenManager.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <Common/AllocCheck.h>
#include <Common/PoolCounters.h>
#include <Stress/Components/StressEntitiesComponent.h>
#include <Stress/StressNames.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    namespace {

        constexpr uint32_t kCount = 200;
        constexpr float kStep = 1.0f / 32.0f;
        /// A step that is longer than any orbit: every tween passes the end of a turn in it
        constexpr float kLongerThanAnOrbit = kOrbitMaxSeconds + 1.0f;
        /// Frames of kStep in the longest turn
        constexpr int kFramesOfALongestTurn = static_cast<int>(kOrbitMaxSeconds / kStep);

        uint32_t RgbOf(Color color) {
            return (uint32_t{color.r} << 16) | (uint32_t{color.g} << 8) | color.b;
        }

        TweenManager& Tweens() {
            return CoreManager::GetTweens();
        }

    }  // namespace

    class StressEntitiesTest : public StressSceneFixture {
    protected:
        void StartEntities(uint32_t count = kCount) {
            StartGame({"--stress-scene=entities", Format("--stress-count={}", count).c_str()});
            ASSERT_EQ(_manager->GetActiveScene()->GetName(), StressNames::entities);
        }

        void TearDown() override {
            StressSceneFixture::TearDown();
            Tweens().CancelAll();  // a failed test must not leave tweens for the next one
        }

        SceneNode& Field() const {
            return StressSceneFixture::Field("StressEntities");
        }

        StressEntitiesComponent& Component() const {
            auto component = Field().GetComponent<StressEntitiesComponent>();
            EXPECT_TRUE(component);
            return *component;
        }

        TransformComponent& Transform(size_t index) const {
            return *Field().GetChildren()[index]->GetComponent<TransformComponent>();
        }

        void ExpectOneStepToMoveEveryNode(size_t count) const {
            Vector<Vec2> before;
            for (size_t i = 0; i < count; ++i) {
                before.push_back(Transform(i).GetPosition2D());
            }

            Tweens().Advance(kStep);

            for (size_t i = 0; i < count; ++i) {
                EXPECT_TRUE(Transform(i).GetPosition2D() != before[i]) << i;
            }
        }
    };

    TEST_F(StressEntitiesTest, EveryNodeHasATransformAndARunningTween) {
        StartEntities();
        Update();

        EXPECT_EQ(Field().GetChildren().size(), size_t{kCount});
        EXPECT_EQ(Component().GetEntityCount(), size_t{kCount});
        EXPECT_EQ(Tweens().GetActiveCount(), size_t{kCount});
        for (const auto& node : Field().GetChildren()) {
            EXPECT_TRUE(node->GetComponent<TransformComponent>());
            EXPECT_EQ(node->GetComponents().size(), 1u) << "a transform and nothing else: nothing to draw";
        }
    }

    TEST_F(StressEntitiesTest, NothingIsDrawn) {
        StartEntities();
        Update();
        Draw();

        EXPECT_TRUE(_renderer->calls.empty());
    }

    TEST_F(StressEntitiesTest, MarkersGiveEveryNodeARectAndAQuadAndTheSceneDrawsThem) {
        StartEntities(40);
        Component()._markers = true;
        Update();
        Draw();

        for (const auto& node : Field().GetChildren()) {
            EXPECT_TRUE(node->GetComponent<TransformComponent>());
            EXPECT_TRUE(node->GetComponent<RectComponent>());
            EXPECT_TRUE(node->GetComponent<QuadRendererComponent>());
        }
        EXPECT_EQ(_renderer->calls.size(), 40u);
    }

    TEST_F(StressEntitiesTest, TheTurningNodesHaveABarOfAnotherColourAndTheOthersADot) {
        StartEntities(40);
        Component()._markers = true;
        Update();

        const auto& nodes = Field().GetChildren();
        const Vec2 dot = nodes[1]->GetComponent<RectComponent>()->GetSize();
        const Color dotColor = nodes[1]->GetComponent<QuadRendererComponent>()->_color;
        for (size_t i = 0; i < nodes.size(); ++i) {
            const Vec2 size = nodes[i]->GetComponent<RectComponent>()->GetSize();
            const Color color = nodes[i]->GetComponent<QuadRendererComponent>()->_color;
            if (i % kSpinEvery == 0) {
                EXPECT_GT(size.x, dot.x) << i;
                EXPECT_NE(RgbOf(color), RgbOf(dotColor)) << i;
            } else {
                EXPECT_TRUE(size == dot) << i;
                EXPECT_EQ(RgbOf(color), RgbOf(dotColor)) << i;
            }
        }
    }

    TEST_F(StressEntitiesTest, TheCentreOfAMarkerIsOnItsOrbit) {
        StartEntities(20);
        Component()._markers = true;
        Update();
        Tweens().Advance(kStep);

        const FieldView view{GetScene("StressEntities").GetViewWidth(), GetScene("StressEntities").GetViewHeight()};
        for (uint32_t i = 0; i < 20; ++i) {
            const EntityOrbit orbit = OrbitOf(i, view);
            const Optional<NodeBox> box = FindNodeBox(*Field().GetChildren()[i]);
            ASSERT_TRUE(box) << i;
            const Rect bounds = box->GetBounds();
            const float dx = bounds.x + 0.5f * bounds.w - orbit.centerX;
            const float dy = bounds.y + 0.5f * bounds.h - orbit.centerY;
            EXPECT_NEAR(std::sqrt(dx * dx + dy * dy), orbit.radius, 0.01f) << i;
        }
    }

    TEST_F(StressEntitiesTest, TogglingTheMarkersWhileRunningRemakesTheNodesWithTheSameCounts) {
        StartEntities(40);
        Update();
        ASSERT_FALSE(Field().GetChildren()[0]->GetComponent<QuadRendererComponent>());

        Component()._markers = true;
        Update();
        EXPECT_EQ(Field().GetChildren().size(), 40u);
        EXPECT_EQ(Component().GetEntityCount(), 40u);
        EXPECT_EQ(Tweens().GetActiveCount(), 40u);
        for (const auto& node : Field().GetChildren()) {
            EXPECT_TRUE(node->GetComponent<QuadRendererComponent>());
        }

        Component()._markers = false;
        Update();
        EXPECT_EQ(Field().GetChildren().size(), 40u);
        EXPECT_EQ(Tweens().GetActiveCount(), 40u);
        for (const auto& node : Field().GetChildren()) {
            EXPECT_EQ(node->GetComponents().size(), 1u);
        }
    }

    TEST_F(StressEntitiesTest, ASteadyFrameWithMarkersAllocatesNothing) {
        StartEntities();
        Component()._markers = true;
        const auto frames = [this](int count) {
            for (int frame = 0; frame < count; ++frame) {
                Update();
                Tweens().Advance(kStep);
            }
        };
        frames(3 * kFramesOfALongestTurn);
        const uint64_t handles = BECore::Tests::PoolAllocations("TweenHandle");

        const BECore::Tests::AllocCount allocated = BECore::Tests::CountAllocations([&] { frames(kFramesOfALongestTurn); });

        EXPECT_EQ(BECore::Tests::PoolAllocations("TweenHandle"), handles) << "no tween was started again";
        if constexpr (BECore::AllocTracker::kEnabled) {
            EXPECT_EQ(allocated.count, 0u) << allocated.bytes << " bytes";
        } else {
            GTEST_SKIP() << BECore::Tests::kNoAllocTracker;
        }
    }

    TEST_F(StressEntitiesTest, GrowAddsOnlyAndShrinkCancelsTheTailsTweens) {
        StartEntities(100);
        Update();
        Vector<const SceneNode*> first;
        for (size_t i = 0; i < 10; ++i) {
            first.push_back(Field().GetChildren()[i].Get());
        }

        SetCount(300);
        Update();
        EXPECT_EQ(Field().GetChildren().size(), 300u);
        EXPECT_EQ(Tweens().GetActiveCount(), 300u);
        for (size_t i = 0; i < first.size(); ++i) {
            EXPECT_EQ(Field().GetChildren()[i].Get(), first[i]) << i;
        }

        SetCount(40);
        Update();
        EXPECT_EQ(Field().GetChildren().size(), 40u);
        EXPECT_EQ(Tweens().GetActiveCount(), 40u) << "the count of the tweens drops with the nodes";
        for (size_t i = 0; i < first.size(); ++i) {
            EXPECT_EQ(Field().GetChildren()[i].Get(), first[i]) << i;
        }

        SetCount(0);
        Update();
        EXPECT_TRUE(Field().GetChildren().empty());
        EXPECT_EQ(Tweens().GetActiveCount(), 0u);
    }

    TEST_F(StressEntitiesTest, TheNodesMoveAfterTheTweensAdvance) {
        StartEntities(50);
        Update();
        Tweens().Advance(kStep);  // the first step writes the positions

        ExpectOneStepToMoveEveryNode(50);
    }

    TEST_F(StressEntitiesTest, ANodeStaysOnItsOrbit) {
        StartEntities(20);
        Update();
        for (int step = 0; step < 100; ++step) {
            Tweens().Advance(kStep);
        }
        const FieldView view{GetScene("StressEntities").GetViewWidth(), GetScene("StressEntities").GetViewHeight()};
        for (uint32_t i = 0; i < 20; ++i) {
            const EntityOrbit orbit = OrbitOf(i, view);
            const Vec2 position = Transform(i).GetPosition2D();
            const float dx = position.x - orbit.centerX;
            const float dy = position.y - orbit.centerY;
            EXPECT_NEAR(std::sqrt(dx * dx + dy * dy), orbit.radius, 0.01f) << i;
        }
    }

    TEST_F(StressEntitiesTest, TheNodesKeepMovingAfterTheirTurnsEnd) {
        StartEntities(50);
        Update();

        Tweens().Advance(kLongerThanAnOrbit);
        for (int frame = 0; frame < 2 * kFramesOfALongestTurn; ++frame) {
            Tweens().Advance(kStep);
        }
        ASSERT_EQ(Tweens().GetActiveCount(), 50u);
        ExpectOneStepToMoveEveryNode(50);
    }

    TEST_F(StressEntitiesTest, ASteadyFrameStartsNoTweenAndAllocatesNothing) {
        StartEntities();
        const auto frames = [this](int count) {
            for (int frame = 0; frame < count; ++frame) {
                Update();
                Tweens().Advance(kStep);
            }
        };
        frames(3 * kFramesOfALongestTurn);  // the field and every list of the frame have their size
        const uint64_t handles = BECore::Tests::PoolAllocations("TweenHandle");
        ASSERT_NE(handles, 0u);

        const BECore::Tests::AllocCount allocated = BECore::Tests::CountAllocations([&] { frames(kFramesOfALongestTurn); });

        EXPECT_EQ(BECore::Tests::PoolAllocations("TweenHandle"), handles) << "no tween was started again";
        if constexpr (BECore::AllocTracker::kEnabled) {
            EXPECT_EQ(allocated.count, 0u) << allocated.bytes << " bytes";
        } else {
            GTEST_SKIP() << BECore::Tests::kNoAllocTracker;
        }
    }

    TEST_F(StressEntitiesTest, EveryKthNodeTurnsOnUpdate) {
        StartEntities(40);
        Update();
        Update();

        for (size_t i = 0; i < 40; ++i) {
            if (i % kSpinEvery == 0) {
                EXPECT_GT(Transform(i).GetRotationDegrees(), 0.0f) << i;
            } else {
                EXPECT_EQ(Transform(i).GetRotationDegrees(), 0.0f) << i;
            }
        }
    }

    TEST_F(StressEntitiesTest, AGameThatIsNotActiveBuildsNothing) {
        StartEntities();
        AppManager::GetInstance().Shutdown();
        Update();

        EXPECT_TRUE(Field().GetChildren().empty());
        EXPECT_EQ(Tweens().GetActiveCount(), 0u);
    }

    TEST_F(StressEntitiesTest, AStateComponentBuildsTheFieldWithoutTheStressGame) {
        StartEntities();
        AppManager::GetInstance().Shutdown();
        const IntrusivePtr<StressStateComponent> state = AddStateComponent("StressEntities", 40);
        Update();

        EXPECT_EQ(Field().GetChildren().size(), 40u);
        EXPECT_EQ(Tweens().GetActiveCount(), 40u);

        state->_count = 25;
        state->OnPropertyWritten("count");
        Update();

        EXPECT_EQ(Field().GetChildren().size(), 25u);
        EXPECT_EQ(Tweens().GetActiveCount(), 25u);
    }

    TEST_F(StressEntitiesTest, AnotherActiveSceneDoesNotBuildTheField) {
        StartEntities();
        _manager->SetActiveScene(StressNames::sprites);
        Update();

        EXPECT_TRUE(Field().GetChildren().empty());
        EXPECT_EQ(Tweens().GetActiveCount(), 0u);
    }

    TEST_F(StressEntitiesTest, DestroyingTheSceneLeavesNoTween) {
        StartEntities();
        Update();
        Tweens().Advance(kStep);
        ASSERT_EQ(Tweens().GetActiveCount(), size_t{kCount});

        BECore::Tests::EngineEnvironment::UseSceneManager({});
        AppManager::GetInstance().Shutdown();
        _manager.Reset();

        EXPECT_EQ(Tweens().GetActiveCount(), 0u);
    }

}  // namespace BECore::Stress::Tests
