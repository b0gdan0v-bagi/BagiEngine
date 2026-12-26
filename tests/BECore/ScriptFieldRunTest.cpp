// The declared fields of a script as members of its running instance (LuauHost)

#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/InputEvents.h>
#include <LuauHost/ScriptControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ScriptFieldComponentRunTest : public ScriptSceneTest {
        protected:
            ScriptFieldComponentRunTest() : ScriptSceneTest("sfrun") {}

            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                ScriptSceneTest::TearDown();
            }

            /// The script file @p name: a class whose literal declares @p fields, with `note` and @p body. A field is read from that literal only
            void WriteFieldScript(const char* name, StringView fields, StringView body) {
                WriteFile(_dir / name, Format("local S = {{ fields = {{ {} }} }}\nfunction S:note(text) self:find('Log', 'ScriptProbeComponent'):Note(text) end\n{}\nreturn S\n", fields, body));
            }

            /// A node of the name with a ScriptComponent of @p script whose `values` hold @p values
            String FieldNode(StringView name, const char* script, StringView values = {}) {
                return Format(R"(<node name="{}"><components><component type="TransformComponent"/>{}</components></node>)", name, FieldComponent(script, values));
            }

            String FieldComponent(const char* script, StringView values) {
                return Format(R"(<component type="ScriptComponent" script="{}">{}</component>)", VirtualPath(script), values.empty() ? String() : Format("<values>{}</values>", values));
            }

            static String Entry(StringView name, StringView type, StringView value) {
                return Format(R"(<item name="{}" type="{}" value="{}"/>)", name, type, value);
            }

            /// A write as `scene_set` makes it: by reflection, then the component is told the field
            void Write(StringView node, StringView path, const PropertyValue& value, StringView told) {
                ScriptComponent& component = Script(node);
                const auto written = SetProperty(TypedRef::Of(component), path, value);
                ASSERT_TRUE(written.has_value()) << written.error().message.c_str();
                component.OnPropertyWritten(told);
            }

            float X(StringView node) {
                return Require(Node(node).GetComponent<TransformComponent>()).GetPosition2D().x;
            }
        };

        /// Every type of field
        constexpr StringView kMoverFields = R"(speed = 1, label = "plain", loop = true, offset = vector.create(0, 16, 0), tint = { type = "color", default = "#ff880040" })";

        constexpr StringView kMover = R"(
function S:start()
    local tint = self.tint
    self:note(table.concat({self.speed, self.label, tostring(self.loop), self.offset.y, tint.r, tint.g, tint.b, tint.a}, " "))
end
function S:update()
    local t = self:component("TransformComponent")
    t.x = t.x + self.speed
end)";

    }  // namespace

    TEST_F(ScriptFieldComponentRunTest, NodesOfOneScriptBehaveByTheirOwnValues) {
        WriteFieldScript("mover.luau", kMoverFields, kMover);
        Load(Format("{}{}", FieldNode("Fast", "mover.luau", Format("{}{}{}", Entry("speed", "number", "5"), Entry("label", "string", "own"), Entry("tint", "color", "#01020304"))),
                    FieldNode("Plain", "mover.luau")));

        Frame();

        EXPECT_EQ(X("Fast"), 5.0f) << Script("Fast")._error.c_str();
        EXPECT_EQ(X("Plain"), 1.0f) << Script("Plain")._error.c_str();
        const String notes = TakeNotes();
        EXPECT_TRUE(Has(notes, "5 own true 16 1 2 3 4")) << notes.c_str();
        EXPECT_TRUE(Has(notes, "1 plain true 16 255 136 0 64")) << notes.c_str();
    }

    TEST_F(ScriptFieldComponentRunTest, AWriteOfValuesSetsOnlyWhatItChangedAndRestartsNothing) {
        WriteFieldScript("actor.luau", R"(speed = 1, label = "plain")", R"(
function S:start()
    self:note("start")
    self.speed = 100
end
function S:update() self:note(self.speed .. "/" .. self.label) end)");
        WriteScript("writer.luau", R"(
function S:start()
    self:on("ActionEvent", function(self) bagi.set(self:find("Actor", "ScriptComponent"), "values.label", "scripted") end)
end)");
        Load(Format("{}{}", FieldNode("Actor", "actor.luau"), FieldNode("Writer", "writer.luau")));
        Frame();
        ASSERT_EQ(TakeNotes(), "start 100/plain") << Script("Actor")._error.c_str();

        InputEvents::ActionEvent::Emit("Poke"_intern);
        Frame();
        EXPECT_EQ(TakeNotes(), "100/scripted") << Script("Writer")._error.c_str();

        ASSERT_NO_FATAL_FAILURE(Write("Actor", "values.speed", int64_t{7}, "values"));
        Frame();
        EXPECT_EQ(TakeNotes(), "7/scripted");

        // The inspector names no field
        ASSERT_NO_FATAL_FAILURE(Write("Actor", "values.label", String("shown"), ""));
        Frame();
        EXPECT_EQ(TakeNotes(), "7/shown");

        // What an undo does: the whole value is loaded aside and moved in
        Script("Actor")._values = ScriptFieldValues{};
        Script("Actor").OnPropertyWritten("values");
        Frame();
        EXPECT_EQ(TakeNotes(), "1/plain");
        // Only a value that was written is saved, never what the script gave itself
        EXPECT_TRUE(Script("Actor")._values.GetEntries().empty());
    }

    TEST_F(ScriptFieldComponentRunTest, AStartedInstanceFollowsSceneSetItsUndoAndItsRedo) {
        WriteFieldScript("echo.luau", "speed = 1", "function S:update() self:note(tostring(self.speed)) end");
        Load(FieldNode("Actor", "echo.luau"));
        Frame();
        ASSERT_EQ(TakeNotes(), "1") << Script("Actor")._error.c_str();

        ControlService service;
        SceneEditHistory history;
        const auto scene = [this] { return Require(_manager).GetSceneByName("Main"_intern); };
        RegisterSceneControl(service, scene, {}, &history);
        RegisterSceneUndoControl(service, scene, history);

        const ControlReply set = CallControlText(service, 1, "scene_set", R"({"node":"Actor","component":"ScriptComponent","path":"values.speed","value":7})");
        ASSERT_TRUE(set.IsOk()) << set.ErrorMessage().c_str();
        Frame();
        EXPECT_EQ(TakeNotes(), "7");

        const ControlReply undone = CallControlText(service, 1, "undo");
        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        Frame();
        EXPECT_EQ(TakeNotes(), "1");

        const ControlReply redone = CallControlText(service, 1, "redo");
        ASSERT_TRUE(redone.IsOk()) << redone.ErrorMessage().c_str();
        Frame();
        EXPECT_EQ(TakeNotes(), "7") << Script("Actor")._error.c_str();
    }

    TEST_F(ScriptFieldComponentRunTest, AReloadGivesTheNewDeclarationsAndWarnsOfWhatItNoLongerReads) {
        WriteFieldScript("patrol.luau", "speed = 1, range = 5", R"(
function S:start() self:note(self.speed .. " " .. self.range) end)");
        Load(FieldNode("Actor", "patrol.luau", Format("{}{}", Entry("speed", "number", "9"), Entry("range", "number", "7"))));
        Frame();
        ASSERT_EQ(TakeNotes(), "9 7") << Script("Actor")._error.c_str();

        // `speed` is renamed and `range` takes another type
        WriteFieldScript("patrol.luau", R"(pace = 2, range = "far")", R"(
function S:start() self:note(tostring(self.speed) .. " " .. self.pace .. " " .. self.range) end)");
        ControlService service;
        RegisterScriptControl(service);
        EngineEnvironment::UseSceneManager(_manager);
        LogRecorder log;
        const ControlReply reloaded = CallControlText(service, 1, "script_reload");
        ASSERT_TRUE(reloaded.IsOk()) << reloaded.ErrorMessage().c_str();
        Frame();
        LogEvent::Flush();

        EXPECT_EQ(TakeNotes(), "nil 2 far") << Script("Actor")._error.c_str();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"'Actor'", "field 'speed'", "field 'range'"}), 1u);
    }

    TEST_F(ScriptFieldComponentRunTest, AFrozenInstanceTakesNoValueAndSaysSo) {
        WriteFieldScript("frozen.luau", "speed = 1", "function S:start() table.freeze(self) end");
        Load(FieldNode("Actor", "frozen.luau"));
        Frame();
        ASSERT_EQ(Script("Actor")._error, "");

        ASSERT_NO_FATAL_FAILURE(Write("Actor", "values.speed", int64_t{7}, "values"));

        EXPECT_TRUE(Has(Script("Actor")._error, "frozen")) << Script("Actor")._error.c_str();
    }

    TEST_F(ScriptFieldComponentRunTest, ASpawnAndACloneHaveTheValuesOfTheirSource) {
        WriteFieldScript("born.luau", "speed = 1", R"(
function S:start() self:note(self:node().name .. "=" .. self.speed) end)");
        WriteScript("spawner.luau", R"(
function S:start()
    self:spawn("nodes/FieldBorn", "", "Spawned")
    self:clone("Template", "", "Cloned")
end)");
        FileSystem& files = CoreManager::GetFileSystem();
        const Vector<Path> engineLayers = files.GetMountLayers(MountPoints::config);
        MakeDirectory(_dir / "config");
        MakeDirectory(_dir / "config" / "nodes");
        ASSERT_TRUE(files.Mount(MountPoints::config, _dir / "config"));
        WriteFile(_dir / "config" / "nodes" / "FieldBorn.xml",
                  Format(R"(<node contentVersion="{}" name="Born"><components>{}</components></node>)", kContentVersion, FieldComponent("born.luau", Entry("speed", "number", "3"))));

        Load(Format("{}{}", FieldNode("Actor", "spawner.luau"), FieldNode("Template", "born.luau", Entry("speed", "number", "4"))));
        Frame();
        Frame();

        // FileSystem has no call to take one layer out: the mount point goes and the engine's layers come back in their order
        files.Unmount(MountPoints::config);
        for (const Path& layer : engineLayers) {
            EXPECT_TRUE(files.Mount(MountPoints::config, layer));
        }

        const String notes = TakeNotes();
        EXPECT_TRUE(Has(notes, "Template=4")) << notes.c_str();
        EXPECT_TRUE(Has(notes, "Spawned=3")) << notes.c_str() << Script("Actor")._error.c_str();
        EXPECT_TRUE(Has(notes, "Cloned=4")) << notes.c_str();
    }

    TEST_F(ScriptFieldComponentRunTest, TheScriptOfTheGuidesFieldsRecipeMovesEachNodeByItsOwnSpeed) {
        const Path root = AbsoluteNormalPath(Path(__FILE__).Parent().Parent().Parent());
        const String text = ReadFile(root / "tools" / "control" / "guide" / "scripts.md");
        const StringView guide(text);
        constexpr StringView kOpen = "```lua\n";
        const size_t recipe = guide.find("## One script, its own values on each node");
        ASSERT_NE(recipe, StringView::npos);
        const size_t open = guide.find(kOpen, recipe);
        const size_t end = guide.find("\n```", open + kOpen.size());
        ASSERT_NE(end, StringView::npos);
        WriteFile(_dir / "patrol.luau", guide.substr(open + kOpen.size(), end - open - kOpen.size()));

        Load(Format("{}{}", FieldNode("Slow", "patrol.luau"), FieldNode("Fast", "patrol.luau", Entry("speed", "number", "200"))));
        Frame();

        EXPECT_EQ(Script("Fast")._error, "");
        EXPECT_GT(X("Slow"), 0.0f);
        EXPECT_GT(X("Fast"), X("Slow"));
    }

    TEST_F(ScriptFieldComponentRunTest, ASteadyFrameOfAScriptWithFieldsAllocatesNothing) {
        WriteFieldScript("mover.luau", kMoverFields, kMover);
        Load(FieldNode("Actor", "mover.luau", Entry("label", "string", "a text too long to be held inside the string itself")));
        for (int i = 0; i < 4; ++i) {
            Frame();
        }
        ASSERT_EQ(Script("Actor")._error, "");

        ExpectNoAllocations([this] {
            for (int i = 0; i < 16; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
