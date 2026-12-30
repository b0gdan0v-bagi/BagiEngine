// `script_state` (LuauHost/ScriptState): what a running script keeps in its `self`, read and written over the control API

#include <BECore/Control/ControlActivity.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <LuauHost/ScriptState.h>
#include <LuauHost/ScriptSystem.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ScriptStateTest : public ScriptSceneTest {
        protected:
            ScriptStateTest() : ScriptSceneTest("script_state") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                RegisterScriptStateControl(_service, [this] { return _manager ? _manager->GetActiveScene() : nullptr; });
            }

            void TearDown() override {
                CoreManager::GetPlaySession().Reset();
                ScriptSceneTest::TearDown();
            }

            /// Two nodes that run the script of @p body, started
            void Start(StringView body) {
                WriteScript("state.luau", body);
                Load(Format("{}{}", ScriptNode("Actor", "state.luau"), ScriptNode("Twin", "state.luau")));
                Frame();
                ASSERT_EQ(Script("Actor")._error, "");
            }

            ControlReply Call(StringView params) {
                return CallControlText(_service, 1, "script_state", params);
            }

            /// The text of `value` of a read of @p member of the node Actor, or the error code
            String Read(StringView member, StringView node = "Actor") {
                const ControlReply reply = Call(Format(R"({{"node":"{}","member":"{}"}})", node, member));
                return reply.IsOk() ? RawOf(reply.Result(), "value") : reply.ErrorCode();
            }

            /// The same of a write of the JSON @p value
            String Write(StringView member, StringView value, StringView node = "Actor") {
                const ControlReply reply = Call(Format(R"({{"node":"{}","member":"{}","value":{}}})", node, member, value));
                return reply.IsOk() ? RawOf(reply.Result(), "value") : reply.ErrorCode();
            }

            ControlService _service;
        };

    }  // namespace

    TEST_F(ScriptStateTest, TheStateIsSelfOverTheDefaultsOfItsClass) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
S.speed = 90
S.name = "class"
function S:start()
    self.name = "mine"
    self.dir = vector.create(1, 2, 0.5)
    self.turns = { 3, 4, function() end }
    self.board = { [2] = "b", [5] = "e", size = 8 }
    self.log = self:node("Log")
    self.gone = self:node("Twin")
    self.probe = self:find("Log", "ScriptProbeComponent")
    self.empty = {}
    self.callback = function() end
end)"));

        const ControlReply reply = Call(R"({"node":"Actor"})");

        ASSERT_TRUE(reply.IsOk()) << String(reply.Text());
        EXPECT_EQ(StringOf(reply.Result(), "node"), "Actor");
        EXPECT_EQ(StringOf(reply.Result(), "script"), VirtualPath("state.luau"));
        EXPECT_EQ(RawOf(reply.Result(), "state"), R"({"board":{"2":"b","5":"e","size":8},"dir":{"x":1.0,"y":2.0,"z":0.5},"empty":[],"gone":{"node":"Twin"},"log":{"node":"Log"},"name":"mine",)"
                                                  R"("probe":{"object":"ScriptProbeComponent"},"speed":90,"turns":[3,4,null]})");
        EXPECT_FALSE(BoolOf(reply.Result(), "truncated").value_or(false));
        EXPECT_EQ(Read("dir.y"), "2");
        EXPECT_EQ(Read("turns[2]"), "4");
        EXPECT_EQ(Read(R"(board[\"size\"])"), "8");
        EXPECT_EQ(Read("speed"), "90");
        EXPECT_EQ(Read("turns[0]"), "not_found");
        EXPECT_EQ(Read("sped"), "not_found");
        EXPECT_EQ(Read("dir.w"), "not_found");
        EXPECT_EQ(Read("callback"), "not_a_value");
        EXPECT_EQ(Read("speed.x"), "not_a_value");
        EXPECT_EQ(Read("log.name"), "not_a_value");
        EXPECT_EQ(Read("2"), "invalid_path");
    }

    TEST_F(ScriptStateTest, AWriteStaysInItsInstanceAndTheNextFrameRunsWithIt) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
S.score = 1
S.stats = { hp = 3, inner = { a = 1 } }
function S:update()
    if self.shout then
        self:note(typeof(self.dir) .. " " .. self.dir.x .. " " .. self.score .. " " .. self.stats.hp .. " " .. getmetatable(self).__index.stats.hp)
        self.shout = nil
    end
end
function S:start()
    self.dir = vector.create(1, 2, 3)
    self.points = { vector.create(1, 1, 1) }
end)"));

        EXPECT_EQ(Write("score", "7"), "7");
        EXPECT_EQ(Write("stats.hp", "9"), "9");
        EXPECT_EQ(Write("stats.inner.a", "2"), "2");
        EXPECT_EQ(Write("dir.x", "4"), "4");
        EXPECT_EQ(Write("dir", R"({"x":5,"y":6,"z":7})"), R"({"x":5.0,"y":6.0,"z":7.0})");
        EXPECT_EQ(Write("dir", R"({"x":5})"), "type_mismatch");
        EXPECT_EQ(Write("dir.y", R"("up")"), "type_mismatch");
        EXPECT_EQ(Write("points", R"([{"x":1,"y":2,"z":3},{"x":4,"y":5,"z":6}])"), R"([{"x":1.0,"y":2.0,"z":3.0},{"x":4.0,"y":5.0,"z":6.0}])");
        EXPECT_EQ(Write("shout", "true"), "true");

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        // The class table still holds 3: the write went into a copy
        EXPECT_EQ(TakeNotes(), "vector 5 7 9 3");
        EXPECT_EQ(Read("score", "Twin"), "1");
        EXPECT_EQ(Read("stats", "Twin"), R"({"hp":3,"inner":{"a":1}})");
        EXPECT_EQ(Read("stats"), R"({"hp":9,"inner":{"a":2}})");
    }

    TEST_F(ScriptStateTest, ARemovalShowsTheDefaultAndAnswersSayWhatWasNew) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
S.score = 1
function S:start()
    self.score = 5
    self.mine = { a = 1 }
end)"));

        EXPECT_EQ(Write("score", "null"), "1");
        const ControlReply removed = Call(R"({"node":"Actor","member":"mine","remove":true})");
        ASSERT_TRUE(removed.IsOk()) << String(removed.Text());
        EXPECT_EQ(RawOf(removed.Result(), "value"), "null");
        EXPECT_EQ(Read("mine"), "not_found");
        EXPECT_FALSE(BoolOf(Call(R"({"node":"Actor","member":"mine","remove":true})").Result(), "created").has_value()) << "a removal makes nothing";

        const ControlReply added = Call(R"({"node":"Actor","member":"fresh","value":{"list":[1,"a",true],"none":null}})");
        ASSERT_TRUE(added.IsOk()) << String(added.Text());
        EXPECT_EQ(BoolOf(added.Result(), "created"), true);
        EXPECT_EQ(RawOf(added.Result(), "value"), R"({"list":[1,"a",true]})");
        EXPECT_EQ(Write("fresh.missing.deeper", "1"), "not_found");
    }

    TEST_F(ScriptStateTest, WhatTheProgramOwnsAndFrozenTablesAreNotWritten) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
function S:start()
    self.log = self:node("Log")
    self.probe = self:find("Log", "ScriptProbeComponent")
    self.frozen = table.freeze({ a = 1 })
    self.callback = function() end
end)"));

        EXPECT_EQ(Write("log", "1"), "read_only");
        EXPECT_EQ(Write("probe", "null"), "read_only");
        EXPECT_EQ(Write("callback", "1"), "read_only");
        EXPECT_EQ(Write("note", "1"), "read_only") << "a method of the class";
        EXPECT_EQ(Write("component", "1"), "read_only") << "a method of every instance";
        EXPECT_EQ(Write("frozen.a", "2"), "read_only");
        EXPECT_EQ(Read("frozen.a"), "1");
        EXPECT_EQ(Write("log.x", "1"), "not_a_value");
    }

    TEST_F(ScriptStateTest, AFrozenDefaultOfTheClassIsNotWrittenThroughACopy) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
S.limits = table.freeze({ max = 1 })
S.config = { inner = table.freeze({ value = 1 }) }
function S:update()
    self:note(tostring(rawget(self, "limits") == nil and rawget(self, "config") == nil))
end)"));
        TakeNotes();

        EXPECT_EQ(Write("limits.max", "2"), "read_only");
        EXPECT_EQ(Write("config.inner.value", "2"), "read_only");
        EXPECT_EQ(Read("config.inner.value"), "1");

        Frame();

        // Refused before anything was copied into `self`; both instances run the script
        EXPECT_EQ(TakeNotes(), "true true");
    }

    TEST_F(ScriptStateTest, NoMetamethodOfTheScriptRunsAndALimitDoesNotStopAWrite) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
function S:start()
    local probe = self:find("Log", "ScriptProbeComponent")
    local function ran() probe:Note("ran") end
    self.trap = setmetatable({ own = 1 }, { __index = ran, __newindex = ran, __len = ran, __iter = ran })
end)"));
        ScriptSystem* const system = Require(_manager->GetSceneByName("Main"_intern)).FindSystem<ScriptSystem>();
        ASSERT_NE(system, nullptr);
        LuauVm& vm = system->GetRuntime().GetVm();
        LuauLimits limits = vm.GetLimits();
        limits.memoryBytes = 1;
        vm.SetLimits(limits);

        EXPECT_EQ(Read("trap"), R"({"own":1})");
        EXPECT_EQ(Read("trap.other"), "not_found");
        EXPECT_EQ(Write("trap.other", R"({"big":[1,2,3,4,5,6,7,8]})"), R"({"big":[1,2,3,4,5,6,7,8]})");

        EXPECT_EQ(TakeNotes(), "");
    }

    TEST_F(ScriptStateTest, AnAnswerIsBoundedInDepthEntriesAndText) {
        ASSERT_NO_FATAL_FAILURE(Start(R"(
function S:start()
    local loop = {}
    loop.me = loop
    self.loop = loop
    self.many = {}
    for i = 1, 1000 do self.many[i] = i end
    self.text = string.rep("é", 4000)
end)"));

        const ControlReply loop = Call(R"({"node":"Actor","member":"loop"})");
        ASSERT_TRUE(loop.IsOk()) << String(loop.Text());
        EXPECT_EQ(RawOf(loop.Result(), "value"), R"({"me":{"me":{"me":{"me":{"me":{"me":"..."}}}}}})");
        EXPECT_EQ(BoolOf(loop.Result(), "truncated"), true);

        const ControlReply many = Call(R"({"node":"Actor","member":"many"})");
        ASSERT_TRUE(many.IsOk()) << String(many.Text());
        EXPECT_EQ(MemberOf(many.Result(), "value").Size(), 200u);
        EXPECT_EQ(BoolOf(many.Result(), "truncated"), true);

        const ControlReply text = Call(R"({"node":"Actor","member":"text"})");
        ASSERT_TRUE(text.IsOk()) << text.ErrorCode();
        EXPECT_EQ(StringOf(text.Result(), "value").size(), 4096u);
        EXPECT_EQ(BoolOf(text.Result(), "truncated"), true);
    }

    TEST_F(ScriptStateTest, OnlyARunningScriptHasAState) {
        WriteScript("state.luau", "");
        WriteScript("broken.luau", "function S:start() error('boom') end");
        Load(Format("{}{}<node name=\"Bare\"/>", ScriptNode("Actor", "state.luau"), ScriptNode("Broken", "broken.luau")));

        const ControlReply early = Call(R"({"node":"Actor"})");
        EXPECT_EQ(early.ErrorCode(), "script_not_started");
        EXPECT_NE(early.ErrorMessage().find("step a frame"), String::npos) << early.ErrorMessage();

        Frame();

        // An error stops an instance, whose state can still be looked at
        const ControlReply broken = Call(R"({"node":"Broken"})");
        ASSERT_TRUE(broken.IsOk()) << String(broken.Text());
        EXPECT_NE(StringOf(broken.Result(), "error").find("boom"), String::npos);
        EXPECT_EQ(Call(R"({"node":"Bare"})").ErrorCode(), "component_not_found");
        EXPECT_EQ(Call(R"({"node":"Nobody"})").ErrorCode(), "node_not_found");
        EXPECT_EQ(Call(R"({"node":"Actor","value":1})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call(R"({"node":"Actor","member":"a","value":1,"remove":true})").ErrorCode(), "invalid_params");

        CoreManager::GetPlaySession().BeginEditing();
        EXPECT_EQ(Call(R"({"node":"Actor"})").ErrorCode(), "no_active_app");
    }

    TEST_F(ScriptStateTest, ANodeWithSeveralScriptsNamesOneByItsPlaceOrItsFile) {
        WriteScript("walk.luau", "S.speed = 1");
        WriteScript("health.luau", "S.points = 3");
        const auto more = [this](const char* script) { return Format(R"(<component type="ScriptComponent" script="{}"/>)", VirtualPath(script)); };
        Load(ScriptNode("Actor", "walk.luau", Format("{}{}", more("health.luau"), more("walk.luau"))));
        const ControlReply early = Call(R"({"node":"Actor","index":1})");
        EXPECT_EQ(early.ErrorCode(), "script_not_started");
        EXPECT_NE(early.ErrorMessage().find("health.luau"), String::npos) << early.ErrorMessage();
        Frame();

        const ControlReply unnamed = Call(R"({"node":"Actor"})");
        EXPECT_EQ(unnamed.ErrorCode(), "invalid_params");
        EXPECT_NE(unnamed.ErrorMessage().find(Format("{}, {}, {}", VirtualPath("walk.luau"), VirtualPath("health.luau"), VirtualPath("walk.luau"))), String::npos) << unnamed.ErrorMessage();

        const String health = Format(R"({{"node":"Actor","script":"{}"}})", VirtualPath("health.luau"));
        EXPECT_EQ(RawOf(Call(health).Result(), "state"), R"({"points":3})");
        EXPECT_EQ(RawOf(Call(R"({"node":"Actor","index":1})").Result(), "state"), R"({"points":3})");

        // The same file twice: two states, and the file alone means the first
        ASSERT_TRUE(Call(R"({"node":"Actor","index":2,"member":"speed","value":9})").IsOk());
        const String walk = Format(R"({{"node":"Actor","script":"{}","member":"speed"}})", VirtualPath("walk.luau"));
        EXPECT_EQ(RawOf(Call(walk).Result(), "value"), "1");
        EXPECT_EQ(RawOf(Call(R"({"node":"Actor","index":2,"member":"speed"})").Result(), "value"), "9");

        EXPECT_EQ(Call(R"({"node":"Actor","index":3})").ErrorCode(), "component_not_found");
        EXPECT_EQ(Call(R"({"node":"Actor","script":"nowhere.luau"})").ErrorCode(), "component_not_found");
        EXPECT_EQ(Call(Format(R"({{"node":"Actor","index":0,"script":"{}"}})", VirtualPath("walk.luau"))).ErrorCode(), "invalid_params");
        EXPECT_EQ(Call(R"({"node":"Actor","index":-1})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call(R"({"node":"Actor","script":1})").ErrorCode(), "invalid_params");
    }

    TEST_F(ScriptStateTest, AWriteIsJournaledAndAReadIsNot) {
        ASSERT_NO_FATAL_FAILURE(Start(""));
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("agent");
        const auto send = [this, &client](StringView params) {
            _service.Post(MakeRequestText(1, "script_state", params), [](const String&) {}, client);
            _service.Drain();
        };

        send(R"({"node":"Actor"})");
        send(R"({"node":"Actor","member":"sped"})");
        EXPECT_EQ(_service.Activity().Size(), 0u);

        send(R"({"node":"Actor","member":"speed","value":2})");
        ASSERT_EQ(_service.Activity().Size(), 1u);
        EXPECT_EQ(_service.Activity().At(0).method, "script_state");
        EXPECT_EQ(_service.Activity().At(0).node, Node("Actor").GetRuntimeId());
    }

    TEST_F(ScriptStateTest, ANullMemberOrRemoveIsOneLeftOut) {
        ASSERT_NO_FATAL_FAILURE(Start("function S:start() end"));

        const ControlReply reply = Call(R"({"node":"Actor","member":null,"remove":null})");

        EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
    }

}  // namespace BECore::Tests
