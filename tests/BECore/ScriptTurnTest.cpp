// Turns in degrees from a script: what a write of a `Quat` takes and `bagi.turn` (LuauHost/LuauTurnCalls)

#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/Printers.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>
#include <numbers>

namespace BECore::Tests {

    using namespace ScriptTestData;

    namespace {

        constexpr float kTolerance = 1e-5f;

        /// `refused(code, call)` asserts that the call raises the error of that code; `near(turn, x, y, z, w)` compares a quaternion table
        constexpr StringView kHelpers = R"(
            local function refused(code, call) local ok, message = pcall(call) assert(not ok, 'accepted') assert(string.find(message, code, 1, true), message) end
            local function near(q, x, y, z, w)
                local off = math.max(math.abs(q.x - x), math.abs(q.y - y), math.abs(q.z - z), math.abs(q.w - w))
                assert(off < 1e-5, `{q.x} {q.y} {q.z} {q.w}`)
            end
        )";

        void ExpectTurn(const Quat& actual, const Quat& expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
            EXPECT_NEAR(actual.z, expected.z, kTolerance);
            EXPECT_NEAR(actual.w, expected.w, kTolerance);
        }

        float Radians(float degrees) {
            return degrees * std::numbers::pi_v<float> / 180.0f;
        }

        class ScriptTurnTest : public ::testing::Test {
        protected:
            ScriptTurnTest() {
                _roots.Register("box", ControlRoot{[this] { return TypedRef::Of(_box); }, false});
                _roots.Register("shop", ControlRoot{[this] { return TypedRef::Of(_shop); }, false});
            }

            void Run(StringView source) {
                String text(kHelpers);
                text.append(source.begin(), source.end());
                const auto result = _vm.Run("turn", text);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            ScriptBox _box;
            ScriptWorkshop _shop;
            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

        class ScriptTurnSceneTest : public ScriptSceneTest {
        protected:
            ScriptTurnSceneTest() : ScriptSceneTest("script_turn") {}
        };

    }  // namespace

    TEST_F(ScriptTurnTest, ANumberIsATurnAboutZAndAVectorIsTheThreeAngles) {
        Run(R"(
            local box = bagi.root("box")
            box.turn = 90
            near(box.turn, 0, 0, math.sqrt(0.5), math.sqrt(0.5))
        )");
        ExpectTurn(_box.turn, Quat::FromAxisAngle({0.0f, 0.0f, 1.0f}, Radians(90.0f)));

        Run("bagi.root('box').turn = vector.create(30, 40, 50)");
        ExpectTurn(_box.turn, Quat::FromEuler({Radians(30.0f), Radians(40.0f), Radians(50.0f)}));

        Run("bagi.set(bagi.root('box'), 'turn', -45.5)");
        ExpectTurn(_box.turn, Quat::FromAxisAngle({0.0f, 0.0f, 1.0f}, Radians(-45.5f)));

        Run("bagi.set(bagi.root('box'), 'turn', vector.create(0, 90, 0))");
        ExpectTurn(_box.turn, Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, Radians(90.0f)));

        Run("bagi.root('box').turn = { x = 0.5, y = 0.5, z = 0.5, w = 0.5 }");
        EXPECT_EQ(_box.turn, (Quat{0.5f, 0.5f, 0.5f, 0.5f}));
    }

    TEST_F(ScriptTurnTest, AWriteThatIsNoTurnIsRefusedAndChangesNothing) {
        _box.turn = {0.5f, 0.5f, 0.5f, 0.5f};
        Run(R"(
            local box = bagi.root("box")
            refused("out_of_range", function() box.turn = 0 / 0 end)
            refused("out_of_range", function() box.turn = math.huge end)
            refused("out_of_range", function() box.turn = 1e300 end)
            refused("out_of_range", function() box.turn = vector.create(0, math.huge, 0) end)
            refused("out_of_range", function() bagi.set(box, "turn", -math.huge) end)
            assert(not pcall(function() box.turn = "45" end))
            assert(not pcall(function() box.turn = true end))
            -- A field of another kind takes no degrees, and a method takes a quaternion only
            assert(not pcall(function() box.weights = 45 end))
            assert(not pcall(function() box.turnDouble = 45 end))
            refused("bad_arguments", function() bagi.root("shop").tool:Turn(45) end)
        )");
        EXPECT_EQ(_box.turn, (Quat{0.5f, 0.5f, 0.5f, 0.5f}));
    }

    TEST_F(ScriptTurnTest, TheTurnLibraryMakesQuaternionsFromDegrees) {
        Run(R"(
            local half = math.sqrt(0.5)
            near(bagi.turn.of(90), 0, 0, half, half)
            near(bagi.turn.of(vector.create(90, 0, 0)), half, 0, 0, half)
            near(bagi.turn.about(vector.create(0, 7, 0), 90), 0, half, 0, half)
            near(bagi.turn.about(vector.zero, 90), 0, 0, 0, 1)

            -- mul(a, b) is b first: X goes to Y about Z, then Y to Z about X
            local x90, z90 = bagi.turn.of(vector.create(90, 0, 0)), bagi.turn.of(90)
            near(bagi.turn.mul(x90, z90), 0.5, -0.5, 0.5, 0.5)
            near(bagi.turn.mul(z90, x90), 0.5, 0.5, 0.5, 0.5)

            local many = bagi.turn.of(0)
            for _ = 1, 10000 do many = bagi.turn.mul(bagi.turn.of(7), many) end
            assert(math.abs(many.x ^ 2 + many.y ^ 2 + many.z ^ 2 + many.w ^ 2 - 1) < 1e-5)

            refused("bad_arguments", function() bagi.turn.of() end)
            refused("bad_arguments", function() bagi.turn.of("45") end)
            refused("bad_arguments", function() bagi.turn.of(0 / 0) end)
            refused("bad_arguments", function() bagi.turn.of({ x = 0, y = 0, z = 0, w = 1 }) end)
            refused("bad_arguments", function() bagi.turn.about(1, 90) end)
            refused("bad_arguments", function() bagi.turn.about(vector.one, "90") end)
            refused("bad_arguments", function() bagi.turn.about(vector.one, math.huge) end)
            refused("bad_arguments", function() bagi.turn.about(vector.create(math.huge, 0, 0), 90) end)
            refused("bad_arguments", function() bagi.turn.mul(z90, 90) end)
            refused("bad_arguments", function() bagi.turn.mul(z90) end)
        )");
    }

    TEST_F(ScriptTurnSceneTest, ATwoDimensionalNodeIsTurnedByItsDegrees) {
        WriteScript("turn.luau", R"(
function S:start()
    local place = self:component("TransformComponent")
    place.rotation = 45
    self:note(`{math.round(place:GetRotationDegrees())}`)
    place:SetRotationDegrees(370)
    self:note(`{place:GetRotationDegrees()}`)
    self:note(tostring(pcall(function() place:SetRotationDegrees(0 / 0) end)))
    place.rotation = -90
end)");
        Load(ScriptNode("Actor", "turn.luau"));
        Frame();

        EXPECT_EQ(TakeNotes(), "45 370 false");
        EXPECT_NEAR(Require(Node("Actor").GetComponent<TransformComponent>()).GetRotationDegrees(), -90.0f, 1e-4f);
    }

}  // namespace BECore::Tests
