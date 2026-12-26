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

            void LoadFalling(const char* script) {
                Load(
                    Format(R"(<node name="World"><components><component type="PhysicsWorld2DComponent"/></components></node>{})",
                           ScriptNode("Ball", script, R"(<component type="RectComponent" width="40" height="40"/><component type="RigidBodyComponent"/><component type="SphereColliderComponent"/>)")));
            }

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

    TEST_F(PhysicsScriptTest, AScriptPushesFromStartAndReadsTheLiveVelocityWhileTheFieldStays) {
        WriteScript("push.luau", R"(
function S:start()
    local body = self:component('RigidBodyComponent')
    body:AddImpulse(vector.create(20, 0, 0))
    body:AddTorque(vector.create(0, 0, 100))
end
function S:update()
    local body = self:component('RigidBodyComponent')
    local live = body:GetLinearVelocity()
    self.last = { live.x, live.y, body:GetAngularVelocity().z, body:IsAwake(), body.linearVelocity.x, body.linearVelocity.y }
    self.frames = (self.frames or 0) + 1
    if self.frames == 8 then
        self:note(string.format("%s %s %s %s %g,%g", tostring(live.x > 0), tostring(live.y > 0), tostring(self.last[3] > 0), tostring(self.last[4]), self.last[5], self.last[6]))
        body:SetLinearVelocity(vector.create(0, -50, 0))
        self:note(string.format("%g,%g", body:GetLinearVelocity().y, body.linearVelocity.y))
    end
end)");
        LoadFalling("push.luau");

        for (int i = 0; i < 8; ++i) {
            Frame();
        }

        EXPECT_EQ(Script("Ball")._error, "");
        EXPECT_EQ(TakeNotes(), "true true true true 0,0 -50,-50");
    }

    TEST_F(PhysicsScriptTest, APushOnAJustMadeBodyIsNotLost) {
        WriteScript("clone.luau", R"(
function S:start()
    if self:node().name ~= 'Ball' then return end
    self.body = self:clone(self:node(), '', 'Copy'):component('RigidBodyComponent')
    self.body:AddImpulse(vector.create(20, 0, 0))
end
function S:update()
    if self:node().name ~= 'Ball' then return end
    self.frames = (self.frames or 0) + 1
    if self.frames == 4 then self:note(tostring(self.body:GetLinearVelocity().x > 0)) end
end)");
        LoadFalling("clone.luau");

        for (int i = 0; i < 4; ++i) {
            Frame();
        }

        EXPECT_EQ(Script("Ball")._error, "");
        EXPECT_EQ(TakeNotes(), "true");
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
