#include <BECore/Reflection/Diff/ReflectedCompare.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIStrings.h>
#include <Common/Printers.h>
#include <Demo/DemoGame.h>
#include <Physics/PhysicsSimulation.h>
#include <Stress/Components/StressEntitiesComponent.h>
#include <Stress/Components/StressPhysicsComponent.h>
#include <Stress/Components/StressSpritesComponent.h>
#include <Stress/Components/StressStateComponent.h>
#include <Stress/Components/StressUiComponent.h>
#include <Stress/StressContext.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kSwitcherNode = "SceneSwitcher";
        constexpr const char* kFieldNode = "Field";
        constexpr int kFramesToBuild = 6;
        constexpr int kFramesAway = 12;

    }  // namespace

    /// The stress scenes of the shipped scene file: each has its state and the dropdown, builds its field with the small count when it shows
    /// and lets go of what runs outside it when another scene shows
    class DemoStressScenesTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            auto strings = XmlConfig::Create();
            const Path file = DemoRoot() / "config" / "UIStrings.xml";
            ASSERT_TRUE(strings.LoadFromFile(file)) << file.CStr();
            ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(strings.GetRoot()).empty());
            ASSERT_NO_FATAL_FAILURE(LoadScene());
        }

        void TearDown() override {
            DemoSceneFixture::TearDown();
            CoreManager::GetUIStrings().Clear();
        }

        DemoGame& Game() const {
            return BECore::Tests::Require(GameManager::GetInstance().GetActive()->Cast<DemoGame>());
        }

        Scene& SceneNamed(PoolString name) const {
            return BECore::Tests::Require(_manager->GetSceneByName(name));
        }

        void Frames(int frames) {
            for (int i = 0; i < frames; ++i) {
                Update();
            }
        }

        /// Shows @p name through the game and runs the frames that build its field
        void Show(PoolString name) {
            Game().SwitchScene(name);
            ASSERT_EQ(GetScene().GetName(), name);
            Frames(kFramesToBuild);
        }

        /// What the field of the shown stress scene holds: sprites, nodes, labels or balls
        size_t Built() const {
            const SceneNode& field = *BECore::Tests::FindNodeBelow(GetScene().GetRootNode(), kFieldNode);
            const PoolString name = GetScene().GetName();
            if (name == Stress::StressNames::sprites) {
                return field.GetComponent<Stress::StressSpritesComponent>()->GetObjectCount();
            }
            if (name == Stress::StressNames::entities) {
                return field.GetComponent<Stress::StressEntitiesComponent>()->GetEntityCount();
            }
            if (name == Stress::StressNames::ui) {
                return field.GetComponent<Stress::StressUiComponent>()->GetLabelCount();
            }
            return field.GetComponent<Stress::StressPhysicsComponent>()->GetBallCount();
        }

        UICanvasComponent& Switcher() const {
            return Component<UICanvasComponent>(kSwitcherNode);
        }

        /// Opens the dropdown of the shown scene and clicks the option of @p scene, then runs the frame that follows
        void Choose(PoolString scene) {
            ASSERT_NO_FATAL_FAILURE(ClickOn(Switcher(), kSwitcherNode));
            ASSERT_NO_FATAL_FAILURE(ClickOn(Switcher(), scene.CStr()));
            Update();
        }
    };

    TEST_F(DemoStressScenesTest, EveryStressSceneOfTheFileHasItsRowItsStateAndTheDropdown) {
        size_t stressScenes = 0;
        for (const auto& scene : _manager->GetScenes()) {
            if (!scene->GetName().ToStringView().starts_with("Stress")) {
                continue;
            }
            ++stressScenes;
            const DemoStressScene* const row = DemoStressNames::Find(scene->GetName());
            ASSERT_NE(row, nullptr) << scene->GetName().CStr() << " has no row in DemoStressNames";
            EXPECT_GE(row->cap, row->count);

            const SceneNode* const state = BECore::Tests::FindNodeBelow(scene->GetRootNode(), DemoStressNames::stateNode.View());
            ASSERT_NE(state, nullptr) << scene->GetName().CStr();
            const auto component = state->GetComponent<Stress::StressStateComponent>();
            ASSERT_TRUE(component) << scene->GetName().CStr();
            EXPECT_EQ(component->_count, row->count) << scene->GetName().CStr();
            EXPECT_NE(BECore::Tests::FindNodeBelow(scene->GetRootNode(), kSwitcherNode), nullptr) << scene->GetName().CStr();
        }
        EXPECT_EQ(stressScenes, std::size(DemoStressNames::scenes));
    }

    TEST_F(DemoStressScenesTest, TheGameShowsEachStressSceneWithItsSmallCountAndBackToTheDemo) {
        for (const DemoStressScene& row : DemoStressNames::scenes) {
            SCOPED_TRACE(row.scene.data());
            ASSERT_NO_FATAL_FAILURE(Show(PoolString::Intern(row.scene)));
            EXPECT_EQ(Built(), row.count);
            ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
        }
    }

    TEST_F(DemoStressScenesTest, TheDropdownShowsEachStressSceneWithItsSmallCountAndBack) {
        Update();
        for (const DemoStressScene& row : DemoStressNames::scenes) {
            SCOPED_TRACE(row.scene.data());
            const PoolString scene = PoolString::Intern(row.scene);
            ASSERT_NO_FATAL_FAILURE(Choose(scene));
            ASSERT_EQ(GetScene().GetName(), scene);
            Frames(kFramesToBuild);
            EXPECT_EQ(Built(), row.count);
            ASSERT_NO_FATAL_FAILURE(Choose(DemoNames::scene));
            ASSERT_EQ(GetScene().GetName(), DemoNames::scene);
        }
    }

    TEST_F(DemoStressScenesTest, LeavingTheEntitiesSceneEndsItsTweensAndShowingItBuildsThemAgain) {
        Frames(kFramesToBuild);
        const size_t before = CoreManager::GetTweens().GetActiveCount();

        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::entities));
        const size_t entities = Built();
        ASSERT_GT(entities, 0u);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), before + entities);

        ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), before);
        const SceneNode& field = *BECore::Tests::FindNodeBelow(SceneNamed(Stress::StressNames::entities).GetRootNode(), kFieldNode);
        EXPECT_TRUE(field.GetChildren().empty());

        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::entities));
        EXPECT_EQ(Built(), entities);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), before + entities);
    }

    TEST_F(DemoStressScenesTest, TheOtherStressScenesAreStillWhileAnotherSceneShows) {
        for (const PoolString scene : Vector<PoolString>{Stress::StressNames::sprites, Stress::StressNames::ui, Stress::StressNames::physics}) {
            SCOPED_TRACE(scene.CStr());
            ASSERT_NO_FATAL_FAILURE(Show(scene));
            const uint64_t shown = ReflectedHash(SceneNamed(scene));
            ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
            Frames(kFramesAway);
            EXPECT_EQ(ReflectedHash(SceneNamed(scene)), shown) << "the scene moved while it was not shown";
        }
    }

    TEST_F(DemoStressScenesTest, TheStressPhysicsWorldSimulatesWhenShownAfterTheDemoPhysics) {
        ASSERT_NO_FATAL_FAILURE(Show(DemoPhysicsNames::scene));
        Frames(kFramesAway);
        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::physics));
        Frames(kFramesAway);

        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        EXPECT_TRUE(report.built);
        // The balls and the box of the walls and the field's own body
        const SceneNode& field = *BECore::Tests::FindNodeBelow(GetScene().GetRootNode(), kFieldNode);
        EXPECT_GE(report.bodies, static_cast<int32_t>(field.GetChildren().size()));
        const auto firstBall = field.GetChildren().front()->GetComponent<TransformComponent>();
        const Vec2 start = firstBall->GetPosition2D();
        Frames(kFramesAway);
        EXPECT_NE(firstBall->GetPosition2D().y, start.y) << "the balls of the stress scene do not fall";
    }

}  // namespace BECore::Demo::Tests
