// What a script does with the 3D world: the queries of PhysicsWorld3D

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <LuauHost/ScriptComponent.h>
#include <Physics/PhysicsSimulation.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Down the Y axis: the ball of "Rig" (its top at 5.5), the ball "Wall" of the layer Wall (at 2), the floor (at 0)
        constexpr StringView kTargets = R"(
<node name="Rig"><components><component type="TransformComponent" y="5"/><component type="RigidBodyComponent" bodyType="Static"/></components><children>
    <node name="Ball"><components><component type="TransformComponent"/><component type="SphereColliderComponent" radius="0.5"/></components></node></children></node>
<node name="Wall"><components><component type="TransformComponent" y="2"/><component type="RigidBodyComponent" bodyType="Static"/>
    <component type="SphereColliderComponent" radius="0.5" collisionLayer="Wall"/></components></node>)";

        /// The start of a script that queries once the world has stepped, as `world`, along `from` and `to`
        constexpr StringView kQueries = R"(
local from, to = vector.create(0, 10, 0), vector.create(0, -10, 0)
local function names(hits)
    local list = {}
    for _, hit in hits do table.insert(list, hit.node.name) end
    return #hits .. ":" .. table.concat(list, ",")
end
local function told(hit)
    if hit == nil then return "nil" end
    return string.format("%s,%s,%.2f,%.2f,%.2f", hit.node.name, hit.bodyNode.name, hit.distance, hit.point.y, hit.normal.y)
end
function S:update()
    self.frames = (self.frames or 0) + 1
    if self.frames == 2 then self:query(self:sceneSystem("PhysicsWorld3D")) end
end)";

        class PhysicsScript3DTest : public ScriptSceneTest {
        protected:
            PhysicsScript3DTest() : ScriptSceneTest("physics_script_3d") {}

            /// The world, the floor, kTargets and the node `Actor` with @p script, whose `S:query(world)` runs after the first step
            void RunQueries(const char* script, StringView body) {
                WriteScriptWithCode(script, Format("{}{}", kQueries, body));
                Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), kTargets, ScriptNode("Actor", script)));
                Frame();
                Frame();
            }
        };

    }  // namespace

    TEST_F(PhysicsScript3DTest, ARayGivesAHitWithItsNodesAndColliderOrNilAndAllOfThemAList) {
        RunQueries("ray.luau", R"(
function S:query(world)
    local hit = world:RayCast(from, to)
    self:note(told(hit))
    local all = world:RayCastAll(from, to)
    self:note(typeof(hit.point) .. "," .. hit.collider.radius .. "," .. all[2].collider.collisionLayer)
    self:note(names(all))
    local beside = vector.create(5, 10, 0)
    self:note(told(world:RayCast(beside, vector.create(5, 1, 0))) .. " " .. names(world:RayCastAll(beside, vector.create(5, 1, 0))))
end)");

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "Ball,Rig,4.50,5.50,1.00 vector,0.5,Wall 3:Ball,Wall,Floor nil 0:");
    }

    TEST_F(PhysicsScript3DTest, AShapeIsATableThatACastMovesAndAnOverlapPlaces) {
        RunQueries("shape.luau", R"(
function S:query(world)
    self:note(told(world:ShapeCast({ kind = "Sphere", radius = 0.5 }, from, to)))
    self:note(told(world:ShapeCast({ kind = "Capsule", radius = 0.5, height = 3 }, from, to)))
    -- A bar along X that a quarter turn about Z stands upright
    local bar = { kind = "Box", size = vector.create(4, 0.2, 0.2), rotation = { x = 0, y = 0, z = 0.70710678, w = 0.70710678 } }
    self:note(told(world:ShapeCast(bar, from, to)))
    self:note(told(world:ShapeCast({ kind = "Sphere", radius = 0.5 }, vector.create(5, 10, 0), vector.create(5, 1, 0))))
    self:note(names(world:Overlap({ kind = "Sphere", radius = 2 }, vector.create(0, 3.5, 0))))
    self:note(names(world:Overlap({ kind = "Sphere", radius = 2 }, vector.create(8, 8, 8))))
end)");

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "Ball,Rig,4.00,5.50,1.00 Ball,Rig,3.00,5.50,1.00 Ball,Rig,2.50,5.50,1.00 nil 2:Ball,Wall 0:");
    }

    TEST_F(PhysicsScript3DTest, AFilterNamesLayersAndTheBodyToLeaveOut) {
        RunQueries("filter.luau", R"(
function S:query(world)
    local walls = { layers = { "Wall" } }
    local others = { ignoreBody = self:node("Rig") }
    local ball = { kind = "Sphere", radius = 0.5 }
    self:note(told(world:RayCast(from, to, walls)))
    self:note(names(world:RayCastAll(from, to, others)))
    self:note(told(world:ShapeCast(ball, from, to, others)))
    self:note(names(world:Overlap({ kind = "Sphere", radius = 2 }, vector.create(0, 3.5, 0), walls)))
    self:note(told(world:RayCast(from, to, { layers = { "Water" } })))
end)");

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "Wall,Wall,7.50,2.50,1.00 2:Wall,Floor Wall,Wall,7.00,2.50,1.00 1:Wall nil");
    }

    TEST_F(PhysicsScript3DTest, AKeyOrAKindThatIsNoneRefusesTheCall) {
        RunQueries("refused.luau", R"(
function S:query(world)
    self:note(code(function() world:Overlap({ kind = "Sphere", radus = 1 }, from) end))
    self:note(code(function() world:Overlap({ kind = "Cone", radius = 1 }, from) end))
    self:note(code(function() world:RayCast(from, to, { layer = { "Wall" } }) end))
end)");

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "bad_arguments bad_arguments bad_arguments");
    }

    TEST_F(PhysicsScript3DTest, ASceneWithNoPhysicsComponentHasNoWorld) {
        WriteScript("none.luau", R"(function S:start() self:note(tostring(self:sceneSystem("PhysicsWorld3D"))) end)");
        Load(ScriptNode("Actor", "none.luau"));

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "nil");
    }

    TEST_F(PhysicsScript3DTest, ASteadyShapeCastAndRayCastAllOfAScriptAllocateNothing) {
        WriteScript("steady.luau", R"(
function S:start()
    self.world = self:sceneSystem("PhysicsWorld3D")
    self.shape = { kind = "Capsule", radius = 0.5, height = 2 }
    self.filter = { layers = { "Wall", "Default" }, ignoreBody = self:node("Rig") }
    self.from, self.to = vector.create(0, 10, 0), vector.create(0, -10, 0)
end
function S:update()
    self.frames = (self.frames or 0) + 1
    if self.frames < 2 then return end
    assert(self.world:ShapeCast(self.shape, self.from, self.to, self.filter).distance > 0)
    assert(#self.world:RayCastAll(self.from, self.to, self.filter) == 2)
end)");
        Load(Format("{}{}{}{}", kWorld3D, ContactFloor3D(), kTargets, ScriptNode("Actor", "steady.luau")));
        Frame();
        // A step of Jolt takes blocks of its own; the queries read the world as the last step left it
        PhysicsSimulation::GetInstance().SetPaused(true);
        Frame();
        Frame();

        ExpectNoAllocations([this] { Frame(); });
        PhysicsSimulation::GetInstance().SetPaused(false);

        EXPECT_EQ(Script("Actor")._error, "");
    }

}  // namespace BECore::Tests
