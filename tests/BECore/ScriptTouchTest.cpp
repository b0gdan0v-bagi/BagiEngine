// `TouchEvent` in a script (LuauHost over Physics): the begins and ends of the touches of the colliders that report them, with node values for the sides

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/ScriptSceneFixture.h>

namespace BECore::Tests {

    namespace {

        class ScriptTouchTest : public ScriptSceneTest {
        protected:
            ScriptTouchTest() : ScriptSceneTest("script_touch") {}

            /// A script that notes each touch as `node>other body>otherBody began sensor`
            void WriteListener() {
                WriteScript("touch.luau", R"(
function S:start() self:on("TouchEvent", self.onTouch) end
function S:onTouch(event)
    self:note(event.node.name .. ">" .. event.other.name .. " " .. event.body.name .. ">" .. event.otherBody.name .. " " .. tostring(event.began) .. " " .. tostring(event.sensor))
end)");
            }

            String Watcher(const char* script) const {
                return Format(R"(<node name="Watcher"><components><component type="ScriptComponent" script="{}"/></components></node>)", VirtualPath(script));
            }

            /// Frames until a note comes, and gives the notes of that frame
            String FrameToNote() {
                for (int i = 0; i < kSettleSteps && Log().notes.empty(); ++i) {
                    Frame();
                }
                return TakeNotes();
            }

            void MoveBall(Vec2 position) {
                Require(Node("Ball").FindTransform()).SetPosition2D(position);
            }
        };

        constexpr StringView kReporting = R"(<component type="SphereColliderComponent" reportContacts="true"/>)";

        /// A ball whose collider is on a child of its body node
        constexpr StringView kShapedBall = R"(<node name="Ball"><components><component type="TransformComponent" x="380" y="300"/><component type="RectComponent" width="40" height="40"/>
            <component type="RigidBodyComponent"/></components><children><node name="Shape"><components><component type="TransformComponent"/>
            <component type="RectComponent" width="40" height="40"/><component type="SphereColliderComponent" reportContacts="true"/></components></node></children></node>)";

    }  // namespace

    TEST_F(ScriptTouchTest, ASolidTouchBeginsAndEndsWithTheNodesOfTheShapesAndOfTheirBodies) {
        WriteListener();
        Load(Format("{}{}{}{}", Watcher("touch.luau"), kWorld, kFloor, kShapedBall));

        EXPECT_EQ(FrameToNote(), "Shape>Floor Ball>Floor true false") << "the floor reports nothing, so it hears none";
        MoveBall({380.0f, 100.0f});

        EXPECT_EQ(FrameToNote(), "Shape>Floor Ball>Floor false false");
        EXPECT_EQ(Script("Watcher")._error, "");
    }

    TEST_F(ScriptTouchTest, ASensorTouchTellsEachSideThatReportsIt) {
        WriteListener();
        constexpr StringView kZone = R"(<node name="Zone"><components><component type="TransformComponent" x="300" y="200"/><component type="RectComponent" width="200" height="40"/>
            <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" sensor="true" reportContacts="true"/></components></node>)";
        Load(Format("{}{}{}{}", Watcher("touch.luau"), kWorld, kZone, BallNode("Ball", 380.0f, 100.0f, {}, kReporting)));

        EXPECT_EQ(FrameToNote(), "Zone>Ball Zone>Ball true true Ball>Zone Ball>Zone true true");
        EXPECT_EQ(FrameToNote(), "Zone>Ball Zone>Ball false true Ball>Zone Ball>Zone false true");
    }

    TEST_F(ScriptTouchTest, ATouchOfA3DWorldIsToldTheSame) {
        WriteListener();
        Load(Format("{}{}{}{}", Watcher("touch.luau"), kWorld3D, ContactFloor3D(), ContactBall3D("Ball", 0.0f, 1.0f, R"(reportContacts="true")")));

        EXPECT_EQ(FrameToNote(), "Ball>Floor Ball>Floor true false");
    }

    TEST_F(ScriptTouchTest, TheEndOfATouchStillNamesASideThatWasRemoved) {
        WriteScript("removed.luau", R"(
function S:start() self:on("TouchEvent", self.onTouch) end
function S:onTouch(event)
    if event.began then
        self.other = event.other
        self:note("began " .. tostring(event.node == self:node("Ball")))
        event.other:remove()
    else
        self:note("ended " .. tostring(event.other == self.other) .. " " .. tostring(event.other:exists()) .. " " .. tostring(event.otherBody:exists()) .. " " .. tostring(event.node:exists()))
    end
end)");
        Load(Format("{}{}{}{}", Watcher("removed.luau"), kWorld, kFloor, BallNode("Ball", 380.0f, 300.0f, {}, kReporting)));

        EXPECT_EQ(FrameToNote(), "began true");
        EXPECT_EQ(FrameToNote(), "ended true false false true");
        EXPECT_EQ(Script("Watcher")._error, "");
    }

}  // namespace BECore::Tests
