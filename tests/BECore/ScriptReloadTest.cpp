// A changed script file (LuauHost): what the new code takes over, what a broken one leaves running, and `script_reload`

#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Events/InputEvents.h>
#include <LuauHost/ScriptControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ScriptReloadTest : public ScriptSceneTest {
        protected:
            ScriptReloadTest() : ScriptSceneTest("script_reload") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                _backend = New<FakeFileWatchBackend>();
                CoreManager::GetFileWatcher().Start(IntrusivePtr<IFileWatchBackend>(_backend));
                RegisterScriptControl(_service);
            }

            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                CoreManager::GetFileWatcher().Stop();
                ScriptSceneTest::TearDown();
            }

            /// Writes the script and lets the watcher deliver the change
            void Save(const char* name, StringView body) {
                WriteScript(name, body);
                Deliver(name);
            }

            void Deliver(const char* name) {
                _backend->Emit(_dir / name);
                // Twice past the settle window, at a time that only goes up
                CoreManager::GetFileWatcher().Update(_watchTime);
                CoreManager::GetFileWatcher().Update(_watchTime + 2.0 * kFileWatchSettleSeconds);
                _watchTime += 1.0;
            }

            ControlReply Reload(StringView params = {}) {
                EngineEnvironment::UseSceneManager(_manager);
                return CallControlText(_service, 1, "script_reload", params);
            }

            /// The answer's script list as `path swapped [error]` lines
            static String Listed(const ControlReply& reply) {
                String text;
                for (const JsonView script : MemberOf(MemberOf(reply.View(), "result"), "scripts").Items()) {
                    text += Format("{} {} [{}]\n", StringOf(script, "path"), BoolOf(script, "swapped").value_or(false), StringOf(script, "error"));
                }
                return text;
            }

            IntrusivePtr<FakeFileWatchBackend> _backend;
            ControlService _service;
            double _watchTime = 0.0;
        };

        /// Counts its updates, and keeps the count over a reload
        constexpr StringView kCounter = R"(
S.count = 0
function S:start() self:note("start-one:" .. self.count) end
function S:update() self.count = self.count + 1 end
function S:stop() self:note("stop-one") end
function S:save() self:note("save") return { count = self.count } end
function S:restore(state) self.count = state.count end)";

        constexpr StringView kSecondCounter = R"(
S.count = 0
function S:start() self:note("start-two:" .. self.count) end
function S:update() self:note("two:" .. self.count) end
function S:restore(state) self:note("restore:" .. state.count) self.count = state.count end)";

        /// `start` keeps the instance as `victim` for every chunk, and the log probe: an instance that has left reaches nothing through `self`
        constexpr StringView kKeepVictim = "local log function S:start() victim = self log = self:find('Log', 'ScriptProbeComponent') end";

        /// A script whose class answers the lookup of `save` only after @p act has run on the instance
        String LeavingOnSaveLookup(StringView act) {
            return Format(R"({}
function S:stop() self:note('stop') end
function S:restore() end
setmetatable(S, {{ __index = function(_, key)
    if key == 'save' then
        {}
        return function() log:Note('save') end
    end
end }}))",
                          kKeepVictim, act);
        }

    }  // namespace

    TEST_F(ScriptReloadTest, ASavedFileReplacesTheCodeAtTheNextUpdateAndKeepsTheSavedState) {
        WriteScript("counter.luau", kCounter);
        Load(ScriptNode("Actor", "counter.luau"));
        Frame();
        Frame();
        EXPECT_EQ(TakeNotes(), "start-one:0");

        Save("counter.luau", kSecondCounter);
        EXPECT_EQ(TakeNotes(), "");
        Frame();
        EXPECT_EQ(TakeNotes(), "save stop-one start-two:0 restore:2 two:2") << Script("Actor")._error.c_str();
    }

    TEST_F(ScriptReloadTest, WithoutBothSaveAndRestoreTheScriptRestarts) {
        WriteScript("plain.luau", "function S:start() self:note('one') end function S:save() self:note('save') return {} end");
        Load(ScriptNode("Actor", "plain.luau"));
        Frame();
        TakeNotes();

        Save("plain.luau", "function S:start() self:note('two') end");
        Frame();
        EXPECT_EQ(TakeNotes(), "two");

        Save("plain.luau", "function S:start() self:note('three') end function S:restore() self:note('restore') end");
        Frame();
        EXPECT_EQ(TakeNotes(), "three");
    }

    TEST_F(ScriptReloadTest, TheNewCodeHearsTheEventsAndTheOldOneNoMore) {
        WriteScript("hear.luau", "function S:start() self:on('ActionEvent', function(self) self:note('old') end) end");
        Load(ScriptNode("Actor", "hear.luau"));
        Frame();

        Save("hear.luau", "function S:start() self:on('ActionEvent', function(self) self:note('new') end) end");
        Frame();
        InputEvents::ActionEvent::Emit("Poke"_intern);
        EXPECT_EQ(TakeNotes(), "new");
    }

    TEST_F(ScriptReloadTest, ABrokenFileKeepsTheOldCodeRunningUntilItIsMended) {
        WriteScript("live.luau", "function S:update() self:note('old') end function S:stop() self:note('stop') end");
        Load(ScriptNode("Actor", "live.luau"));
        Frame();
        TakeNotes();
        LogRecorder log;

        // Through Apply, which hears what the consumer of the change says
        WriteScript("live.luau", "function S:update() end end");
        auto applied = CoreManager::GetFileWatcher().Apply();
        ASSERT_EQ(applied.size(), 1u);
        EXPECT_FALSE(applied[0].ok);
        EXPECT_TRUE(Has(applied[0].error, "script_reload/live.luau:2: ")) << applied[0].error.c_str();
        EXPECT_TRUE(Has(Script("Actor")._error, "script_reload/live.luau:2: ")) << Script("Actor")._error.c_str();
        Frame();
        EXPECT_EQ(TakeNotes(), "old");

        Save("live.luau", "error('at load')");
        EXPECT_TRUE(Has(Script("Actor")._error, "script_reload/live.luau:2: at load")) << Script("Actor")._error.c_str();
        Frame();
        EXPECT_EQ(TakeNotes(), "old");
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"script_reload/live.luau", "is not reloaded"}), 2u);

        // The text that runs again is no change, but the error of the others is over
        Save("live.luau", "function S:update() self:note('old') end function S:stop() self:note('stop') end");
        EXPECT_EQ(Script("Actor")._error, "");
        Frame();
        EXPECT_EQ(TakeNotes(), "old");
    }

    TEST_F(ScriptReloadTest, AMissingFileKeepsTheRunningCode) {
        WriteScript("gone.luau", "function S:update() self:note('running') end");
        Load(ScriptNode("Actor", "gone.luau"));
        Frame();
        TakeNotes();

        RemoveFileIfPresent(_dir / "gone.luau");
        Deliver("gone.luau");
        EXPECT_TRUE(Has(Script("Actor")._error, "there is no script file")) << Script("Actor")._error.c_str();
        Frame();
        EXPECT_EQ(TakeNotes(), "running");
    }

    TEST_F(ScriptReloadTest, AChangedFileRestartsAScriptThatAnErrorStopped) {
        WriteScript("run.luau", "function S:start() self.count = 7 end function S:update() error('boom') end function S:save() return self.count end function S:restore() end");
        WriteScript("load.luau", "function S:update() end end");
        Load(Format("{}{}{}", ScriptNode("Run", "run.luau"), ScriptNode("Load", "load.luau"), ScriptNode("Missing", "missing.luau")));
        Frame();
        EXPECT_NE(Script("Run")._error, "");
        EXPECT_NE(Script("Load")._error, "");
        EXPECT_NE(Script("Missing")._error, "");
        TakeNotes();

        Save("run.luau", "function S:update() self:note('run') end function S:restore(state) self:note('restore:' .. state) end");
        Save("load.luau", "function S:update() self:note('load') end");
        Save("missing.luau", "function S:update() self:note('missing') end");
        // Nothing left to say about code that will not run again
        EXPECT_EQ(Script("Load")._error, "");
        EXPECT_EQ(Script("Missing")._error, "");
        Frame();

        const String notes = TakeNotes();
        EXPECT_TRUE(Has(notes, "restore:7")) << notes.c_str();
        EXPECT_TRUE(Has(notes, "run") && Has(notes, "load") && Has(notes, "missing")) << notes.c_str();
        EXPECT_EQ(Script("Run")._error, "");
    }

    TEST_F(ScriptReloadTest, AFailingSaveOrRestoreIsAnErrorAndTheNewCodeStillReplacesTheOld) {
        WriteScript("save.luau", "function S:save() error('no save') end function S:restore() end function S:stop() self:note('stop') end");
        WriteScript("restore.luau", "function S:save() return 1 end function S:restore() end");
        Load(Format("{}{}", ScriptNode("Save", "save.luau"), ScriptNode("Restore", "restore.luau")));
        Frame();

        Save("save.luau", "function S:update() self:note('new') end function S:restore() self:note('restore') end");
        Save("restore.luau", "function S:update() self:note('never') end function S:restore() error('no restore') end");
        Frame();

        EXPECT_EQ(TakeNotes(), "new");
        EXPECT_TRUE(Has(Script("Save")._error, "script_reload/save.luau:2: no save")) << Script("Save")._error.c_str();
        EXPECT_TRUE(Has(Script("Restore")._error, "script_reload/restore.luau:2: no restore")) << Script("Restore")._error.c_str();
    }

    TEST_F(ScriptReloadTest, ASaveThatRemovesItsComponentStartsNothing) {
        WriteScript("leave.luau", "function S:save() self:component('ScriptProbeComponent'):RemoveScript() return 1 end function S:restore() end function S:stop() self:note('stop') end");
        Load(ScriptNode("Actor", "leave.luau", R"(<component type="ScriptProbeComponent"/>)"));
        Frame();

        Save("leave.luau", "function S:start() self:note('never') end function S:restore() end");
        Frame();
        EXPECT_EQ(TakeNotes(), "stop");
        EXPECT_FALSE(Node("Actor").GetComponent<ScriptComponent>());
    }

    TEST_F(ScriptReloadTest, ALookupOfSaveThatRemovesItsComponentCallsNoSave) {
        WriteScript("leave.luau", LeavingOnSaveLookup("victim:component('ScriptProbeComponent'):RemoveScript()"));
        Load(ScriptNode("Actor", "leave.luau", R"(<component type="ScriptProbeComponent"/>)"));
        Frame();

        Save("leave.luau", "function S:start() self:note('never') end");
        Frame();
        EXPECT_EQ(TakeNotes(), "stop");
        EXPECT_FALSE(Node("Actor").GetComponent<ScriptComponent>());
    }

    TEST_F(ScriptReloadTest, ALookupOfSaveThatWritesScriptCallsNoSaveAndStartsTheNewFile) {
        WriteScript("next.luau", "function S:start() self:note('next') end");
        WriteScript("leave.luau", LeavingOnSaveLookup("victim:component('ScriptComponent').script = 'script_reload/next.luau'"));
        Load(ScriptNode("Actor", "leave.luau"));
        Frame();

        Save("leave.luau", "function S:start() self:note('never') end");
        Frame();
        Frame();
        EXPECT_EQ(TakeNotes(), "stop next");
    }

    TEST_F(ScriptReloadTest, ALookupOfRestoreThatRemovesItsComponentCallsNoSave) {
        WriteScript("leave.luau", Format("{} function S:save() log:Note('save') return 1 end function S:restore() end function S:stop() self:note('stop') end", kKeepVictim));
        Load(ScriptNode("Actor", "leave.luau", R"(<component type="ScriptProbeComponent"/>)"));
        Frame();

        // `restore` is asked of the new file's class, whose chunk reaches the old instance through a global
        Save("leave.luau", R"(function S:start() self:note('never') end
setmetatable(S, { __index = function(_, key)
    if key == 'restore' then
        victim:component('ScriptProbeComponent'):RemoveScript()
        return function() end
    end
end }))");
        Frame();
        EXPECT_EQ(TakeNotes(), "stop");
        EXPECT_FALSE(Node("Actor").GetComponent<ScriptComponent>());
    }

    TEST_F(ScriptReloadTest, ScriptReloadAnswersEachScriptAndItsFailure) {
        WriteScript("a.luau", "function S:start() self:note('a1') end");
        WriteScript("b.luau", "function S:start() self:note('b1') end");
        Load(Format("{}{}", ScriptNode("A", "a.luau"), ScriptNode("B", "b.luau")));
        Frame();
        TakeNotes();

        WriteScript("a.luau", "function S:start() self:note('a2') end");
        WriteScript("b.luau", "function S:start() end end");
        const ControlReply reply = Reload();
        ASSERT_TRUE(reply.IsOk()) << String(reply.Text()).c_str();
        const String listed = Listed(reply);
        EXPECT_TRUE(Has(listed, "script_reload/a.luau true []")) << listed.c_str();
        EXPECT_TRUE(Has(listed, "script_reload/b.luau false [script_reload/b.luau:2: ")) << listed.c_str();
        Frame();
        EXPECT_EQ(TakeNotes(), "a2");

        const String one = Listed(Reload(R"({"path":"script_reload/a.luau"})"));
        EXPECT_EQ(one, "script_reload/a.luau false []\n");
        EXPECT_EQ(Reload(R"({"path":"script_reload/c.luau"})").ErrorCode(), "unknown_script");
        EXPECT_EQ(Reload(R"({"path":1})").ErrorCode(), "invalid_params");
    }

}  // namespace BECore::Tests
