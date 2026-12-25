// What a method call of a script takes and gives besides scalars (LuauHost): tables, lists, node values and objects

#include <BECore/LuauCallTest.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Generated/LuauCallTest.gen.hpp>
#include <LuauHost/ScriptComponent.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class LuauCallTest : public ScriptSceneTest {
        protected:
            LuauCallTest() : ScriptSceneTest("luau_call") {}

            static constexpr StringView kCaller = R"(<component type="LuauCallComponent"/>)";
            static constexpr StringView kTarget = R"(<node name="Target" layer="2"><components><component type="TransformComponent" x="1"/></components></node>)";

            /// The node `Actor` with the script and the component it calls, and the node `Target`
            void LoadCaller(const char* script) {
                Load(Format("{}{}", ScriptNode("Actor", script, kCaller), kTarget));
            }

            int32_t Calls() {
                return Require(Node("Actor").GetComponent<LuauCallComponent>()).calls;
            }
        };

    }  // namespace

    TEST_F(LuauCallTest, AMethodTakesAStructAndGivesAListAndANode) {
        WriteScript("done.luau", R"(
function S:start()
    local api = self:component("LuauCallComponent")
    local parts = api:Split({ count = 2, at = self:node("Target") })
    self:note(#parts .. " " .. parts[1].count .. " " .. parts[2].count .. " " .. parts[2].at.name)
    self:note(#api:Split({}) .. " " .. #api:Split({ count = 0 }))
    self:note(api:Home().name)
end)");
        LoadCaller("done.luau");

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "2 1 2 Target 1 0 Actor");
    }

    TEST_F(LuauCallTest, LinksOfAResultAreNodeAndObjectValues) {
        WriteScript("links.luau", R"(
function S:start()
    local api = self:component("LuauCallComponent")
    local target = self:node("Target")
    local answer = api:Answer({ at = target })
    self:note(tostring(answer.at == target) .. " " .. tostring(answer.id == target))
    self:note(#answer.nodes .. " " .. answer.nodes[1].name .. " " .. answer.nodes[2].name)
    self:note(tostring(answer.target == api) .. " " .. tostring(api:Itself() == api))
    answer.target.calls = 40
    self:note(tostring(answer.target:Name(target) == target))

    local bare = api:Answer({})
    self:note(tostring(bare.at) .. " " .. tostring(bare.id) .. " " .. #bare.nodes)
end)");
        LoadCaller("links.luau");

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "true true 2 Actor Target true true true nil nil 1");
        EXPECT_EQ(Calls(), 42);
    }

    TEST_F(LuauCallTest, ARefusedCallSaysWhyAndRunsNothing) {
        WriteScriptWithCode("refused.luau", R"(
function S:start()
    local api = self:component("LuauCallComponent")
    local target = self:node("Target")
    self:note(code(function() api:Split({ counts = 1 }) end))
    self:note(code(function() api:Split({ count = "1" }) end))
    self:note(code(function() api:Split({ at = "Target" }) end))
    self:note(code(function() api:Split(1) end))
    self:note(code(function() api:Split(setmetatable({}, { __index = function() error("read") end })) end))
    self:note(code(function() api:Name(api) end))
    self:note(code(function() api:Name({}) end))
    target:remove()
    self:later(target)
end
function S:later(target)
    self.gone = target
end
function S:update()
    if self.gone and not self.gone:exists() then
        local api = self:component("LuauCallComponent")
        self:note(code(function() api:Name(self.gone) end))
        self:note(select(2, pcall(function() api:Split({ at = self.gone }) end)):match("'order%.at'.*"))
        self.gone = nil
    end
end)");
        LoadCaller("refused.luau");

        Frame();
        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        // The fifth is no refusal: a table is read raw, so its metamethod does not run
        EXPECT_EQ(TakeNotes(), "bad_arguments bad_arguments bad_arguments bad_arguments ok bad_arguments bad_arguments bad_arguments 'order.at': the node is gone");
        EXPECT_EQ(Calls(), 1);
    }

    TEST_F(LuauCallTest, ASteadyCallWithAStructAndAnOutListAllocatesNothing) {
        WriteScript("steady.luau", R"(
function S:start()
    self.api = self:component("LuauCallComponent")
    self.order = { count = 3 }
end
function S:update()
    assert(#self.api:Collect(self.order) == 3)
end)");
        LoadCaller("steady.luau");
        Frame();
        Frame();

        const int32_t before = Calls();

        ExpectNoAllocations([this] { Frame(); });

        EXPECT_GT(Calls(), before);
        EXPECT_EQ(Script("Actor")._error, "");
    }

}  // namespace BECore::Tests
