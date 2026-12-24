// How the scripts of one scene talk to each other (LuauHost): script events by `self:listen` and `self:emit`, a method of the script on a node by `node:call`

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

    TEST_F(ScriptMessageTest, ACallPassesItsArgumentsAndGivesAllTheResults) {
        WriteScript("target.luau", R"(
function S:take(list, place, none, last)
    list[1] = 'taken'
    return place.x, nil, last, select('#', list, place, none, last)
end
function S:nothing() end
function S:who() return self:node().name, self:component('TransformComponent').x end)");
        WriteScript("caller.luau", R"(
function S:start()
    local list = { 'one' }
    local x, none, last, count = self:node('Target'):call('take', list, vector.create(2, 0, 0), nil, 'end')
    self:note(`{x} {none} {last} {count} {list[1]}`)
    self:note(tostring(select('#', self:node('Target'):call('nothing'))))
    local name, at = self:node('Target'):call('who')
    self:note(`{name} {at}`)
    self:note((self:node():call('own')))
end
function S:own() return 'own' end)");
        Load(Format("{}{}", ScriptNode("Target", "target.luau", {}, 7.0f), ScriptNode("Caller", "caller.luau")));
        Frame();

        EXPECT_EQ(Script("Caller")._error, "");
        EXPECT_EQ(TakeNotes(), "2 nil end 4 taken 0 Target 7 own");
    }

    TEST_F(ScriptMessageTest, ACallStartsATargetThatHasNotStartedADisabledOrAJustClonedOneToo) {
        // The whole file: a field is declared only by a table written out in the class that is returned
        WriteFile(_dir / "target.luau", R"(
local S = { fields = { word = 'field' } }
function S:note(text) self:find('Log', 'ScriptProbeComponent'):Note(text) end
function S:start() self:note('start ' .. self:node().name) end
function S:answer() return self.word end
function S:update() self:note('update ' .. self:node().name) end
return S)");
        WriteScript("caller.luau", R"(
function S:start() self:on('ActionEvent', self.act) end
function S:act()
    self:note(self:node('Target'):call('answer'))
    local copy = self:clone('Target', '', 'Copy')
    self:note(copy:call('answer'))
end)");
        Load(Format("{}{}", ScriptNode("Target", "target.luau"), ScriptNode("Caller", "caller.luau")));
        Script("Target").SetEnabled(false);
        Frame();
        EXPECT_EQ(TakeNotes(), "");
        Poke();

        // The copy is disabled as its source is
        EXPECT_EQ(TakeNotes(), "start Target field start Copy field");
        Script("Target").SetEnabled(true);
        Frame();
        EXPECT_EQ(TakeNotes(), "update Target");
    }

    TEST_F(ScriptMessageTest, EachRefusalOfACallSaysItsStatusAndNamesBothSides) {
        WriteScript("target.luau", "S.value = 5 function S:fine() return 'fine' end");
        WriteScript("broken.luau", "function S:start() error('no start') end function S:fine() end");
        WriteMessageScript("caller.luau", R"(
function S:start() self:on('ActionEvent', self.act) end
function S:act()
    local function call(path, name)
        self:note(code(function() self:node(path):call(name) end))
    end
    call('Plain', 'fine')
    call('Empty', 'fine')
    call('Target', 'missing')
    call('Target', 'value')
    call('Broken', 'fine')
    call('Broken', 'fine')
    local gone = self:node('Gone')
    gone:remove()
    self:note(code(function() gone:call('fine') end))
    self:note(code(function() self:node('Target'):call(5) end))
    local ok, message = pcall(function() self:node('Target'):call('missing') end)
    self:note(tostring(string.find(message,
        "method 'missing' of script 'script_message/target.luau' of node 'Target', called by script 'script_message/caller.luau' of node 'Caller': ", 1, true) ~= nil))
    local _, removed = pcall(function() gone:call('fine') end)
    self:note(tostring(string.find(removed, "method 'fine' of node 'Gone', called by ", 1, true) ~= nil))
end)");
        Load(Format(R"({}{}{}{}<node name="Plain"/><node name="Empty"><components><component type="ScriptComponent"/></components></node>)", ScriptNode("Target", "target.luau"),
                    ScriptNode("Broken", "broken.luau"), ScriptNode("Gone", "target.luau"), ScriptNode("Caller", "caller.luau")));
        Script("Broken").SetEnabled(false);
        Frame();
        Poke();

        EXPECT_EQ(Script("Caller")._error, "");
        EXPECT_EQ(TakeNotes(), "not_found not_found unknown_method unknown_method not_callable not_callable stale_handle bad_arguments true true");
        EXPECT_TRUE(Has(Script("Broken")._error, "no start")) << Script("Broken")._error.c_str();
    }

    TEST_F(ScriptMessageTest, AnErrorOfACalledMethodIsTheCallersAndTheTargetGoesOn) {
        WriteScript("target.luau", "function S:boom() error('broken') end\nfunction S:update() self:note('alive') end");
        WriteMessageScript("catcher.luau", R"(
function S:start() self:on('ActionEvent', self.act) end
function S:act()
    local ok, message = pcall(function() self:node('Target'):call('boom') end)
    self:note(code(function() self:node('Target'):call('boom') end))
    self:note(tostring(string.find(message, "called by script 'script_message/catcher.luau' of node 'Catcher': script_message/target.luau:2: broken", 1, true) ~= nil))
end)");
        WriteScript("caller.luau", "function S:start() self:on('ActionEvent', self.act) end function S:act() self:node('Target'):call('boom') end");
        Load(Format("{}{}{}", ScriptNode("Target", "target.luau"), ScriptNode("Catcher", "catcher.luau"), ScriptNode("Caller", "caller.luau")));
        Frame();
        TakeNotes();
        Poke();

        EXPECT_EQ(TakeNotes(), "script_error true");
        EXPECT_EQ(Script("Catcher")._error, "");
        const String& error = Script("Caller")._error;
        EXPECT_TRUE(Has(error, "caller.luau:2: script_error: method 'boom' of script 'script_message/target.luau' of node 'Target'")) << error.c_str();
        EXPECT_TRUE(Has(error, "target.luau:2: broken")) << error.c_str();
        EXPECT_EQ(Script("Target")._error, "");
        Frame();
        EXPECT_EQ(TakeNotes(), "alive");
    }

    TEST_F(ScriptMessageTest, ACallRunsAsTheTarget) {
        WriteScript("target.luau", "function S:join() self:listen('say', self.heard) end function S:heard() self:note(self:node().name) end");
        WriteScript("caller.luau",
                    "function S:start() local target = self:node('Target') target:call('join') self:emit('say') self:find('Target', 'ScriptComponent').script = '' self:emit('say') end");
        Load(Format("{}{}", ScriptNode("Target", "target.luau"), ScriptNode("Caller", "caller.luau")));
        Frame();

        // The subscription was the target's: it ends with the target's instance, the caller going on
        EXPECT_EQ(Script("Caller")._error, "");
        EXPECT_EQ(TakeNotes(), "Target");
    }

    TEST_F(ScriptMessageTest, ACallDoesNotReloadAScriptThatRuns) {
        WriteScript("target.luau", "function S:say() return 'old' end");
        WriteScript("caller.luau", "function S:start() self:on('ActionEvent', self.act) end function S:act() self:note(self:node('Target'):call('say')) end");
        Load(Format("{}{}", ScriptNode("Target", "target.luau"), ScriptNode("Caller", "caller.luau")));
        Frame();
        WriteScript("target.luau", "function S:say() return 'new' end");
        Reread();
        Poke();
        Frame();
        Poke();

        EXPECT_EQ(TakeNotes(), "old new");
    }

    TEST_F(ScriptMessageTest, ACallThatComesBackIntoAStartReachesItHalfStarted) {
        WriteScript("first.luau", R"(
function S:start()
    self:note('first starts')
    self:note(self:node('Second'):call('ask'))
    self.ready = true
end
function S:ready_yet() return tostring(self.ready) end)");
        WriteScript("second.luau", R"(
function S:start()
    self:note('second starts')
    self.seen = self:node('First'):call('ready_yet')
end
function S:ask() return 'ready ' .. self.seen end)");
        // The script of the node named last starts first
        Load(Format("{}{}", ScriptNode("Second", "second.luau"), ScriptNode("First", "first.luau")));
        Frame();
        Frame();

        EXPECT_EQ(Script("First")._error, "");
        EXPECT_EQ(Script("Second")._error, "");
        EXPECT_EQ(TakeNotes(), "first starts second starts ready nil");
    }

    TEST_F(ScriptMessageTest, ACallWhileAScriptIsBeingLoadedMakesNoSecondInstance) {
        // The chunk of the target runs while its instance is not made yet, and calls back through the caller
        WriteScript("target.luau", "if Caller then Caller:call('back') end function S:start() self:note('start') end function S:ping() return 'pong' end");
        WriteMessageScript("caller.luau", R"(
function S:start()
    Caller = self:node()
    self:note(self:node('Target'):call('ping'))
end
function S:back() self:note(code(function() self:node('Target'):call('ping') end)) end)");
        Load(Format("{}{}", ScriptNode("Target", "target.luau"), ScriptNode("Caller", "caller.luau")));
        Frame();

        EXPECT_EQ(Script("Caller")._error, "");
        EXPECT_EQ(TakeNotes(), "not_callable start pong");
    }

    TEST_F(ScriptMessageTest, CallsWithoutEndRunOutOfStack) {
        WriteScript("target.luau", "function S:start() self:on('ActionEvent', self.act) end function S:act() self:loop() end function S:loop() self:node():call('loop') end");
        Load(ScriptNode("Actor", "target.luau"));
        Frame();
        Poke();

        const String& error = Script("Actor")._error;
        EXPECT_TRUE(Has(error, "script_error: method 'loop'")) << error.c_str();
        EXPECT_TRUE(Has(error, "stack overflow")) << error.c_str();
    }

    TEST_F(ScriptMessageTest, AStopCallsWhatRunsAndStartsNothing) {
        WriteScript("target.luau", "function S:start() self:note('start') end function S:answer() return 'answer' end");
        WriteMessageScript("caller.luau", R"(
function S:stop()
    self:note(self:node('Running'):call('answer'))
    self:note(code(function() self:node('Idle'):call('answer') end))
end)");
        Load(Format("{}{}{}", ScriptNode("Running", "target.luau"), ScriptNode("Idle", "target.luau"), ScriptNode("Caller", "caller.luau")));
        Script("Idle").SetEnabled(false);
        Frame();
        Node("Caller").RemoveComponent("ScriptComponent"_intern);

        EXPECT_EQ(TakeNotes(), "start answer not_callable");
    }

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

    TEST_F(ScriptMessageTest, ASteadyFrameThatCallsAMethodAllocatesNothing) {
        WriteScript("target.luau", "function S:take(a, b) return a + b, a end");
        WriteScript("caller.luau", "function S:update(dt) local sum, one = self:node('Target'):call('take', 1, dt) self.total = sum + one end");
        Load(Format("{}{}", ScriptNode("Target", "target.luau"), ScriptNode("Caller", "caller.luau")));
        for (int i = 0; i < 4; ++i) {
            Frame();
        }
        ASSERT_EQ(Script("Caller")._error, "");

        ExpectNoAllocations([this] {
            for (int i = 0; i < 16; ++i) {
                Frame();
            }
        });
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
