#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UIStrings.h>
#include <Common/Printers.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kSwitcherNode = "SceneSwitcher";

    }  // namespace

    /// The scene dropdown of the shipped scenes: what it lists and that a choice, made with the pointer, changes the scene
    class DemoSceneSwitchTest : public DemoSceneFixture {
    protected:
        void TearDown() override {
            DemoSceneFixture::TearDown();
            // The board scene's panel was drawn with no string table, and the keys it missed are recorded for the whole process
            CoreManager::GetUIStrings().Clear();
        }

        UICanvasComponent& Switcher() const {
            return Component<UICanvasComponent>(kSwitcherNode);
        }

        UIDropdown& Dropdown() const {
            return BECore::Tests::Require(ElementOf(Switcher(), kSwitcherNode).Cast<UIDropdown>());
        }

        /// The active scene's dropdown offers every loaded scene this build offers, in the file's order, with the active one chosen
        void ExpectShowsTheActiveScene() const {
            Vector<PoolString> offered;
            for (const auto& scene : _manager->GetScenes()) {
                if (DemoStressNames::IsOffered(scene->GetName())) {
                    offered.push_back(scene->GetName());
                }
            }
            const UIDropdown& dropdown = Dropdown();
            ASSERT_EQ(dropdown.children.size(), offered.size());
            for (size_t i = 0; i < offered.size(); ++i) {
                const UIInputClicker& clicker = BECore::Tests::Require(dropdown.children[i]->GetComponent<UIInputClicker>());
                EXPECT_EQ(clicker.value, offered[i]);
            }
            const UIElement& chosen = BECore::Tests::Require(dropdown.FindChosenOption());
            EXPECT_EQ(chosen.name, GetScene().GetName());
        }

        /// Opens the active scene's dropdown and clicks the option of @p scene, then runs the frame that follows. Use through ASSERT_NO_FATAL_FAILURE.
        void Choose(PoolString scene) {
            ASSERT_NO_FATAL_FAILURE(ClickOn(Switcher(), kSwitcherNode));
            ASSERT_TRUE(Dropdown().IsPopupOpen());
            ASSERT_NO_FATAL_FAILURE(ClickOn(Switcher(), scene.CStr()));
            Update();
        }
    };

    TEST_F(DemoSceneSwitchTest, EveryShippedSceneHoldsTheSwitcher) {
        LoadScene();
        ASSERT_GT(_manager->GetScenes().size(), 1u);
        for (const auto& scene : _manager->GetScenes()) {
            SceneNode* node = BECore::Tests::FindNodeBelow(scene->GetRootNode(), kSwitcherNode);
            EXPECT_NE(node, nullptr) << scene->GetName().CStr();
        }
    }

    TEST_F(DemoSceneSwitchTest, AChoiceSwitchesTheSceneAndBack) {
        LoadScene();
        Update();
        ASSERT_EQ(GetScene().GetName(), DemoNames::scene);
        ASSERT_NO_FATAL_FAILURE(ExpectShowsTheActiveScene());

        ASSERT_NO_FATAL_FAILURE(Choose(DemoBoardNames::scene));
        ASSERT_EQ(GetScene().GetName(), DemoBoardNames::scene);
        ASSERT_NO_FATAL_FAILURE(ExpectShowsTheActiveScene());

        ASSERT_NO_FATAL_FAILURE(Choose(DemoNames::scene));
        ASSERT_EQ(GetScene().GetName(), DemoNames::scene);
        ASSERT_NO_FATAL_FAILURE(ExpectShowsTheActiveScene());
    }

    TEST_F(DemoSceneSwitchTest, AChoiceSwitchesToThe3DPhysicsSceneAndBack) {
        LoadScene();
        Update();

        ASSERT_NO_FATAL_FAILURE(Choose(DemoPhysics3DNames::scene));
        ASSERT_EQ(GetScene().GetName(), DemoPhysics3DNames::scene);
        ASSERT_NO_FATAL_FAILURE(ExpectShowsTheActiveScene());

        ASSERT_NO_FATAL_FAILURE(Choose(DemoNames::scene));
        ASSERT_EQ(GetScene().GetName(), DemoNames::scene);
    }

}  // namespace BECore::Demo::Tests
