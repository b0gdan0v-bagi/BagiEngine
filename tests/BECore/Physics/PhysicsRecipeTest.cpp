// The scripts of the physics recipes of the guide a model reads (tools/control/guide/scripts.md), run as they are written there

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/InputMap.h>
#include <BECore/Math/Angles.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <Physics/Components/CharacterControllerComponent.h>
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

            /// The local position of the node @p name
            Vec3 Position(StringView name) {
                return Require(Node(name).GetComponent<TransformComponent>()).GetPosition();
            }

            static void Press(SDL_Scancode scancode, SDL_Keycode key) {
                CoreManager::GetInputMap().DispatchKeyDown(scancode, key, SDL_KMOD_NONE, false, InputSource::Control);
            }

            static void Release(SDL_Scancode scancode, SDL_Keycode key) {
                CoreManager::GetInputMap().DispatchKeyUp(scancode, key, SDL_KMOD_NONE, InputSource::Control);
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
        const Vec3 rest = Position("Ball");

        Press(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        Run(64);
        Release(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        ASSERT_EQ(Script("Ball")._error, "");
        EXPECT_GT(Position("Ball").x, rest.x + 20.0f);
        EXPECT_NEAR(Position("Ball").y, rest.y, 2.0f);

        Press(SDL_SCANCODE_SPACE, SDLK_SPACE);
        Release(SDL_SCANCODE_SPACE, SDLK_SPACE);
        Run(16);
        ASSERT_EQ(Script("Ball")._error, "");
        EXPECT_LT(Position("Ball").y, rest.y - 20.0f);

        // In the air a press gives nothing
        RigidBodyComponent& body = Require(Node("Ball").GetComponent<RigidBodyComponent>());
        const float falling = body.GetLinearVelocity().y;
        Press(SDL_SCANCODE_SPACE, SDLK_SPACE);
        Frame();
        EXPECT_GT(body.GetLinearVelocity().y, falling);
    }

    TEST_F(PhysicsRecipeTest, TheHeroOfTheRecipesStopsAtAWallJumpsOnceAndItsCameraComesNearerBeforeAWall) {
        const String hero = RecipeScript("## Third-person hero: the walk\n");
        const String follow = RecipeScript("## Third-person hero: the camera\n");
        WriteFile(_dir / "hero.luau", StringView(hero));
        WriteFile(_dir / "follow.luau", StringView(follow));
        // One wall on the right with its face at x = 3, one on the camera's side with its face at z = 8
        Load(Format(R"({}{}
            <node name="Side"><components><component type="TransformComponent" x="3.5" y="2"/><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="BoxColliderComponent"><size x="1" y="4" z="20"/></component></components></node>
            <node name="Back"><components><component type="TransformComponent" y="4" z="8.5"/><component type="RigidBodyComponent" bodyType="Static"/>
                <component type="BoxColliderComponent"><size x="20" y="8" z="1"/></component></components></node>
            <node name="Hero"><components><component type="TransformComponent" y="0.9"/><component type="ScriptComponent" script="{}"/>
                <component type="CharacterControllerComponent"/><component type="CapsuleColliderComponent" radius="0.3" height="1.8"/></components></node>
            <node name="Pivot"><components><component type="TransformComponent"><rotation x="-0.130526" y="0" z="0" w="0.991445"/></component>
                <component type="ScriptComponent" script="{}"/></components><children>
                <node name="Camera"><components><component type="TransformComponent"/><component type="Camera3DComponent"/></components></node></children></node>)",
                    kWorld3D, ContactFloor3D(), VirtualPath("hero.luau"), VirtualPath("follow.luau")));
        Run(32);
        ASSERT_EQ(Script("Hero")._error, "");
        ASSERT_EQ(Script("Pivot")._error, "");
        EXPECT_NEAR(Position("Camera").z, 6.0f, 0.001f);

        Press(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        Run(96);
        Release(SDL_SCANCODE_RIGHT, SDLK_RIGHT);
        EXPECT_NEAR(Position("Hero").x, 2.7f, 0.05f);

        // Down is towards the camera and the wall behind it
        Press(SDL_SCANCODE_DOWN, SDLK_DOWN);
        Run(96);
        Release(SDL_SCANCODE_DOWN, SDLK_DOWN);
        Run(4);
        const Vec3 stood = Position("Hero");
        EXPECT_NEAR(stood.z, 6.0f, 0.3f);
        EXPECT_NEAR(Position("Pivot").x, stood.x, 0.001f);
        EXPECT_NEAR(Position("Pivot").y, stood.y + 0.7f, 0.001f);
        EXPECT_NEAR(Position("Pivot").z, stood.z, 0.001f);
        // The swept sphere stops short of the wall by its radius, on a line that rises with the pivot's tilt
        EXPECT_NEAR(Position("Camera").z, (8.0f - 0.2f - stood.z) / std::cos(15.0f * kDegreesToRadians), 0.05f);

        const CharacterControllerComponent& body = Require(Node("Hero").GetComponent<CharacterControllerComponent>());
        Press(SDL_SCANCODE_SPACE, SDLK_SPACE);
        Release(SDL_SCANCODE_SPACE, SDLK_SPACE);
        // Past the top of the jump and still well above the floor
        Run(40);
        EXPECT_GT(Position("Hero").y, stood.y + 0.5f);
        const float falling = body.GetVelocity().y;
        EXPECT_LT(falling, 0.0f);
        Press(SDL_SCANCODE_SPACE, SDLK_SPACE);
        Run(2);
        EXPECT_LT(body.GetVelocity().y, falling);

        EXPECT_EQ(Script("Hero")._error, "");
        EXPECT_EQ(Script("Pivot")._error, "");
    }

}  // namespace BECore::Tests
