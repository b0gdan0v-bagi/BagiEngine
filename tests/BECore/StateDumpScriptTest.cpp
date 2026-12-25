// Scripts in a state dump (ScriptComponent's run state, the matching of SceneDump): a script that ran is started again, what its `start` spawns
// takes the dumped node, `restore` gets what `save` gave and `math.random` goes on; several scripts of a node each get their own back; what
// cannot come back is a row of the dump

#include <BECore/Config/ContentVersion.h>
#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <LuauHost/LuauLimits.h>
#include <LuauHost/ScriptSystem.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class StateDumpScriptTest : public ScriptSceneTest {
        protected:
            StateDumpScriptTest() : ScriptSceneTest("state_dump_script") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                FileSystem& files = CoreManager::GetFileSystem();
                _engineLayers = files.GetMountLayers(MountPoints::config);
                MakeDirectory(_dir / "config");
                MakeDirectory(_dir / "config" / "nodes");
                ASSERT_TRUE(files.Mount(MountPoints::config, _dir / "config"));
                CoreManager::GetSceneEditHistory().Clear();
            }

            // FileSystem has no call to take one layer out: the mount point goes and the engine's layers come back in their order
            void TearDown() override {
                _session.Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                FileSystem& files = CoreManager::GetFileSystem();
                files.Unmount(MountPoints::config);
                for (const Path& layer : _engineLayers) {
                    EXPECT_TRUE(files.Mount(MountPoints::config, layer));
                }
                ScriptSceneTest::TearDown();
            }

            void Play(StringView nodes) {
                Load(nodes);
                EngineEnvironment::UseSceneManager(_manager);
            }

            void Frames(int32_t count) {
                for (int32_t i = 0; i < count; ++i) {
                    FrameArena::Advance();
                    Frame();
                }
            }

            String Dump() {
                const auto text = SerializeStateDump(CaptureStateDump("TestApp", *_manager));
                EXPECT_TRUE(text.has_value());
                return text.value_or(String{});
            }

            std::expected<Vector<StateDumpUnsaved>, StateDumpError> TryLoadDump(const String& text) {
                const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(text.data()), text.size()}, "TestApp");
                if (!dump) {
                    return std::unexpected(dump.error());
                }
                return LoadStateDump(*dump, _session);
            }

            void LoadDump(const String& text) {
                const auto loaded = TryLoadDump(text);
                ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
                EXPECT_TRUE(loaded->empty()) << loaded->front().why.c_str();
            }

            static size_t CountNodes(const SceneNode& node) {
                size_t count = 1;
                for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                    count += CountNodes(*child);
                }
                return count;
            }

            /// Every row of the dump that names a script, one after the other
            String ScriptRows() {
                String rows;
                for (const StateDumpUnsaved& row : CaptureStateDump("TestApp", *_manager).unsaved) {
                    if (Has(row.what, ".luau")) {
                        rows += row.what + ": " + row.why + "\n";
                    }
                }
                return rows;
            }

            /// Two node files and two scripts that spawn in `start`, one of them from a spawned node
            void WriteSpawners() {
                const auto node = [this](const char* file, StringView components) {
                    WriteFile(_dir / "config" / "nodes" / file,
                              Format(R"(<node contentVersion="{}" name="Made"><components><component type="TransformComponent"/>{}</components></node>)", kContentVersion, components));
                };
                node("DumpTip.xml", {});
                node("DumpBullet.xml", Format(R"(<component type="ScriptComponent" script="{}"/>)", VirtualPath("bullet.luau")));
                WriteScript("bullet.luau", R"(
function S:start() self.age = 0 self.tip = self:spawn("nodes/DumpTip", self:node()) end
function S:update() self.age = self.age + 1 self.tip:component("TransformComponent").y = self.age + math.random(1, 1000) end
function S:save() return { age = self.age } end
function S:restore(state) self.age = state.age end
)");
                WriteScript("spawner.luau", R"(
function S:start()
    self.count = 0
    self.roll = math.random(1, 1000000)
    self:component("TransformComponent").x = 0
    -- One under a node a load looks at before this one, one under a node it looks at after
    self.early = self:spawn("nodes/DumpBullet", "Before")
    self.late = self:spawn("nodes/DumpTip", "After")
end
function S:update()
    self.count = self.count + 1
    self:component("TransformComponent").x = self.count
    self.early:component("TransformComponent").x = self.roll + self.count
    self.late:component("TransformComponent").x = math.random(1, 1000)
    -- Made by no start: a load inserts it
    if self.count == 2 then self:spawn("nodes/DumpBullet", "") end
end
function S:save() return { count = self.count, roll = self.roll } end
function S:restore(state) self.count = state.count self.roll = state.roll end
)");
            }

            /// `counter.luau` counts by its field `step` and notes the count
            void WriteCounter() {
                WriteFile(_dir / "counter.luau", R"(local S = { fields = { step = 1 } }
function S:start() self.count = 0 end
function S:update() self.count = self.count + self.step self:find('Log', 'ScriptProbeComponent'):Note('' .. self.count) end
function S:save() return { count = self.count } end
function S:restore(state) self.count = state.count end
return S
)");
            }

            String CounterElement(int32_t step, StringView more = {}) {
                return Format(R"(<component type="ScriptComponent" script="{}"{}><values><item name="step" type="number" value="{}"/></values></component>)", VirtualPath("counter.luau"), more, step);
            }

            IntrusivePtr<IComponent> MakeCounter(int32_t step) {
                pugi::xml_document document;
                const String text = CounterElement(step);
                EXPECT_TRUE(document.load_buffer(text.data(), text.size()));
                return DeserializeComponent(document.document_element(), "test");
            }

            String SpawnerScene() {
                return Format(R"(<node name="Before"/>{}<node name="After"/>)", ScriptNode("Spawner", "spawner.luau"));
            }

            Vector<Path> _engineLayers;
            PlaySession _session;
        };

    }  // namespace

    TEST_F(StateDumpScriptTest, ARunThatGoesOnFromALoadIsTheRunThatWentOn) {
        WriteSpawners();
        Play(SpawnerScene());
        Frames(5);
        const String a = Dump();
        EXPECT_TRUE(ScriptRows().empty()) << ScriptRows().c_str();
        Frames(5);
        const String b = Dump();
        const size_t nodes = CountNodes(Root());

        LoadDump(a);
        // The moment itself, the spawned nodes and what `start` wrote over included
        EXPECT_EQ(Dump(), a);
        Frames(5);
        EXPECT_EQ(Dump(), b);
        EXPECT_EQ(CountNodes(Root()), nodes);
        LoadDump(b);
        EXPECT_EQ(CountNodes(Root()), nodes);
    }

    TEST_F(StateDumpScriptTest, AStartOfALoadIsOutsideTheBudgetsOfAFrame) {
        WriteSpawners();
        Play(SpawnerScene());
        Frames(3);
        const String a = Dump();
        const size_t nodes = CountNodes(Root());

        LuauVm& vm = Require(_manager->GetSceneByName("Main"_intern)).GetOrMakeSystem<ScriptSystem>().GetRuntime().GetVm();
        LuauLimits limits = vm.GetLimits();
        limits.frameSpawns = 1;
        limits.frameSteps = 1;
        vm.SetLimits(limits);
        LoadDump(a);
        EXPECT_EQ(Dump(), a);
        EXPECT_EQ(CountNodes(Root()), nodes);
        EXPECT_TRUE(Script("Spawner")._error.empty()) << Script("Spawner")._error.c_str();
    }

    TEST_F(StateDumpScriptTest, AScriptThatAnotherOneStartsByACallInALoadGetsItsState) {
        // `Caller` is before `Kept`, so at a load its `start` starts `Kept` ahead of the run state of `Kept`
        WriteScript("caller.luau", "function S:start() self:node('Kept'):call('Greet') self:emit('Ready') end function S:save() return {} end function S:restore() end");
        WriteScript("kept.luau", R"(
function S:start() self.count = 0 self:listen('Ready', function(me) me:note('heard') end) end
function S:Greet() self:note('greeted ' .. self.count) end
function S:update() self.count = self.count + 1 end
function S:save() return { count = self.count } end
function S:restore(state) self.count = state.count self:note('restored ' .. state.count) end
)");
        Play(Format("{}{}", ScriptNode("Caller", "caller.luau"), ScriptNode("Kept", "kept.luau")));
        Frames(3);
        const String a = Dump();
        TakeNotes();

        LuauVm& vm = Require(_manager->GetSceneByName("Main"_intern)).GetOrMakeSystem<ScriptSystem>().GetRuntime().GetVm();
        LuauLimits limits = vm.GetLimits();
        limits.frameSteps = 1;
        vm.SetLimits(limits);
        LoadDump(a);
        EXPECT_EQ(TakeNotes(), "greeted 0 heard restored 3");
        EXPECT_EQ(Dump(), a);
    }

    TEST_F(StateDumpScriptTest, ARestoreFindsTheNodesThatWereSpawnedAndWhatItSpawnsIsTakenOut) {
        WriteSpawners();
        // Spawned by `update`, so that the load has to insert the node
        WriteScript("finder.luau", R"(
function S:update() if not self:node():node('Tip') then self:spawn("nodes/DumpTip", self:node(), "Tip") end end
function S:save() return {} end
function S:restore()
    self:note(self:node():node('Tip') and 'found' or 'missing')
    self:spawn("nodes/DumpTip", self:node(), "Extra")
    -- The dump holds the node as it was, whatever `restore` writes
    self:node().layer = 7
end
)");
        Play(ScriptNode("Finder", "finder.luau"));
        Frames(2);
        const String a = Dump();
        TakeNotes();

        LoadDump(a);

        EXPECT_EQ(TakeNotes(), "found");
        EXPECT_EQ(Dump(), a);
    }

    TEST_F(StateDumpScriptTest, TheSpawnedNodesALoadInsertsCountAgainstTheLimit) {
        WriteSpawners();
        WriteScript("filler.luau", R"(
function S:start() self.count = 0 end
function S:update()
    self.count += 1
    if self.count <= 3 then
        self:spawn("nodes/DumpTip", self:node())
    elseif self.count == 4 then
        local ok = pcall(self.spawn, self, "nodes/DumpTip", self:node())
        self:note(ok and 'spawned' or 'refused')
    end
end
function S:save() return { count = self.count } end
function S:restore(state) self.count = state.count end
)");
        Play(ScriptNode("Filler", "filler.luau"));
        Frames(3);
        const String a = Dump();

        LuauVm& vm = Require(_manager->GetSceneByName("Main"_intern)).GetOrMakeSystem<ScriptSystem>().GetRuntime().GetVm();
        LuauLimits limits = vm.GetLimits();
        limits.spawnedNodes = 3;
        vm.SetLimits(limits);
        LoadDump(a);
        TakeNotes();
        Frames(1);

        EXPECT_EQ(TakeNotes(), "refused");
    }

    TEST_F(StateDumpScriptTest, TheDeclaredFieldsOfANodeComeBackWithTheirValues) {
        WriteFile(_dir / "fields.luau", R"(local S = { fields = { speed = 5, wrong = { type = "unknown" } } }
function S:note(text) self:find('Log', 'ScriptProbeComponent'):Note(text) end
function S:start() self:note('speed ' .. self.speed) end
function S:save() return {} end
function S:restore() end
return S
)");

        Play(Format(R"(<node name="Fast"><components><component type="ScriptComponent" script="{}"><values><item name="speed" type="number" value="8"/></values></component></components></node>{})",
                    VirtualPath("fields.luau"), ScriptNode("Plain", "fields.luau")));
        Frames(1);
        {
            const String notes = TakeNotes();
            EXPECT_TRUE(Has(notes, "speed 8") && Has(notes, "speed 5")) << notes.c_str();
        }
        const String a = Dump();
        LoadDump(a);
        {
            const String notes = TakeNotes();
            EXPECT_TRUE(Has(notes, "speed 8") && Has(notes, "speed 5")) << notes.c_str();
        }
        EXPECT_EQ(Dump(), a);
    }

    TEST_F(StateDumpScriptTest, ALoadHoldsTheLinksOfTheFieldsAgain) {
        WriteFile(_dir / "linked.luau", R"(local S = { fields = { door = { type = "node" } } }
function S:note(text) self:find('Log', 'ScriptProbeComponent'):Note(text) end
function S:show(when) self:note(when .. " " .. self.door.name .. " " .. tostring(self.door == self:node("Door"))) end
function S:start() self:show("start") end
function S:save() return {} end
function S:restore() self:show("restore") end
return S
)");
        Play(Format(R"(<node name="Button"><components><component type="ScriptComponent" script="{}"><values><item name="door" type="node" value="d1"/></values></component></components></node>)"
                    R"(<node name="Door" refId="d1"/>)",
                    VirtualPath("linked.luau")));
        Frames(1);
        ASSERT_EQ(TakeNotes(), "start Door true") << Script("Button")._error.c_str();
        const String a = Dump();

        LoadDump(a);

        EXPECT_EQ(TakeNotes(), "start Door true restore Door true") << Script("Button")._error.c_str();
        EXPECT_EQ(Dump(), a);
    }

    TEST_F(StateDumpScriptTest, WhatOfAScriptALoadDoesNotBringBackIsARow) {
        WriteScript("plain.luau", "function S:start() self:note('plain') end");
        WriteScript("broken.luau", "function S:start() self:note('broken') end function S:update() error('boom') end");
        WriteScript("odd.luau", R"(
function S:start() self.n = 1 end
function S:save() return { n = self.n + 1, f = print } end
function S:restore(state) self:note('odd ' .. state.n .. ' ' .. tostring(state.f)) end
)");
        WriteScript("editing.luau", R"(
function S:save() self:node():remove() return {} end
function S:restore() end
)");
        Play(Format("{}{}{}{}", ScriptNode("Plain", "plain.luau"), ScriptNode("Broken", "broken.luau"), ScriptNode("Odd", "odd.luau"), ScriptNode("Editing", "editing.luau")));
        Frames(2);
        TakeNotes();

        const String rows = ScriptRows();
        EXPECT_TRUE(Has(rows, "plain.luau' (ScriptComponent on 'Main/Plain'): it has no `save` and `restore`")) << rows.c_str();
        EXPECT_TRUE(Has(rows, "broken.luau' (ScriptComponent on 'Main/Broken'): it stopped with an error")) << rows.c_str();
        EXPECT_TRUE(Has(rows, "state.f: a function")) << rows.c_str();
        EXPECT_TRUE(Has(rows, "editing.luau' (ScriptComponent on 'Main/Editing'): `save` failed") && Has(rows, "not_callable")) << rows.c_str();
        const String error = Script("Broken")._error;
        ASSERT_FALSE(error.empty());

        const String a = Dump();
        ASSERT_TRUE(TryLoadDump(a).has_value());
        // Stopped as it was: not started, and its error kept
        EXPECT_EQ(TakeNotes(), "plain odd 2 nil");
        EXPECT_EQ(Script("Broken")._error, error);
        Frames(1);
        EXPECT_EQ(TakeNotes(), "");
        EXPECT_EQ(Script("Broken")._error, error);
    }

    TEST_F(StateDumpScriptTest, AStartThatFailsAtALoadIsTheErrorOfItsComponent) {
        // A global outlives the load, which does not touch it
        WriteScript("once.luau", "function S:start() runs = (runs or 0) + 1 if runs > 1 then error('a second start') end end");
        Play(ScriptNode("Once", "once.luau"));
        Frames(1);
        const String a = Dump();

        ASSERT_TRUE(TryLoadDump(a).has_value());
        // The dumped error is empty, and the one of the load stands over it
        EXPECT_TRUE(Has(Script("Once")._error, "a second start")) << Script("Once")._error.c_str();
    }

    TEST_F(StateDumpScriptTest, AStateThatDoesNotReadRefusesTheDumpAndTheScriptsRunOn) {
        WriteSpawners();
        Play(SpawnerScene());
        Frames(3);
        String bad = Dump();
        const size_t at = bad.find("<state type=\"Table\"");
        ASSERT_NE(at, String::npos) << bad.c_str();
        bad.replace(at, strlen("<state type=\"Table\""), "<state type=\"Thread\"");
        const float before = Require(Node("Spawner").GetComponent<TransformComponent>()).GetPosition().x;

        const auto loaded = TryLoadDump(bad);
        ASSERT_FALSE(loaded.has_value());
        EXPECT_EQ(loaded.error().kind, StateDumpErrorKind::Invalid);
        Frames(1);
        EXPECT_EQ(Require(Node("Spawner").GetComponent<TransformComponent>()).GetPosition().x, before + 1.0f);
    }

    TEST_F(StateDumpScriptTest, EachScriptOfANodeGetsItsOwnStateErrorAndValuesBack) {
        WriteCounter();
        WriteScript("broken.luau", "function S:update() error('boom') end");
        // The first has no run state, the two last are one file
        Play(Format(R"(<node name="Unit"><components>{}<component type="ScriptComponent" script="{}"/>{}{}</components></node>)", CounterElement(1, R"( enabled="false")"), VirtualPath("broken.luau"),
                    CounterElement(10), CounterElement(100)));
        Frames(2);
        const String a = Dump();
        TakeNotes();
        Frames(1);
        EXPECT_EQ(TakeNotes(), "30 300");
        const String b = Dump();

        ASSERT_TRUE(TryLoadDump(a).has_value());

        EXPECT_EQ(Dump(), a);
        TakeNotes();
        Frames(1);
        EXPECT_EQ(TakeNotes(), "30 300");
        EXPECT_EQ(Dump(), b);
    }

    TEST_F(StateDumpScriptTest, ScriptsASpawnedNodeGainedOrLostSinceItsFileComeBack) {
        WriteCounter();
        WriteFile(_dir / "config" / "nodes" / "DumpPair.xml", Format(R"(<node contentVersion="{}" name="Made"><components><component type="TransformComponent"/>{}{}</components></node>)",
                                                                     kContentVersion, CounterElement(10), CounterElement(100)));
        WriteScript("pairs.luau", R"(
function S:start() self:spawn("nodes/DumpPair", "Less") self:spawn("nodes/DumpPair", "More") end
function S:save() return {} end
function S:restore() end
)");
        Play(Format(R"(<node name="Less"/><node name="More"/>{})", ScriptNode("Spawner", "pairs.luau")));
        Frames(2);
        SceneNode& less = *Node("Less").GetChildren().front();
        less.RemoveComponent(*less.GetComponent("ScriptComponent"));
        // A third one behind the two, and the transform behind it: the file's node has it ahead of them
        SceneNode& more = *Node("More").GetChildren().front();
        more.AddComponent(MakeCounter(7));
        ASSERT_TRUE(more.MoveComponent(*more.GetComponent("TransformComponent"), more.GetComponents().size() - 1));
        Frames(2);
        const String a = Dump();
        TakeNotes();
        Frames(2);
        const String b = Dump();
        ASSERT_TRUE(Has(TakeNotes(), "600")) << b.c_str();

        LoadDump(a);

        EXPECT_EQ(Dump(), a);
        Frames(2);
        EXPECT_EQ(Dump(), b);
    }

    TEST_F(StateDumpScriptTest, ARunStateThatNamesNoOneComponentRefusesTheDump) {
        WriteCounter();
        Play(Format(R"(<node name="Unit"><components><component type="TransformComponent"/>{}{}</components></node>)", CounterElement(10), CounterElement(100)));
        Frames(2);
        const String a = Dump();

        const auto refusal = [&](StringView what, StringView by) {
            String bad = a;
            const size_t at = bad.find(what.data(), 0, what.size());
            EXPECT_NE(at, String::npos) << bad.c_str();
            if (at == String::npos) {
                return String{};
            }
            bad.replace(at, what.size(), by.data(), by.size());
            const auto loaded = TryLoadDump(bad);
            EXPECT_FALSE(loaded.has_value());
            return loaded.has_value() ? String{} : loaded.error().detail;
        };
        const String second = refusal(R"( index="1")", "");
        EXPECT_TRUE(Has(second, "two run states of one component")) << second.c_str();
        const String beyond = refusal(R"( index="1")", R"( index="2")");
        EXPECT_TRUE(Has(beyond, "which it does not have")) << beyond.c_str();
        const String unread = refusal(R"( index="1")", R"( index="-1")");
        EXPECT_TRUE(Has(unread, "index does not read")) << unread.c_str();
        const String twice = refusal(R"(<component type="TransformComponent")", R"(<component type="TransformComponent"/><component type="TransformComponent")");
        EXPECT_TRUE(Has(twice, "two components of the type")) << twice.c_str();
        ASSERT_TRUE(TryLoadDump(a).has_value());
    }

}  // namespace BECore::Tests
