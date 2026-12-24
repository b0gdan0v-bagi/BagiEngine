// The script of the recipe "Roll a ball" of the guide a model reads (tools/control/guide/scripts.md), run as it is written there

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class PhysicsRecipeTest : public ScriptSceneTest {
        protected:
            PhysicsRecipeTest() : ScriptSceneTest("physics_recipe") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                CoreManager::GetInputMap().Reload();
            }

            void TearDown() override {
                CoreManager::GetInputMap().ReleaseAll();
                ScriptSceneTest::TearDown();
            }

            /// The first Luau block below the heading @p title of the guide topic of scripts
            static String RecipeScript(StringView title) {
                const Path guide = Path(__FILE__).Parent().Parent().Parent().Parent() / "tools" / "control" / "guide" / "scripts.md";
                const String text = ReadFile(guide);
                constexpr StringView kOpen = "```lua\n";
                const size_t heading = text.find(String(title.data(), title.size()));
                const size_t open = heading == String::npos ? String::npos : text.find(kOpen.data(), heading);
                const size_t close = open == String::npos ? String::npos : text.find("\n```", open + kOpen.size());
                EXPECT_NE(close, String::npos) << "no script below the heading";
                return close == String::npos ? String() : text.substr(open + kOpen.size(), close - open - kOpen.size());
            }

            void Run(int frames) {
                for (int i = 0; i < frames; ++i) {
                    Frame();
                }
            }

            Vec3 Position() {
                return Require(Node("Ball").GetComponent<TransformComponent>()).GetPosition();
            }
        };

    }  // namespace

    TEST_F(PhysicsRecipeTest, TheBallOfTheRecipeRollsByTheAxisAndJumpsOnce) {
        const String script = RecipeScript("## Roll a ball\n");
        WriteFile(_dir / "ball.luau", StringView(script));
        // The floor's top is where the ball's box ends
        Load(Format(
            R"(<node name="World"><components><component type="PhysicsWorld2DComponent"/></components></node>{}<node name="Floor"><components><component type="TransformComponent" x="-2000" y="40"/><component type="RectComponent" width="4000" height="40"/><component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent"/></components></node>)",
            ScriptNode("Ball", "ball.luau", R"(<component type="RectComponent" width="40" height="40"/><component type="RigidBodyComponent"/><component type="SphereColliderComponent"/>)")));
        Run(32);
        const Vec3 rest = Position();

        CoreManager::GetInputMap().DispatchKeyDown(SDL_SCANCODE_RIGHT, SDLK_RIGHT, SDL_KMOD_NONE, false, InputSource::Control);
        Run(64);
        CoreManager::GetInputMap().DispatchKeyUp(SDL_SCANCODE_RIGHT, SDLK_RIGHT, SDL_KMOD_NONE, InputSource::Control);
        ASSERT_EQ(Script("Ball")._error, "");
        EXPECT_GT(Position().x, rest.x + 20.0f);
        EXPECT_NEAR(Position().y, rest.y, 2.0f);

        CoreManager::GetInputMap().DispatchKeyDown(SDL_SCANCODE_SPACE, SDLK_SPACE, SDL_KMOD_NONE, false, InputSource::Control);
        CoreManager::GetInputMap().DispatchKeyUp(SDL_SCANCODE_SPACE, SDLK_SPACE, SDL_KMOD_NONE, InputSource::Control);
        Run(16);
        ASSERT_EQ(Script("Ball")._error, "");
        EXPECT_LT(Position().y, rest.y - 20.0f);

        // In the air a press gives nothing
        RigidBodyComponent& body = Require(Node("Ball").GetComponent<RigidBodyComponent>());
        const float falling = body.GetLinearVelocity().y;
        CoreManager::GetInputMap().DispatchKeyDown(SDL_SCANCODE_SPACE, SDLK_SPACE, SDL_KMOD_NONE, false, InputSource::Control);
        Frame();
        EXPECT_GT(body.GetLinearVelocity().y, falling);
    }

}  // namespace BECore::Tests
