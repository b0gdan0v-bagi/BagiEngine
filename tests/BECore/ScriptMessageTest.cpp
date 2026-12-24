// How the scripts of one scene talk to each other (LuauHost): script events by `self:listen` and `self:emit`

#include <BECore/Logger/LogEvent.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Events/InputEvents.h>
#include <LuauHost/LuauLimits.h>
#include <LuauHost/ScriptMessages.h>
#include <LuauHost/ScriptSystem.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ScriptMessageTest : public ScriptSceneTest {
        protected:
            ScriptMessageTest() : ScriptSceneTest("script_message") {}

            /// The script file @p name whose chunk also has `code(f)`: `ok`, or the status name of what @p f raised
            void WriteMessageScript(const char* name, StringView body) {
                WriteScript(name, Format("{}{}", kCode, body));
            }

            static constexpr StringView kCode = R"(
local function code(f)
    local ok, message = pcall(f)
    return ok and "ok" or (string.match(message, ": ([%a_]+): ") or message)
end
)";

            /// Listens to `say` at the frame its x counts, so that the order of the listeners is the case's own, and notes its node on each
            void WriteListener(const char* name) {
                WriteScript(name, R"(
function S:update()
    self.frame = (self.frame or 0) + 1
    if self.frame == self:component('TransformComponent').x then
        self:listen('say', self.heard)
    end
end
function S:heard() self:note(self:node().name) end)");
            }

            /// A listener node that joins at the frame @p turn
            String ListenerNode(StringView name, float turn, const char* script = "listener.luau") {
                return ScriptNode(name, script, {}, turn);
            }

            void Frames(int count) {
                for (int i = 0; i < count; ++i) {
                    Frame();
                }
            }

            /// Emits `say` on each action
            void WriteSender(const char* name) {
                WriteScript(name, "function S:start() self:on('ActionEvent', self.act) end function S:act() self:emit('say') end");
            }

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

    TEST_F(ScriptMessageTest, WhatIsSentArrivesAsItIsAndATableByReference) {
        WriteScript("listener.luau", R"(
function S:start()
    self:listen('say', self.said)
    self:listen('count', self.counted)
end
function S:said(number, text, flag, none, list, place, node, object, last)
    self:note(`{number} {text} {flag} {none} {list[1]} {place.x} {node.name} {object.x} {last}`)
    list[1] = 'changed'
end
function S:counted(...) self:note(tostring(select('#', ...))) end)");
        WriteScript("sender.luau", R"(
function S:update()
    if self.sent then return end
    self.sent = true
    local list = { 'one' }
    self:emit('say', 5, 'text', true, nil, list, vector.create(2, 0, 0), self:node(), self:component('TransformComponent'), 'end')
    self:note(list[1])
    self:emit('count')
    self:emit('count', nil, nil)
    self:emit('count', table.unpack(table.create(1000, 1)))
end)");
        Load(Format("{}{}", ScriptNode("Listener", "listener.luau"), ScriptNode("Sender", "sender.luau", {}, 7.0f)));
        Frame();

        EXPECT_EQ(Script("Listener")._error, "");
        EXPECT_EQ(Script("Sender")._error, "");
        EXPECT_EQ(TakeNotes(), "5 text true nil one 2 Sender 7 end changed 0 2 1000");
    }

    TEST_F(ScriptMessageTest, ListenersRunInTheOrderOfTheirListenBeforeEmitReturnsTheSendersOwnToo) {
        WriteListener("listener.luau");
        WriteScript("sender.luau", R"(
function S:start()
    self:emit('say')
    self:listen('say', function(self) self:note('own1') end)
    self:listen('say', function(self) self:note('own2') end)
    self:on('ActionEvent', self.act)
end
function S:act()
    self:emit('nobody', 1)
    self:emit('say')
    self:note('after')
end)");
        Load(Format("{}{}{}{}", ListenerNode("Third", 3.0f), ListenerNode("First", 1.0f), ListenerNode("Second", 2.0f), ScriptNode("Sender", "sender.luau")));
        Frames(3);
        Poke();

        EXPECT_EQ(Script("Sender")._error, "");
        EXPECT_EQ(TakeNotes(), "own1 own2 First Second Third after");
    }

    TEST_F(ScriptMessageTest, AListenerMayListenAndEmitAndWhatItAddsWaitsForTheNextEmit) {
        WriteScript("nest.luau", R"(
function S:start() self:listen('go', self.first) end
function S:first(depth)
    self:note('first' .. depth)
    if depth == 1 then
        self:listen('go', self.late)
        self:emit('go', 2)
        self:note('back')
    end
end
function S:late(depth) self:note('late' .. depth) end
function S:update()
    if self.sent then return end
    self.sent = true
    self:emit('go', 1)
end)");
        Load(ScriptNode("Actor", "nest.luau"));
        Frame();

        EXPECT_EQ(TakeNotes(), "first1 first2 late2 back");
    }

    TEST_F(ScriptMessageTest, AListenerThatAnEarlierOneEndsIsSkippedAndTheOthersStillHear) {
        WriteListener("listener.luau");
        WriteScript("ender.luau", R"(
function S:start() self:listen('say', self.heard) end
function S:heard()
    -- restarts the script of `Second`, which ends its subscription at once
    local script = self:find('Second', 'ScriptComponent')
    script.script = script.script
    self:note('First')
end)");
        WriteSender("sender.luau");
        Load(Format("{}{}{}{}", ScriptNode("First", "ender.luau"), ListenerNode("Second", 1.0f), ListenerNode("Third", 2.0f), ScriptNode("Sender", "sender.luau")));
        Frames(2);
        Poke();

        EXPECT_EQ(TakeNotes(), "First Third");
    }

    TEST_F(ScriptMessageTest, AListenerMayRemoveTheSender) {
        WriteListener("listener.luau");
        WriteScript("remover.luau", "function S:start() self:listen('say', self.heard) end function S:heard() self:node('Sender'):remove() self:note('removed') end");
        WriteScript("sender.luau", "function S:start() self:on('ActionEvent', self.act) end function S:act() self:emit('say') self:note('sent') end function S:stop() self:note('stopped') end");
        Load(Format("{}{}{}", ScriptNode("First", "remover.luau"), ListenerNode("Second", 1.0f), ScriptNode("Sender", "sender.luau")));
        Frame();
        Poke();
        Frame();

        EXPECT_EQ(TakeNotes(), "removed Second sent stopped");
    }

    TEST_F(ScriptMessageTest, EmitFromACoroutineSendsFromItsThread) {
        WriteScript("listener.luau", "function S:start() self:listen('say', self.heard) end function S:heard(a, b) self:note(a) self:note(b) end");
        WriteScript("sender.luau", R"(
function S:update()
    if self.sent then return end
    self.sent = true
    coroutine.wrap(function()
        self:emit('say', 'from', 'coroutine')
        coroutine.yield()
    end)()
    self:note('after')
end)");
        Load(Format("{}{}", ScriptNode("Listener", "listener.luau"), ScriptNode("Sender", "sender.luau")));
        Frame();

        EXPECT_EQ(Script("Sender")._error, "");
        EXPECT_EQ(TakeNotes(), "from coroutine after");
    }

    TEST_F(ScriptMessageTest, ADisabledAnInactiveOrARemovedListenerMissesTheEvent) {
        WriteListener("listener.luau");
        WriteScript("sender.luau", R"(
function S:start() self:on('ActionEvent', self.act) end
function S:act() self:emit('say') end
function S:stop() self:emit('say') self:note('stopped') end)");
        Load(Format("{}{}{}", ListenerNode("Listener", 1.0f), ScriptNode("Sender", "sender.luau"), ListenerNode("Doomed", 2.0f)));
        Frames(2);
        Poke();
        EXPECT_EQ(TakeNotes(), "Listener Doomed");

        Script("Listener").SetEnabled(false);
        Poke();
        EXPECT_EQ(TakeNotes(), "Doomed");
        Script("Listener").SetEnabled(true);

        // Being removed: gone for the event before the engine takes it out
        Require(Root().TryGetScene()).RemoveNodeLater(Node("Doomed"));
        Poke();
        EXPECT_EQ(TakeNotes(), "Listener");

        // `stop` is what still runs of a scene that is not active
        _manager->SetActiveScene("Other"_intern);
        Node("Sender").RemoveComponent("ScriptComponent"_intern);
        EXPECT_EQ(TakeNotes(), "stopped");
    }

    TEST_F(ScriptMessageTest, AStopMaySendWhatItsOwnListenersHearNoMoreAndTheTreeStaysFrozen) {
        WriteMessageScript("listener.luau", R"(
function S:start() self:listen('bye', self.heard) end
function S:heard() self:note(code(function() self:node('Sender'):remove() end)) end)");
        WriteScript("sender.luau", "function S:start() self:listen('bye', function(self) self:note('own') end) end function S:stop() self:emit('bye') self:note('stopped') end");
        Load(Format("{}{}", ScriptNode("Listener", "listener.luau"), ScriptNode("Sender", "sender.luau")));
        Frame();
        Node("Sender").RemoveComponent("ScriptComponent"_intern);

        EXPECT_EQ(TakeNotes(), "not_callable stopped");
    }

    TEST_F(ScriptMessageTest, TheSubscriptionsOfAnInstanceEndWithIt) {
        WriteListener("listener.luau");
        WriteSender("sender.luau");
        Load(Format("{}{}", ListenerNode("Listener", 1.0f), ScriptNode("Sender", "sender.luau")));
        Frame();

        // A restart listens anew, and only once
        Script("Listener").OnPropertyWritten("script");
        Poke();
        EXPECT_EQ(TakeNotes(), "");
        Frame();
        Poke();
        EXPECT_EQ(TakeNotes(), "Listener");

        WriteScript("listener.luau", "function S:start() self:listen('say', self.heard) end function S:heard() self:note('new') end");
        Reread();
        Frame();
        Poke();
        EXPECT_EQ(TakeNotes(), "new");

        Node("Listener").RemoveComponent("ScriptComponent"_intern);
        Poke();
        EXPECT_EQ(TakeNotes(), "");
        EXPECT_EQ(Script("Sender")._error, "");
    }

    TEST_F(ScriptMessageTest, AFailingListenerStopsItsScriptAndNotTheSenderOrTheOthers) {
        WriteScript("bad.luau", "function S:start() self:listen('say', self.heard) end function S:heard() error('broken') end function S:update() self:note('bad') end");
        WriteListener("listener.luau");
        WriteScript("sender.luau", "function S:start() self:on('ActionEvent', self.act) end function S:act() self:emit('say') self:note('sent') end");
        LogRecorder log;
        Load(Format("{}{}{}", ScriptNode("Bad", "bad.luau"), ListenerNode("Good", 1.0f), ScriptNode("Sender", "sender.luau")));
        Frame();
        EXPECT_EQ(TakeNotes(), "bad");
        Poke();
        Frame();
        Poke();

        EXPECT_EQ(TakeNotes(), "Good sent Good sent");
        EXPECT_EQ(Script("Sender")._error, "");
        const String& error = Script("Bad")._error;
        EXPECT_TRUE(Has(error, "event 'say' of script 'script_message/sender.luau' of node 'Sender': ")) << error.c_str();
        EXPECT_TRUE(Has(error, "bad.luau:2: broken")) << error.c_str();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"script_message/bad.luau' of node 'Bad'", "script_message/sender.luau' of node 'Sender'", "broken"}), 1u);
    }

    TEST_F(ScriptMessageTest, ListenersThatAnswerEachOtherWithoutEndRunOutOfStack) {
        WriteScript("ping.luau", "function S:start() self:listen('ping', function(self) self:emit('pong') end) end");
        WriteScript("pong.luau", R"(
function S:start() self:listen('pong', function(self) self:emit('ping') end) end
function S:update()
    if self.sent then return end
    self.sent = true
    self:emit('ping')
    self:note('after')
end)");
        LogRecorder log;
        Load(Format("{}{}", ScriptNode("Ping", "ping.luau"), ScriptNode("Pong", "pong.luau")));
        Frame();

        EXPECT_EQ(TakeNotes(), "after");
        const bool ping = Has(Script("Ping")._error, "stack overflow");
        const bool pong = Has(Script("Pong")._error, "stack overflow");
        EXPECT_NE(ping, pong) << Script("Ping")._error.c_str() << Script("Pong")._error.c_str();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"stack overflow"}), 1u);
    }

    TEST_F(ScriptMessageTest, ATrippedLimitEndsTheDeliveryAndReachesTheSender) {
        constexpr LuauLimits kSmall{.callSteps = 10000, .callMilliseconds = 0.0, .frameSteps = 0, .frameMilliseconds = 0.0};
        WriteScript("runaway.luau", "function S:start() self:listen('say', self.heard) end function S:heard() while true do end end");
        WriteListener("listener.luau");
        WriteScript("sender.luau", "function S:start() self:on('ActionEvent', self.act) end function S:act() self:emit('say') self:note('never') end");
        Load(Format("{}{}{}", ScriptNode("Runaway", "runaway.luau"), ListenerNode("Good", 1.0f), ScriptNode("Sender", "sender.luau")));
        Runtime().GetVm().SetLimits(kSmall);
        Frame();
        Poke();

        EXPECT_EQ(TakeNotes(), "");
        EXPECT_TRUE(Has(Script("Runaway")._error, "script limit: ")) << Script("Runaway")._error.c_str();
        EXPECT_TRUE(Has(Script("Sender")._error, "script limit: ")) << Script("Sender")._error.c_str();
        EXPECT_EQ(Script("Good")._error, "");
    }

    TEST_F(ScriptMessageTest, ListensCountWithTheSubscriptionsOfOn) {
        WriteMessageScript("many.luau", Format(R"(
function S:start()
    for i = 2, {} do self:on('ActionEvent', self.heard) end
    self:listen('a', self.heard)
    self:note(code(function() self:listen('b', self.heard) end))
    self:note(code(function() self:on('ActionEvent', self.heard) end))
end
function S:heard() end)",
                                               kMaxSubscriptionsPerInstance));
        Load(ScriptNode("Actor", "many.luau"));
        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "limit_exceeded limit_exceeded");
    }

    TEST_F(ScriptMessageTest, ANameIsATextOfABoundedLengthThatIsNotInterned) {
        WriteMessageScript("names.luau", Format(R"(
function S:start()
    local longest, over = string.rep('n', {}), string.rep('n', {})
    local function heard() end
    self:note(code(function() self:emit(longest) end))
    self:note(code(function() self:listen(longest, heard) end))
    self:note(code(function() self:emit(over) end))
    self:note(code(function() self:listen(over, heard) end))
    self:note(code(function() self:emit('') end))
    self:note(code(function() self:emit(5) end))
    self:note(code(function() self:listen('x') end))
    self:note(code(function() self.emit('x') end))
    self:listen('never-a-pool-string', heard)
    self:emit('never-a-pool-string')
end)",
                                                kMaxScriptEventNameBytes, kMaxScriptEventNameBytes + 1));
        Load(ScriptNode("Actor", "names.luau"));
        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "ok ok bad_arguments bad_arguments bad_arguments bad_arguments bad_arguments bad_arguments");
        EXPECT_FALSE(PoolString::Find(StringView("never-a-pool-string")));
    }

    TEST_F(ScriptMessageTest, AMemberOfTheClassWinsOverEmitAndListen) {
        WriteScript("own.luau", "function S:emit(x) self:note('emit' .. x) end function S:listen(x) self:note('listen' .. x) end function S:start() self:listen('l') self:emit('e') end");
        Load(ScriptNode("Actor", "own.luau"));
        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "listenl emite");
    }

    TEST_F(ScriptMessageTest, ASteadyFrameThatSendsNumbersAllocatesNothing) {
        // A name past what a text holds without the heap
        WriteScript("listener.luau", "function S:start() self:listen('a-tick-of-a-long-event-name', self.heard) end function S:heard(a, b) self.sum = a + b end");
        WriteScript("sender.luau", "function S:update(dt) self:emit('a-tick-of-a-long-event-name', 1, dt) end");
        Load(Format("{}{}{}", ScriptNode("First", "listener.luau"), ScriptNode("Second", "listener.luau"), ScriptNode("Sender", "sender.luau")));
        for (int i = 0; i < 4; ++i) {
            Frame();
        }
        ASSERT_EQ(Script("Sender")._error, "");

        ExpectNoAllocations([this] {
            for (int i = 0; i < 16; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
