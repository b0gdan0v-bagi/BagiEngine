// The methods of the engine's components that are open to a script: a call carries each, and they do from a script what they say

#include <BECore/Physics/PhysicsRopeTestSupport.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/Scripting/ScriptMethodShape.h>
#include <Common/Printers.h>

namespace BECore::Tests {

    namespace {

        struct OpenedMethod {
            StringView type;
            StringView method;
        };

        /// Public script API: a row that fails is a script that no longer runs
        constexpr OpenedMethod kOpened[] = {
            {"RopeComponent", "SetPin"},
        };

        constexpr float kPlaceTolerance = 1.0e-3f;

        class ComponentApiScriptTest : public ScriptSceneTest {
        protected:
            ComponentApiScriptTest() : ScriptSceneTest("component_api") {}
        };

    }  // namespace

    TEST(ComponentApiTest, ACallCarriesEveryOpenedMethod) {
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        for (const OpenedMethod& opened : kOpened) {
            SCOPED_TRACE(Format("{}::{}", opened.type, opened.method).c_str());
            const TypeInfo* type = registry.Find(opened.type);
            ASSERT_NE(type, nullptr);
            const MethodRef found = registry.FindMethod(*type, opened.method);
            ASSERT_TRUE(found);
            ASSERT_TRUE(found.method->callable);
            EXPECT_TRUE(ScriptShapeOf(*found.method, registry).carried);
        }
    }

    TEST_F(ComponentApiScriptTest, SetPinHooksAnEndOfARope) {
        WriteScriptWithCode("pin.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    if self.frames == 2 then
        local rope = self:find("Rope", "RopeComponent")
        self:note(code(function() rope:SetPin("Middle", { node = "Hook" }, 0) end))
        rope:SetPin("End", { node = "Hook" }, 0)
    end
end)");
        Load(Format("{}{}{}{}{}", kWorld3D, Peg("Left", 0.0f, 5.0f), Peg("Hook", 1.0f, 5.0f), Rope("Left", "", R"(length="2")"), ScriptNode("Actor", "pin.luau")));
        Frame();
        Frame();
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "bad_arguments");

        Frame();
        const Vec3 end = Require(Node("Rope").GetComponent<RopeComponent>()).GetParticles().back();
        EXPECT_LT(Distance(end, {1.0f, 5.0f, 0.0f}), kPlaceTolerance);
    }

}  // namespace BECore::Tests
