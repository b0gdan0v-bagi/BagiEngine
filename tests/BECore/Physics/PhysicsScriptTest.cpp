// The vectors of the physics components as a script and a write by name take them

#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/ScriptSceneFixture.h>
#include <LuauHost/ScriptComponent.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class PhysicsScriptTest : public ScriptSceneTest {
        protected:
            PhysicsScriptTest() : ScriptSceneTest("physics_script") {}

            void LoadBody(const char* script) {
                Load(Format(
                    R"(<node name="World"><components><component type="PhysicsWorld2DComponent"/></components></node>{})",
                    ScriptNode("Ball", script,
                               R"(<component type="RectComponent" width="40" height="40"/><component type="RigidBodyComponent" bodyType="Kinematic"/><component type="SphereColliderComponent"/>)")));
            }
        };

    }  // namespace

    TEST_F(PhysicsScriptTest, AScriptWritesAndReadsAVelocityWholeAndTheBodyMoves) {
        WriteScript("velocity.luau", R"(
function S:start()
    local body = self:component('RigidBodyComponent')
    body.linearVelocity = vector.create(64, 0, 0)
    local read = body.linearVelocity
    self:note(typeof(read) .. ":" .. read.x .. "," .. read.y .. "," .. read.z)
end)");
        LoadBody("velocity.luau");

        for (int i = 0; i < 64; ++i) {
            Frame();
        }

        EXPECT_EQ(Script("Ball")._error, "");
        EXPECT_EQ(TakeNotes(), "vector:64,0,0");
        EXPECT_NEAR(Require(Node("Ball").FindTransform()).GetPosition2D().x, 64.0f, 2.0f);
    }

    TEST_F(PhysicsScriptTest, TheZOfAVectorIsWrittenByPathWhileItIsZero) {
        WriteScript("spin.luau", "function S:start() bagi.set(self:component('RigidBodyComponent'), 'angularVelocity.z', 2) end");
        LoadBody("spin.luau");

        Frame();

        EXPECT_EQ(Script("Ball")._error, "");
        RigidBodyComponent& body = Require(Node("Ball").GetComponent<RigidBodyComponent>());
        EXPECT_FLOAT_EQ(body.GetAngularVelocity().z, 2.0f);

        // As `set_property` of the control API writes it
        const auto object = TypedRef::Of(body);
        ASSERT_TRUE(SetProperty(object, "angularVelocity.z", PropertyValue(0.0)));
        ASSERT_TRUE(SetProperty(object, "angularVelocity.z", PropertyValue(3.0)));
        const auto read = GetProperty(object, "angularVelocity.z");
        ASSERT_TRUE(read);
        EXPECT_EQ(std::get<double>(*read), 3.0);
    }

}  // namespace BECore::Tests
