// The limits of scripts as a scene sees them (LuauHost): what an instance that went over one leaves running, and what waits for a frame with budget

#include <BECore/Logger/LogEvent.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/LogRecorder.h>
#include <Events/InputEvents.h>
#include <LuauHost/LuauLimits.h>
#include <LuauHost/ScriptSystem.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr size_t kMebibyte = size_t{1024} * 1024;

        /// Small enough to be run over at once, and counted in steps alone, so that every machine gives the same verdict
        constexpr LuauLimits kSmall{.callSteps = 10000, .callMilliseconds = 0.0, .frameSteps = 0, .frameMilliseconds = 0.0, .memoryBytes = 8 * kMebibyte};

        class ScriptLimitsTest : public ScriptSceneTest {
        protected:
            ScriptLimitsTest() : ScriptSceneTest("script_limits") {}

            ScriptRuntime& Runtime() {
                return Require(Root().TryGetScene()).GetOrMakeSystem<ScriptSystem>().GetRuntime();
            }

            /// Reads every script file again, as `script_reload` does
            void Reread() {
                Vector<IntrusivePtr<ScriptClass>> classes;
                Runtime().CollectClasses(classes, {});
                for (const IntrusivePtr<ScriptClass>& scriptClass : classes) {
                    Runtime().Reload(*scriptClass);
                }
            }

            static void Poke() {
                InputEvents::ActionEvent::Emit("Poke"_intern);
            }
        };

    }  // namespace

    TEST_F(ScriptLimitsTest, ARunawayHookStopsItsInstanceAndTheOthersGoOn) {
        WriteScript("start.luau", "function S:start() while true do end end function S:stop() self:note('never') end");
        WriteScript("update.luau", "function S:update() while true do end end function S:stop() self:note('never') end");
        WriteScript("handler.luau", "function S:start() self:on('ActionEvent', self.onAction) end function S:onAction() while true do end end function S:stop() self:note('never') end");
        WriteScript("good.luau", "function S:update() self:note('good') end");
        LogRecorder log;
        Load(Format("{}{}{}{}", ScriptNode("Start", "start.luau"), ScriptNode("Update", "update.luau"), ScriptNode("Handler", "handler.luau"), ScriptNode("Good", "good.luau")));
        Runtime().GetVm().SetLimits(kSmall);

        Frame();
        Poke();
        Frame();
        EXPECT_EQ(TakeNotes(), "good good");
        for (const StringView name : {StringView("Start"), StringView("Update"), StringView("Handler")}) {
            EXPECT_TRUE(Has(Script(name)._error, ".luau:2: script limit: ")) << Script(name)._error.c_str();
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"script limit: "}), 3u);

        Node("Start").RemoveComponent("ScriptComponent"_intern);
        Node("Handler").RemoveComponent("ScriptComponent"_intern);
        EXPECT_EQ(TakeNotes(), "");
    }

    TEST_F(ScriptLimitsTest, AChangedFileRunsAgainAfterALimit) {
        WriteScript("mend.luau", "function S:update() while true do end end");
        Load(ScriptNode("Actor", "mend.luau"));
        Runtime().GetVm().SetLimits(kSmall);
        Frame();
        EXPECT_TRUE(Has(Script("Actor")._error, "script limit: ")) << Script("Actor")._error.c_str();

        WriteScript("mend.luau", "function S:update() self:note('mended') end");
        Reread();
        Frame();
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "mended");
    }

    TEST_F(ScriptLimitsTest, ASpentFrameLeavesTheOtherCallsForTheNextOneWithoutErrors) {
        // The fixed steps run before the updates, whatever the order of the components: the hog spends the frame first
        WriteScript("hog.luau", "function S:fixedUpdate() if self.go then for i = 1, 5000 do end end self.go = true end");
        WriteScript("light.luau", "function S:update() self:note('light') end function S:stop() self:note('stop') end");
        WriteScript("late.luau", "function S:start() self:note('late') end");
        WriteScript("listener.luau", "function S:start() self:on('ActionEvent', self.heard) end function S:heard() self:note('heard') end");
        LogRecorder log;
        Load(Format("{}{}{}{}{}", ScriptNode("Hog", "hog.luau"), ScriptNode("First", "light.luau"), ScriptNode("Second", "light.luau"), ScriptNode("Late", "late.luau"),
                    ScriptNode("Listener", "listener.luau")));
        LuauLimits limits = kSmall;
        limits.frameSteps = 1000;
        Runtime().GetVm().SetLimits(limits);
        Script("Late").SetEnabled(false);
        FrameArena::Advance();
        Frame();
        EXPECT_EQ(TakeNotes(), "light light");

        FrameArena::Advance();
        Frame();
        Script("Late").SetEnabled(true);
        Frame();
        Poke();
        EXPECT_EQ(TakeNotes(), "");
        EXPECT_TRUE(Has(Script("Hog")._error, "frame")) << Script("Hog")._error.c_str();
        for (const StringView name : {StringView("First"), StringView("Second"), StringView("Late"), StringView("Listener")}) {
            EXPECT_EQ(Script(name)._error, "");
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"script limit: "}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"have spent their budget"}), 1u);

        // An instance that leaves cannot wait
        Node("First").RemoveComponent("ScriptComponent"_intern);
        EXPECT_EQ(TakeNotes(), "stop");

        FrameArena::Advance();
        Poke();
        EXPECT_EQ(TakeNotes(), "heard");
        Frame();
        const String notes = TakeNotes();
        EXPECT_TRUE(Has(notes, "late") && Has(notes, "light")) << notes.c_str();
    }

    TEST_F(ScriptLimitsTest, AMemoryErrorDropsTheInstanceSoThatTheOthersCanAllocate) {
        WriteScript("hoard.luau", R"(
function S:update() self.hoard = {} for i = 1, 100 do self.hoard[i] = buffer.create(1024 * 1024) end end
function S:stop() self:note('stop') end
function S:save() self:note('save') return {} end
function S:restore() end)");
        WriteScript("big.luau", "function S:update() self.big = self.big or buffer.create(5 * 1024 * 1024) self:note('big') end");
        Load(Format("{}{}", ScriptNode("Hoard", "hoard.luau"), ScriptNode("Big", "big.luau")));
        Runtime().GetVm().SetLimits(kSmall);
        Script("Big").SetEnabled(false);
        Frame();
        EXPECT_TRUE(Has(Script("Hoard")._error, "script limit: the scripts hold more than")) << Script("Hoard")._error.c_str();

        Script("Big").SetEnabled(true);
        Frame();
        EXPECT_EQ(Script("Big")._error, "");
        EXPECT_EQ(TakeNotes(), "big");

        // The dropped instance is asked for nothing more: no `save` for the new code, no `stop`
        WriteScript("hoard.luau", "function S:start() self:note('again') end function S:restore() self:note('restore') end");
        Reread();
        Frame();
        const String notes = TakeNotes();
        EXPECT_TRUE(Has(notes, "again")) << notes.c_str();
        EXPECT_FALSE(Has(notes, "save") || Has(notes, "stop") || Has(notes, "restore")) << notes.c_str();
    }

    TEST_F(ScriptLimitsTest, TheSubscriptionsOfAnInstanceAreLimited) {
        WriteScript("subscribe.luau", Format(R"(
function S:start()
    for i = 1, {} do self:on('ActionEvent', self.heard) end
    local ok, err = pcall(self.on, self, 'ActionEvent', self.heard)
    self:note(tostring(ok))
    self:note(tostring(string.find(err, 'limit_exceeded') ~= nil))
end
function S:heard() end)",
                                             kMaxSubscriptionsPerInstance));
        Load(ScriptNode("Actor", "subscribe.luau"));
        Frame();
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "false true");
    }

}  // namespace BECore::Tests
