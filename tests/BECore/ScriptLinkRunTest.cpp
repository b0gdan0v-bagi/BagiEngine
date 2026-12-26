// The `node`, `nodes` and `choice` fields of a script as members of its running instance (LuauHost)

#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/TestFiles.h>
#include <LuauHost/ScriptControl.h>
#include <LuauHost/ScriptState.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kFields = R"(door = { type = "node" }, spots = { type = "nodes" }, mode = { type = "choice", options = { "walk", "fly" } })";

        /// Notes what the members of `self` hold: the node, the list by place, the choice
        constexpr StringView kShow = R"(
function S:show()
    local held = {}
    for place, spot in self.spots do
        held[#held + 1] = place .. "=" .. (spot:exists() and spot.name or "gone")
    end
    local door = self.door
    local name = door == nil and "nil" or (door:exists() and door.name or "gone")
    self:note(self:node().name .. ":" .. name .. " [" .. table.concat(held, " ") .. "] " .. #self.spots .. " " .. self.mode)
end)";

        /// A target and a spot under a hall, and a spot of the root
        constexpr StringView kTargets = R"(<node name="Hall"><children><node name="Door" refId="d1"/></children></node><node name="Spot" refId="s1"/>)";

        class ScriptLinkRunTest : public ScriptSceneTest {
        protected:
            ScriptLinkRunTest() : ScriptSceneTest("slrun") {}

            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                ScriptSceneTest::TearDown();
            }

            /// The script file @p name: a class whose literal declares kFields, with `note`, `show` and @p body
            void WriteLinkScript(const char* name, StringView body) {
                WriteFile(_dir / name,
                          Format("local S = {{ fields = {{ {} }} }}\nfunction S:note(text) self:find('Log', 'ScriptProbeComponent'):Note(text) end\n{}\n{}\nreturn S\n", kFields, kShow, body));
            }

            String LinkComponent(const char* script, StringView values) const {
                return Format(R"(<component type="ScriptComponent" script="{}">{}</component>)", VirtualPath(script), values.empty() ? String() : Format("<values>{}</values>", values));
            }

            String LinkNode(StringView name, const char* script, StringView values = {}, StringView children = {}) const {
                return Format(R"(<node name="{}"><components>{}</components><children>{}</children></node>)", name, LinkComponent(script, values), children);
            }

            static String Door(StringView id) {
                return Format(R"(<item name="door" type="node" value="{}"/>)", id);
            }

            static String Spots(std::initializer_list<StringView> ids) {
                String items;
                for (const StringView id : ids) {
                    items += Format(R"(<item value="{}"/>)", id);
                }
                return Format(R"(<item name="spots" type="nodes" value=""><items>{}</items></item>)", items);
            }

            /// A write as `scene_set` makes it: by reflection, then the component is told
            void Write(StringView node, StringView path, const PropertyValue& value) {
                ScriptComponent& component = Script(node);
                const auto written = SetProperty(TypedRef::Of(component), path, value, SetOptions{.allowInterning = true});
                ASSERT_TRUE(written.has_value()) << written.error().message.c_str();
                component.OnPropertyWritten("values");
            }
        };

    }  // namespace

    TEST_F(ScriptLinkRunTest, SelfHoldsNodeValuesAndTheChoiceFromStartOn) {
        WriteLinkScript("links.luau", R"(
function S:start()
    self:show()
    if self.door then
        self:note(tostring(self.door == self:node("Hall/Door")) .. " " .. tostring(self.spots[2] == self.door))
    end
end)");
        Load(Format("{}{}{}", LinkNode("Button", "links.luau", Format(R"({}{}<item name="mode" type="choice" value="fly"/>)", Door("d1"), Spots({"s1", "gone", "d1"}))),
                    LinkNode("Empty", "links.luau", Format("{}{}", Door(""), Spots({"gone"}))), kTargets));

        Frame();

        EXPECT_EQ(Script("Button")._error, "");
        EXPECT_EQ(Script("Empty")._error, "");
        // The nodes start in no order that is a promise
        const String notes = TakeNotes();
        EXPECT_TRUE(Has(notes, "Button:Door [1=Spot 2=Door] 2 fly true true")) << notes.c_str();
        EXPECT_TRUE(Has(notes, "Empty:nil [] 0 walk")) << notes.c_str();
    }

    TEST_F(ScriptLinkRunTest, ARenamedTargetStaysHeldAndARemovedOneNoLongerExists) {
        WriteLinkScript("watch.luau", R"(
function S:update() self:show() end)");
        Load(Format("{}{}", LinkNode("Button", "watch.luau", Format("{}{}", Door("d1"), Spots({"d1", "s1"}))), kTargets));
        Frame();
        ASSERT_EQ(TakeNotes(), "Button:Door [1=Door 2=Spot] 2 walk") << Script("Button")._error.c_str();

        Require(Node("Hall").GetChildren().front().Get()).SetName("Gate"_intern);
        Frame();
        EXPECT_EQ(TakeNotes(), "Button:Gate [1=Gate 2=Spot] 2 walk");

        Require(_manager->GetSceneByName("Main"_intern)).RemoveNodeLater(Node("Spot"));
        Frame();
        EXPECT_EQ(TakeNotes(), "Button:Gate [1=Gate 2=gone] 2 walk");
        EXPECT_EQ(Script("Button")._error, "");
    }

    TEST_F(ScriptLinkRunTest, AChangeOfValuesSetsOnlyTheMovedMembersAndRestartsNothing) {
        WriteLinkScript("actor.luau", R"(
function S:start()
    self:note("start")
    self.spots = { self:node() }
end
function S:update() self:show() end)");
        Load(Format("{}{}", LinkNode("Button", "actor.luau", Door("d1")), kTargets));
        Frame();
        ASSERT_EQ(TakeNotes(), "start Button:Door [1=Button] 1 walk") << Script("Button")._error.c_str();

        // What the script gave itself stays while its value does not move
        ASSERT_NO_FATAL_FAILURE(Write("Button", "values.door", String("s1")));
        ASSERT_NO_FATAL_FAILURE(Write("Button", "values.mode", String("fly")));
        Frame();
        EXPECT_EQ(TakeNotes(), "Button:Spot [1=Button] 1 fly");

        // What an undo does: the whole value is loaded aside and moved in
        Script("Button")._values = ScriptFieldValues{};
        Script("Button").OnPropertyWritten("values");
        Frame();
        EXPECT_EQ(TakeNotes(), "Button:nil [1=Button] 1 walk");
    }

    TEST_F(ScriptLinkRunTest, AnUnsetOrBrokenLinkIsOneErrorLineWhenItIsGivenAndTheScriptRunsOn) {
        WriteLinkScript("run.luau", R"(
function S:update() self:show() end)");
        WriteFile(_dir / "optional.luau", R"(return { fields = { door = { type = "node", optional = true }, spots = { type = "nodes", optional = true } } })");
        Load(Format("{}{}{}", LinkNode("Button", "run.luau", Spots({"s1", "", "gone"})), LinkNode("Free", "optional.luau", Door("lost")), kTargets));
        LogRecorder log;

        Frame();
        LogEvent::Flush();

        EXPECT_EQ(TakeNotes(), "Button:nil [1=Spot] 1 walk");
        EXPECT_EQ(Script("Button")._error, "");
        const String button = Format("Script '{}' of node 'Button': field ", VirtualPath("run.luau"));
        EXPECT_EQ(log.Messages(LogLevel::Error, {"'Button'"}),
                  (Vector<String>{button + "'door': the link is not set", button + "'spots[1]': the link is not set", button + "'spots[2]': no node has the id 'gone'"}));
        EXPECT_EQ(log.Messages(LogLevel::Error, {"'Free'"}), Vector<String>{Format("Script '{}' of node 'Free': field 'door': no node has the id 'lost'", VirtualPath("optional.luau"))});

        Frame();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"field "}), 4u) << "a steady frame says nothing";

        ASSERT_NO_FATAL_FAILURE(Write("Button", "values.door", String("away")));
        Frame();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"'door': no node has the id 'away'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"field "}), 5u) << "only the value that moved is said again";
    }

    TEST_F(ScriptLinkRunTest, TheLinksOfACloneAndOfASpawnedNodeFilePointInsideEachCopy) {
        // Each says whether its link is to the child of its own node
        WriteLinkScript("own.luau", R"(
function S:start()
    local me = self:node()
    self:note(me.name .. "=" .. tostring(self.door == me:node("Lamp")) .. "," .. tostring(self.spots[1] and self.spots[1].name))
end)");
        WriteScript("spawner.luau", R"(
function S:start()
    self:clone("Template", "", "Cloned")
    self:spawn("nodes/LinkedMachine", "", "Left")
    self:spawn("nodes/LinkedMachine", "", "Right")
end)");
        FileSystem& files = CoreManager::GetFileSystem();
        const Vector<Path> engineLayers = files.GetMountLayers(MountPoints::config);
        MakeDirectory(_dir / "config");
        MakeDirectory(_dir / "config" / "nodes");
        ASSERT_TRUE(files.Mount(MountPoints::config, _dir / "config"));
        WriteFile(_dir / "config" / "nodes" / "LinkedMachine.xml",
                  Format(R"(<node contentVersion="{}" name="Machine"><components>{}</components><children><node name="Lamp" refId="lamp"/></children></node>)", kContentVersion,
                         LinkComponent("own.luau", Door("lamp"))));

        Load(Format("{}{}{}", ScriptNode("Actor", "spawner.luau"), LinkNode("Template", "own.luau", Format("{}{}", Door("in"), Spots({"out"})), R"(<node name="Lamp" refId="in"/>)"),
                    R"(<node name="Sun" refId="out"/>)"));
        Frame();
        Frame();

        // FileSystem has no call to take one layer out: the mount point goes and the engine's layers come back in their order
        files.Unmount(MountPoints::config);
        for (const Path& layer : engineLayers) {
            EXPECT_TRUE(files.Mount(MountPoints::config, layer));
        }

        const String notes = TakeNotes();
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_TRUE(Has(notes, "Template=true,Sun")) << notes.c_str();
        EXPECT_TRUE(Has(notes, "Cloned=true,Sun")) << notes.c_str();
        EXPECT_TRUE(Has(notes, "Left=true,nil")) << notes.c_str();
        EXPECT_TRUE(Has(notes, "Right=true,nil")) << notes.c_str();
    }

    TEST_F(ScriptLinkRunTest, AHotReloadHoldsTheLinksAgain) {
        WriteLinkScript("again.luau", R"(
function S:start() self:show() end)");
        Load(Format("{}{}", LinkNode("Button", "again.luau", Format("{}{}", Door("d1"), Spots({"s1"}))), kTargets));
        Frame();
        ASSERT_EQ(TakeNotes(), "Button:Door [1=Spot] 1 walk") << Script("Button")._error.c_str();

        WriteLinkScript("again.luau", R"(
function S:start() self:note("new") self:show() end)");
        ControlService service;
        RegisterScriptControl(service);
        EngineEnvironment::UseSceneManager(_manager);
        const ControlReply reloaded = CallControlText(service, 1, "script_reload");
        ASSERT_TRUE(reloaded.IsOk()) << reloaded.ErrorMessage().c_str();
        Frame();

        EXPECT_EQ(TakeNotes(), "new Button:Door [1=Spot] 1 walk") << Script("Button")._error.c_str();
    }

    TEST_F(ScriptLinkRunTest, ScriptStateShowsTheNodesSelfHolds) {
        WriteLinkScript("state.luau", "");
        Load(Format("{}{}", LinkNode("Button", "state.luau", Format("{}{}", Door("d1"), Spots({"s1", "d1"}))), kTargets));
        Frame();
        ControlService service;
        RegisterScriptStateControl(service, [this] { return _manager->GetSceneByName("Main"_intern); });

        const ControlReply door = CallControlText(service, 1, "script_state", R"({"node":"Button","member":"door"})");
        const ControlReply spots = CallControlText(service, 1, "script_state", R"({"node":"Button","member":"spots"})");

        ASSERT_TRUE(door.IsOk()) << door.ErrorMessage().c_str();
        ASSERT_TRUE(spots.IsOk()) << spots.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(door.Result(), "value"), R"({"node":"Hall/Door"})");
        EXPECT_EQ(RawOf(spots.Result(), "value"), R"([{"node":"Spot"},{"node":"Hall/Door"}])");
    }

    TEST_F(ScriptLinkRunTest, TheScriptOfTheGuidesLinkRecipeShowsItsSpotsInTheModeThatFlies) {
        const Path root = AbsoluteNormalPath(Path(__FILE__).Parent().Parent().Parent());
        const String text = ReadFile(root / "tools" / "control" / "guide" / "scripts.md");
        const StringView guide(text);
        constexpr StringView kOpen = "```lua\n";
        const size_t recipe = guide.find("## Fields that name nodes, and choices");
        ASSERT_NE(recipe, StringView::npos);
        const size_t open = guide.find(kOpen, recipe);
        const size_t end = guide.find("\n```", open + kOpen.size());
        ASSERT_NE(end, StringView::npos);
        WriteFile(_dir / "switch.luau", guide.substr(open + kOpen.size(), end - open - kOpen.size()));
        Load(Format("{}{}", LinkNode("Button", "switch.luau", Format("{}{}", Door("d1"), Spots({"s1"}))), kTargets));
        Node("Spot").SetVisible(false);
        ASSERT_NO_FATAL_FAILURE(Write("Button", "values.mode", String("fly")));

        Frame();

        EXPECT_EQ(Script("Button")._error, "");
        EXPECT_TRUE(Node("Spot").IsVisible());
    }

    TEST_F(ScriptLinkRunTest, ASteadyFrameThatReadsTheHeldNodesAllocatesNothing) {
        WriteLinkScript("steady.luau", R"(
function S:update()
    self.alive = self.door:exists()
    for _, spot in self.spots do
        self.alive = spot:exists()
    end
end)");
        Load(Format("{}{}", LinkNode("Button", "steady.luau", Format("{}{}", Door("d1"), Spots({"s1", "d1"}))), kTargets));
        for (int i = 0; i < 4; ++i) {
            Frame();
        }
        ASSERT_EQ(Script("Button")._error, "");

        ExpectNoAllocations([this] {
            for (int i = 0; i < 16; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
