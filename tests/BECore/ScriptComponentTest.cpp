// ScriptComponent (LuauHost): when its script runs, what it reaches, what an error and a removal stop, and what content_validate is told

#include "ScriptComponentTest.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/MountedFolderTest.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TestFiles.h>
#include <Events/InputEvents.h>
#include <Generated/ScriptComponentTest.gen.hpp>
#include <LuauHost/ScriptComponent.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void ScriptProbeComponent::RemoveScript() {
        GetNode().RemoveComponent("ScriptComponent"_intern);
    }

    void ScriptProbeComponent::RemoveNode() {
        SceneNode& node = GetNode();
        node.GetParent()->RemoveChild(&node);
    }

    void ScriptProbeComponent::Act(const String& value) {
        InputEvents::ActionEvent::Emit("Poke"_intern, PoolString::Intern(value));
    }

    namespace {

        // A power of two, so that sums of it are exact
        constexpr double kStep = 1.0 / 64.0;

        /// Every script below starts with this: its class `S` and a note into the probe of the node `Log`
        constexpr StringView kPrelude = "local S = {} function S:note(text) self:find('Log', 'ScriptProbeComponent'):Note(text) end\n";

        constexpr StringView kLogNode = R"(<node name="Log"><components><component type="ScriptProbeComponent"/></components></node>)";

        bool Has(const String& text, StringView part) {
            return StringView(text.data(), text.size()).find(part) != StringView::npos;
        }

        class ScriptComponentTest : public MountedFolderTest {
        protected:
            ScriptComponentTest() : MountedFolderTest("script_component") {}

            void SetUp() override {
                MountedFolderTest::SetUp();
                CoreManager::GetTime().Reset();
                CoreManager::GetTime().SetFixedDeltaTime(kStep);
            }

            void TearDown() override {
                _manager.Reset();
                CoreManager::GetTime().SetFixedDeltaTime(Time::kDefaultFixedDeltaTime);
                CoreManager::GetTime().Reset();
                MountedFolderTest::TearDown();
            }

            /// The script file @p name: the prelude, @p body and `return S`
            void WriteScript(const char* name, StringView body) {
                WriteFile(_dir / name, Format("{}{}\nreturn S\n", kPrelude, body));
            }

            /// A node of the name with a ScriptComponent of the file @p script, a transform at @p x and whatever else is given
            String ScriptNode(StringView name, StringView script, StringView more = {}, float x = 0.0f) {
                return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}"/><component type="ScriptComponent" script="script_component/{}"/>{}</components></node>)",
                              name, x, script, more);
            }

            void Load(StringView nodes) {
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromString(Format(
                    R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}{}</nodes></scene><scene type="Scene" name="Other"><nodes/></scene></scenes></SceneManager>)", kLogNode, nodes)));
                _manager = New<SceneManager>();
                _manager->Deserialize(reader);
                ASSERT_FALSE(reader.HasErrors());
                _manager->Initialize();
            }

            void Frame() {
                CoreManager::GetTime().Advance(kStep);
                _manager->UpdateAll();
            }

            SceneNode& Root() {
                return Require(_manager->GetSceneByName("Main"_intern)).GetRootNode();
            }

            SceneNode& Node(StringView name) {
                return Require(FindNodeBelow(Root(), name));
            }

            ScriptProbeComponent& Log() {
                return Require(Node("Log").GetComponent<ScriptProbeComponent>());
            }

            ScriptComponent& Script(StringView node) {
                return Require(Node(node).GetComponent<ScriptComponent>());
            }

            /// The notes so far, joined by spaces, and forgotten
            String TakeNotes(ScriptProbeComponent& log) {
                String text;
                for (const String& note : log.notes) {
                    text += text.empty() ? "" : " ";
                    text += note;
                }
                log.notes.clear();
                return text;
            }

            String TakeNotes() {
                return TakeNotes(Log());
            }

            IntrusivePtr<SceneManager> _manager;
        };

        constexpr StringView kEveryHook = R"(
function S:start() self:note("start") end
function S:fixedUpdate(dt) self:note("fixed:" .. dt) end
function S:update(dt) self:note("update:" .. dt) end
function S:stop() self:note("stop") end)";

    }  // namespace

    TEST_F(ScriptComponentTest, NothingRunsBeforeTheFirstUpdateAndTheHooksRunInOrder) {
        WriteScript("hooks.luau", kEveryHook);
        Load(ScriptNode("Actor", "hooks.luau"));
        EXPECT_EQ(TakeNotes(), "");

        Frame();
        EXPECT_EQ(TakeNotes(), "start fixed:0.015625 update:0.015625");
        Frame();
        EXPECT_EQ(TakeNotes(), "fixed:0.015625 update:0.015625");

        Node("Actor").RemoveComponent("ScriptComponent"_intern);
        EXPECT_EQ(TakeNotes(), "stop");
        Frame();
        EXPECT_EQ(TakeNotes(), "");
    }

    TEST_F(ScriptComponentTest, AComponentRemovedBeforeItsFirstUpdateCallsNothing) {
        WriteScript("hooks.luau", kEveryHook);
        Load(ScriptNode("Actor", "hooks.luau"));
        Node("Actor").RemoveComponent("ScriptComponent"_intern);
        Frame();
        EXPECT_EQ(TakeNotes(), "");
    }

    TEST_F(ScriptComponentTest, ADisabledComponentRunsNothing) {
        WriteScript("hooks.luau", kEveryHook);
        Load(ScriptNode("Actor", "hooks.luau"));
        Script("Actor").SetEnabled(false);
        Frame();
        EXPECT_EQ(TakeNotes(), "");

        Script("Actor").SetEnabled(true);
        Frame();
        EXPECT_EQ(TakeNotes(), "start fixed:0.015625 update:0.015625");
    }

    TEST_F(ScriptComponentTest, AScriptMovesItsNodeAndTheNodesBelowFollow) {
        WriteScript("move.luau", "function S:update() local t = self:component('TransformComponent') t.x = t.x + 10 end");
        Load(Format(
            R"(<node name="Actor"><components><component type="TransformComponent" x="1"/><component type="ScriptComponent" script="script_component/move.luau"/></components><children><node name="Arm"><components><component type="TransformComponent" x="2"/></components></node></children></node>)"));
        // Asked first, so that there is a place kept from before the write
        const float before = SceneXOf(&Node("Arm"));

        Frame();
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_FLOAT_EQ(SceneXOf(&Node("Arm")), before + 10.0f);
    }

    TEST_F(ScriptComponentTest, AComponentOfAnotherNodeIsFoundAndGoesStaleWithIt) {
        WriteScript("find.luau", R"(
function S:start()
    self.other = self:find("Target", "ScriptProbeComponent")
    self:note(tostring(self.other == self:find("Target", "ScriptProbeComponent")))
    self:note(tostring(self:find("Nobody", "ScriptProbeComponent")))
    self:note(tostring(self:component("NoSuchComponent")))
end
function S:update()
    self.other.number = self.other.number + 1
end)");
        Load(Format(R"({}<node name="Target"><components><component type="ScriptProbeComponent"/></components></node>)", ScriptNode("Actor", "find.luau")));

        Frame();
        EXPECT_EQ(TakeNotes(), "true nil nil");
        const IntrusivePtr<ScriptProbeComponent> target = Node("Target").GetComponent<ScriptProbeComponent>();
        EXPECT_EQ(target->_number, 1);

        Root().RemoveChild(&Node("Target"));
        Frame();
        EXPECT_TRUE(Has(Script("Actor")._error, "script_component/find.luau:10: stale_handle")) << Script("Actor")._error.c_str();
        EXPECT_EQ(target->_number, 1);
    }

    TEST_F(ScriptComponentTest, AMemberOfTheClassWinsOverABuiltInName) {
        WriteScript("own.luau", "function S:component() return 'mine' end function S:start() self:note(self:component()) end");
        Load(ScriptNode("Actor", "own.luau"));
        Frame();
        EXPECT_EQ(TakeNotes(), "mine");
    }

    TEST_F(ScriptComponentTest, AnErrorStopsThatScriptAloneAndIsLoggedOnce) {
        WriteScript("good.luau", "function S:update() self:note('good') end");
        WriteScript("syntax.luau", "function S:update() end end");
        WriteScript("start.luau", "function S:start() error('at start') end function S:update() self:note('never') end function S:stop() self:note('never') end");
        WriteScript("update.luau", "function S:update() self:note('once') error('boom') end");
        LogRecorder log;
        Load(Format("{}{}{}{}{}", ScriptNode("Missing", "missing.luau"), ScriptNode("Syntax", "syntax.luau"), ScriptNode("Start", "start.luau"), ScriptNode("Update", "update.luau"),
                    ScriptNode("Good", "good.luau")));

        Frame();
        Frame();
        EXPECT_EQ(Script("Good")._error, "");
        EXPECT_TRUE(Has(Script("Missing")._error, "there is no script file 'script_component/missing.luau'")) << Script("Missing")._error.c_str();
        EXPECT_TRUE(Has(Script("Syntax")._error, "script_component/syntax.luau:2: ")) << Script("Syntax")._error.c_str();
        EXPECT_TRUE(Has(Script("Start")._error, "script_component/start.luau:2: at start")) << Script("Start")._error.c_str();
        EXPECT_TRUE(Has(Script("Update")._error, "script_component/update.luau:2: boom")) << Script("Update")._error.c_str();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"script_component/update.luau:2: boom", "node 'Update'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"script_component/"}), 4u);

        // The failed instance gets no `stop` either
        Node("Start").RemoveComponent("ScriptComponent"_intern);
        const String notes = TakeNotes();
        EXPECT_FALSE(Has(notes, "never")) << notes.c_str();
        EXPECT_EQ(notes.find("once"), notes.rfind("once")) << notes.c_str();

        pugi::xml_document saved;
        pugi::xml_node nodes = saved.append_child("nodes");
        AppendNodeElement(nodes, Node("Update"));
        EXPECT_FALSE(Has(XmlText(nodes), "error=")) << XmlText(nodes).c_str();
    }

    TEST_F(ScriptComponentTest, AWriteOfTheScriptStopsTheOldOneAndStartsTheNewOne) {
        WriteScript("a.luau", "function S:start() self:note('a') end function S:stop() self:note('stop-a') end");
        WriteScript("b.luau", "function S:start() self:note('b') end");
        WriteScript("broken.luau", "function S:start() error('boom') end");
        Load(ScriptNode("Actor", "a.luau"));
        Frame();
        ScriptComponent& component = Script("Actor");

        // The inspector does not say which field it wrote: an unchanged script goes on
        component.OnPropertyWritten({});
        Frame();
        EXPECT_EQ(TakeNotes(), "a");

        component._script = "script_component/broken.luau";
        component.OnPropertyWritten({});
        Frame();
        EXPECT_EQ(TakeNotes(), "stop-a");
        EXPECT_NE(component._error, "");

        component._script = "script_component/b.luau";
        component.OnPropertyWritten("script");
        EXPECT_EQ(component._error, "");
        Frame();
        EXPECT_EQ(TakeNotes(), "b");
    }

    TEST_F(ScriptComponentTest, AScriptMayChangeItsOwnScript) {
        WriteScript("first.luau", R"(
function S:update()
    self:component("ScriptComponent").script = "script_component/second.luau"
    self:note("still-first")
    error("too late to stop anything")
end
function S:stop() self:note("stop-first") end)");
        WriteScript("second.luau", "function S:update() self:note('second') end");
        Load(ScriptNode("Actor", "first.luau"));

        Frame();
        EXPECT_EQ(TakeNotes(), "stop-first still-first");
        EXPECT_EQ(Script("Actor")._error, "");
        Frame();
        EXPECT_EQ(TakeNotes(), "second");
    }

    TEST_F(ScriptComponentTest, AHookMayRemoveItsOwnComponent) {
        WriteScript("suicide.luau", R"(
function S:update()
    local log = self:find("Log", "ScriptProbeComponent")
    self:component("ScriptProbeComponent"):RemoveScript()
    log:Note("after:" .. tostring(self:component("TransformComponent")))
end
function S:stop() self:note("stop") end)");
        Load(ScriptNode("Actor", "suicide.luau", R"(<component type="ScriptProbeComponent"/>)"));

        Frame();
        EXPECT_EQ(TakeNotes(), "stop after:nil");
        EXPECT_FALSE(Node("Actor").GetComponent<ScriptComponent>());
        Frame();
        EXPECT_EQ(TakeNotes(), "");
    }

    TEST_F(ScriptComponentTest, AHookMayRemoveItsOwnNode) {
        WriteScript("gone.luau", R"(
function S:start()
    local log = self:find("Log", "ScriptProbeComponent")
    local probe = self:component("ScriptProbeComponent")
    probe:RemoveNode()
    local ok, message = pcall(function() return probe.number end)
    log:Note(tostring(ok) .. ":" .. tostring(string.find(message, "stale_handle") ~= nil))
end
function S:update() self:note("never") end
function S:stop() self:note("stop") end)");
        Load(ScriptNode("Actor", "gone.luau", R"(<component type="ScriptProbeComponent"/>)"));

        Frame();
        Frame();
        EXPECT_EQ(TakeNotes(), "stop false:true");
    }

    TEST_F(ScriptComponentTest, TheFileIsReadAgainOnceNoInstanceHoldsItsClass) {
        WriteScript("versioned.luau", "function S:start() self:note('one') end");
        Load(Format("{}{}", ScriptNode("First", "versioned.luau"), ScriptNode("Second", "versioned.luau")));
        Script("Second").SetEnabled(false);
        Frame();
        EXPECT_EQ(TakeNotes(), "one");

        WriteScript("versioned.luau", "function S:start() self:note('two') end");
        Script("Second").SetEnabled(true);
        Frame();
        EXPECT_EQ(TakeNotes(), "one");

        for (const StringView name : {StringView("First"), StringView("Second")}) {
            Script(name).OnPropertyWritten("script");
        }
        Frame();
        EXPECT_EQ(TakeNotes(), "two two");
    }

    TEST_F(ScriptComponentTest, TheDeathOfTheSceneStopsTheScripts) {
        WriteScript("end.luau", R"(
function S:update() end
function S:stop()
    local ok = pcall(function() return bagi.root("nothing").x end)
    self:note("stop:" .. tostring(ok))
end)");
        Load(ScriptNode("Actor", "end.luau"));
        Frame();
        const IntrusivePtr<ScriptProbeComponent> log = Node("Log").GetComponent<ScriptProbeComponent>();

        _manager.Reset();
        EXPECT_EQ(TakeNotes(*log), "stop:false");
    }

    TEST_F(ScriptComponentTest, ContentProblemsNameAMissingFileAndASyntaxError) {
        WriteScript("fine.luau", "error('a check runs no code')");
        WriteScript("syntax.luau", "function S:update() end end");
        Load(Format("{}{}{}", ScriptNode("Fine", "fine.luau"), ScriptNode("Missing", "missing.luau"), ScriptNode("Syntax", "syntax.luau")));
        const auto problemsOf = [this](StringView node) {
            ComponentProblems problems;
            Script(node).ReportProblems(Node(node), problems);
            String text;
            for (const ComponentProblem& problem : problems.GetAll()) {
                text += Format("{}: {}", problem.field, problem.message);
            }
            return text;
        };

        EXPECT_EQ(problemsOf("Fine"), "");
        EXPECT_TRUE(Has(problemsOf("Missing"), "script: there is no script file")) << problemsOf("Missing").c_str();
        EXPECT_TRUE(Has(problemsOf("Syntax"), "script: script_component/syntax.luau:2: ")) << problemsOf("Syntax").c_str();
    }

    TEST_F(ScriptComponentTest, ASteadyFrameOfAScriptAllocatesNothing) {
        WriteScript("steady.luau", R"(
function S:update(dt)
    local t = self:component("TransformComponent")
    t.x = t.x + dt
    t.y = self:find("Log", "ScriptProbeComponent").number
end
function S:fixedUpdate(dt) end
function S:start() self:on("ActionEvent", function(self, event) self.heard = event.action end) end)");
        Load(ScriptNode("Actor", "steady.luau"));
        for (int i = 0; i < 4; ++i) {
            Frame();
        }
        const PoolString action = "Poke"_intern;
        InputEvents::ActionEvent::Emit(action);
        ASSERT_EQ(Script("Actor")._error, "");

        ExpectNoAllocations([this, action] {
            for (int i = 0; i < 16; ++i) {
                InputEvents::ActionEvent::Emit(action);
                Frame();
            }
        });
    }

    TEST_F(ScriptComponentTest, AGlobalEventReachesItsHandlerWithItsFields) {
        WriteScript("click.luau", R"(
function S:start() self:on("ActionEvent", self.onAction) end
function S:onAction(event) self:note(event.action .. "=" .. event.value) end)");
        Load(ScriptNode("Actor", "click.luau"));
        InputEvents::ActionEvent::Emit("Early"_intern);
        Frame();

        InputEvents::ActionEvent::Emit("Jump"_intern, "high"_intern);
        EXPECT_EQ(TakeNotes(), "Jump=high") << Script("Actor")._error.c_str();
    }

    TEST_F(ScriptComponentTest, AnObjectsEventArrivesAsScriptValues) {
        WriteScript("poke.luau", R"(
function S:start()
    self:on(self:find("Log", "ScriptProbeComponent"), "poked", function(self, e)
        self:note(table.concat({e.count, e.text, e.mood, type(e.place), e.place.y, e.tint.g, e.part.depth, type(e.part.at), e.part.at.x}, " "))
        self:note(table.concat({#e.values, e.values[2], type(e.path[1]), e.path[1].y}, " "))
    end)
end)");
        Load(ScriptNode("Actor", "poke.luau"));
        Frame();

        Log()._poked.Emit(ScriptPoke{.count = 3,
                                     .text = "hi",
                                     .mood = ScriptMood::Loud,
                                     .place = {1.0f, 2.0f, 3.0f},
                                     .tint = {10, 20, 30, 40},
                                     .part = {.depth = 7, .at = {4.0f, 5.0f}},
                                     .values = {8, 9},
                                     .path = {{6.0f, 11.0f}}});
        EXPECT_EQ(TakeNotes(), "3 hi Loud vector 2 20 7 vector 4 2 9 vector 11") << Script("Actor")._error.c_str();
    }

    TEST_F(ScriptComponentTest, OnlyAnEnabledComponentOfTheActiveSceneHearsAnEventAndNoneAfterItLeft) {
        WriteScript("click.luau", R"(
function S:start() self:on("ActionEvent", function(self, event) self:note(event.action) end) end)");
        Load(ScriptNode("Actor", "click.luau"));
        Frame();
        const IntrusivePtr<ScriptProbeComponent> log = Node("Log").GetComponent<ScriptProbeComponent>();

        Script("Actor").SetEnabled(false);
        InputEvents::ActionEvent::Emit("Disabled"_intern);
        Script("Actor").SetEnabled(true);
        InputEvents::ActionEvent::Emit("Enabled"_intern);
        EXPECT_EQ(TakeNotes(*log), "Enabled");

        _manager->SetActiveScene("Other"_intern);
        InputEvents::ActionEvent::Emit("Inactive"_intern);
        _manager->SetActiveScene("Main"_intern);
        EXPECT_EQ(TakeNotes(*log), "");

        const IntrusivePtr<ScriptComponent> component = Node("Actor").GetComponent<ScriptComponent>();
        Node("Actor").RemoveComponent("ScriptComponent"_intern);
        InputEvents::ActionEvent::Emit("Detached"_intern);
        EXPECT_EQ(TakeNotes(*log), "");
    }

    TEST_F(ScriptComponentTest, ASubscriptionToAnUnknownEventIsAnError) {
        WriteScript("global.luau", "function S:start() self:on('NoSuchEvent', function() end) end");
        WriteScript("member.luau", "function S:start() self:on(self:find('Log', 'ScriptProbeComponent'), 'nothing', function() end) end");
        Load(Format("{}{}", ScriptNode("Global", "global.luau"), ScriptNode("Member", "member.luau")));
        Frame();
        EXPECT_TRUE(Has(Script("Global")._error, "script_component/global.luau:2: unknown_event")) << Script("Global")._error.c_str();
        EXPECT_TRUE(Has(Script("Member")._error, "script_component/member.luau:2: unknown_event")) << Script("Member")._error.c_str();
    }

    TEST_F(ScriptComponentTest, AMethodAScriptCallsRunsTheHandlerOfAnotherScript) {
        WriteScript("hear.luau", R"(
function S:start() self:on("ActionEvent", function(self, event) self:note(event.value) end) end)");
        WriteScript("act.luau", R"(
function S:update()
    self.frames = (self.frames or 0) + 1
    if self.frames == 2 then
        local probe = self:find("Log", "ScriptProbeComponent")
        probe:Act("direct")
        coroutine.wrap(function() probe:Act("coroutine") end)()
    end
end)");
        Load(Format("{}{}", ScriptNode("Hear", "hear.luau"), ScriptNode("Act", "act.luau")));
        Frame();
        Frame();
        EXPECT_EQ(TakeNotes(), "direct coroutine") << Script("Act")._error.c_str();
    }

    TEST_F(ScriptComponentTest, AHandlerMayEndItsInstanceAndAFailingOneStopsIt) {
        WriteScript("quit.luau", R"(
function S:start()
    self:on("ActionEvent", function(self)
        local log = self:find("Log", "ScriptProbeComponent")
        self:component("ScriptProbeComponent"):RemoveScript()
        log:Note("quit")
    end)
end)");
        WriteScript("fail.luau", R"(
function S:start() self:on("ActionEvent", function() error("in a handler") end) end
function S:update() self:note("update") end)");
        Load(Format("{}{}", ScriptNode("Quit", "quit.luau", R"(<component type="ScriptProbeComponent"/>)"), ScriptNode("Fail", "fail.luau")));
        Frame();
        TakeNotes();

        InputEvents::ActionEvent::Emit("Poke"_intern);
        InputEvents::ActionEvent::Emit("Poke"_intern);
        Frame();
        EXPECT_EQ(TakeNotes(), "quit");
        EXPECT_TRUE(Has(Script("Fail")._error, "script_component/fail.luau:3: in a handler")) << Script("Fail")._error.c_str();
    }

    TEST_F(ScriptComponentTest, TheSceneMayDieInsideAHandler) {
        WriteScript("drop.luau", R"(
function S:start()
    self:on("ActionEvent", function(self)
        self:component("ScriptProbeComponent"):Drop()
        print("still running, transform " .. tostring(self:component("TransformComponent")))
    end)
end)");
        Load(ScriptNode("Actor", "drop.luau", R"(<component type="ScriptProbeComponent"/>)"));
        Frame();
        const IntrusivePtr<ScriptProbeComponent> probe = Node("Actor").GetComponent<ScriptProbeComponent>();
        probe->onDrop = [this] { _manager.Reset(); };
        LogRecorder log;

        InputEvents::ActionEvent::Emit("Poke"_intern);
        LogEvent::Flush();
        EXPECT_FALSE(_manager);
        EXPECT_NE(log.Find(LogLevel::Info, {"still running, transform nil"}), nullptr);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
    }

}  // namespace BECore::Tests
