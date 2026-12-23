// `self:spawn` and `self:clone` of a script (LuauHost): what they make, what they refuse, how much of it there may be, and that spawning and removing
// are safe under the engine's own walks and leave nothing in the edited scene

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/RecordingRenderer.h>
#include <Common/UIInputEvents.h>
#include <Events/ConfigEvents.h>
#include <Events/InputEvents.h>
#include <LuauHost/LuauLimits.h>
#include <LuauHost/ScriptSystem.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ScriptSpawnTest : public ScriptSceneTest {
        protected:
            ScriptSpawnTest() : ScriptSceneTest("script_spawn") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                FileSystem& files = CoreManager::GetFileSystem();
                _engineLayers = files.GetMountLayers(MountPoints::config);
                MakeDirectory(_dir / "config");
                MakeDirectory(_dir / "config" / "nodes");
                ASSERT_TRUE(files.Mount(MountPoints::config, _dir / "config"));
                WriteBullet(3.0f);
                FrameArena::Advance();
            }

            // FileSystem has no call to take one layer out: the mount point goes and the engine's layers come back in their order
            void TearDown() override {
                _session.Reset();
                EngineEnvironment::UseSceneManager({});
                FileSystem& files = CoreManager::GetFileSystem();
                files.Unmount(MountPoints::config);
                for (const Path& layer : _engineLayers) {
                    EXPECT_TRUE(files.Mount(MountPoints::config, layer));
                }
                ScriptSceneTest::TearDown();
            }

            void WriteNodeFile(const char* name, StringView text) {
                WriteFile(_dir / "config" / "nodes" / name, text);
            }

            /// `nodes/SpawnBullet`: a node with a transform at @p x and one child
            void WriteBullet(float x) {
                WriteNodeFile("SpawnBullet.xml",
                              Format(R"(<node contentVersion="{}" name="Bullet"><components><component type="TransformComponent" x="{}"/></components><children><node name="Tip"/></children></node>)",
                                     kContentVersion, x));
            }

            /// The script file @p name whose chunk also has `code(f)` and `message(f)`: the status name of what @p f raised, or the whole text
            void WriteSpawnScript(const char* name, StringView body) {
                WriteScript(name, Format("{}{}", kHelpers, body));
            }

            static constexpr StringView kHelpers = R"(
local function message(f)
    local ok, text = pcall(f)
    return ok and "ok" or text
end
local function code(f)
    local text = message(f)
    return string.match(text, ": ([%a_]+): ") or text
end)";

            static constexpr StringView kBoard =
                R"(<node name="Board"><children><node name="Template" layer="4"><components><component type="TransformComponent" x="7"/></components><children><node name="Keep"/><node name="Drop"/></children></node></children></node>)";

            ScriptRuntime& Runtime() {
                return Require(Root().TryGetScene()).GetOrMakeSystem<ScriptSystem>().GetRuntime();
            }

            static size_t ChildCount(const SceneNode& node, StringView name) {
                size_t count = 0;
                for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                    count += child->GetName().ToStringView() == name ? 1 : 0;
                }
                return count;
            }

            static size_t NodeCount(const SceneNode& node) {
                size_t count = 1;
                for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                    count += NodeCount(*child);
                }
                return count;
            }

            PlaySession _session;

        private:
            Vector<Path> _engineLayers;
        };

    }  // namespace

    TEST_F(ScriptSpawnTest, ASpawnedNodeIsUnderTheParentGivenAndRunsItsScript) {
        WriteNodeFile("SpawnScripted.xml", Format(R"(<node contentVersion="{}" name="Scripted"><components><component type="ScriptComponent" script="{}"/></components></node>)", kContentVersion,
                                                  VirtualPath("born.luau")));
        WriteSpawnScript("born.luau", R"(
function S:start() self:note("born " .. self:node().name) end)");
        WriteSpawnScript("spawner.luau", R"(
function S:start()
    local first = self:spawn("nodes/SpawnBullet", "Board")
    self:note(first.name .. " " .. first:component("TransformComponent").x .. " " .. tostring(first:exists()))
    first:component("TransformComponent").x = 11
    local second = self:spawn("nodes/SpawnBullet", "", "Named")
    self:spawn("nodes/SpawnBullet", second, "Under")
    self:note(second.name .. " " .. tostring(second == self:node("Named")) .. " " .. tostring(first == self:node("Board/Bullet")))
    self:spawn("nodes/SpawnScripted", "Board")
    self:note("spawned")
end)");
        Load(Format("{}{}", ScriptNode("Actor", "spawner.luau"), kBoard));

        Frame();
        EXPECT_EQ(Script("Actor")._error, "");
        // The new script starts at its first update, which a spawn from `start` still meets in this frame
        EXPECT_EQ(TakeNotes(), "Bullet 3 true Named true true spawned born Scripted");

        SceneNode& board = Node("Board");
        ASSERT_EQ(board.GetChildren().size(), 3u);
        SceneNode& bullet = *board.GetChildren()[1];
        EXPECT_EQ(bullet.GetName(), "Bullet"_intern);
        EXPECT_TRUE(bullet.IsGenerated());
        EXPECT_EQ(bullet.GetSourceRef(), "nodes/SpawnBullet"_intern);
        EXPECT_EQ(bullet.GetChildren().size(), 1u);
        EXPECT_FLOAT_EQ(SceneXOf(&bullet), 11.0f);
        EXPECT_EQ(board.GetChildren()[2]->GetName(), "Scripted"_intern);
        EXPECT_EQ(Root().GetChildren().back()->GetName(), "Named"_intern);
        EXPECT_EQ(ChildCount(Node("Named"), "Under"), 1u);
    }

    TEST_F(ScriptSpawnTest, ACloneIsAGeneratedCopyWithoutWhatIsBeingRemoved) {
        WriteSpawnScript("cloner.luau", R"(
function S:start()
    local template = self:node("Board/Template")
    template.visible = false
    template:node("Drop"):remove()
    local copy = self:clone(template, "", "Copy")
    self:note(copy.layer .. " " .. tostring(copy:node("Keep") ~= nil) .. " " .. tostring(copy:node("Drop")))
    local bullet = self:spawn("nodes/SpawnBullet", "Board")
    bullet:component("TransformComponent").x = 20
    local again = self:clone(bullet, copy)
    self:note(again.name .. " " .. again:component("TransformComponent").x .. " " .. tostring(again == bullet))
    self:clone("Board/Template", "Board/Template")
end)");
        Load(Format("{}{}", ScriptNode("Actor", "cloner.luau"), kBoard));

        Frame();
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "4 true nil Bullet 20 false");

        SceneNode& copy = Node("Copy");
        EXPECT_TRUE(copy.IsGenerated());
        // So a script may hide the template it clones
        EXPECT_TRUE(copy.IsVisible());
        EXPECT_EQ(copy.GetChildren().size(), 2u);
        EXPECT_FLOAT_EQ(SceneXOf(&copy), 7.0f);
        // Under itself too: the copy is read before it is attached
        SceneNode& nested = *Node("Board").GetChildren().front()->GetChildren().back();
        EXPECT_EQ(nested.GetName(), "Template"_intern);
        EXPECT_EQ(nested.GetChildren().size(), 1u);
    }

    TEST_F(ScriptSpawnTest, WhatCannotBeMadeIsAnErrorAndLeavesNoNode) {
        WriteNodeFile("SpawnBroken.xml", "<node contentVersion=");
        WriteNodeFile("SpawnOld.xml", R"(<node name="Old"/>)");
        WriteSpawnScript("wrong.luau", R"(
function S:start()
    local gone = self:spawn("nodes/SpawnBullet", "", "Gone")
    gone:remove()
    self:note(code(function() self:spawn("nodes/SpawnNobody", "") end))
    self:note(code(function() self:spawn("nodes/SpawnBroken", "") end))
    self:note(code(function() self:spawn("nodes/SpawnOld", "") end))
    self:note(code(function() self:spawn("../SpawnBullet", "") end))
    self:note(code(function() self:spawn("nodes/SpawnBullet", "Nowhere") end))
    self:note(code(function() self:spawn("nodes/SpawnBullet", string.rep("a/", 100)) end))
    self:note(code(function() self:spawn("nodes/SpawnBullet", gone) end))
    self:note(code(function() self:spawn("nodes/SpawnBullet") end))
    self:note(code(function() self:spawn("nodes/SpawnBullet", 1) end))
    self:note(code(function() self.spawn("nodes/SpawnBullet", "") end))
    self:note(code(function() self:spawn("nodes/SpawnBullet", "", "") end))
    self:note(code(function() self:spawn("nodes/SpawnBullet", "", string.rep("n", 256)) end))
    self:note(code(function() self:spawn("nodes/SpawnBullet", "", "a\0b") end))
    self:note(code(function() self:spawn("nodes/SpawnBullet", "", 1) end))
    self:note(code(function() self:clone("", "") end))
    self:note(code(function() self:clone("Nowhere", "") end))
    self:note(code(function() self:clone(gone, "") end))
    self:note(code(function() self:clone("Actor", "Nowhere") end))
end)");
        Load(ScriptNode("Actor", "wrong.luau"));
        const size_t before = Root().GetChildren().size();

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "not_found not_found not_found bad_arguments not_found invalid_path stale_handle bad_arguments bad_arguments bad_arguments "
                               "bad_arguments bad_arguments bad_arguments bad_arguments bad_arguments not_found stale_handle not_found");
        EXPECT_EQ(Root().GetChildren().size(), before);
    }

    TEST_F(ScriptSpawnTest, TheNodesAliveAndTheCallsOfAFrameAreBounded) {
        WriteSpawnScript("greedy.luau", R"(
function S:start()
    self:on("ActionEvent", function(_, event)
        if event.action == "Spawn" then
            self:note(message(function() self.last = self:spawn("nodes/SpawnBullet", "", "Shot") end))
        elseif event.action == "Clone" then
            self:note(message(function() self:clone("Board/Template", "") end))
        else
            self.last:remove()
        end
    end)
end)");
        Load(Format("{}{}", ScriptNode("Actor", "greedy.luau"), kBoard));
        Frame();
        const auto ask = [](const char* action) { InputEvents::ActionEvent::Emit(PoolString::Intern(StringView(action))); };
        // A bullet is two nodes, the template three
        Runtime().GetVm().SetLimits(LuauLimits{.spawnedNodes = 5, .frameSpawns = 0});

        ask("Spawn");
        ask("Spawn");
        EXPECT_EQ(TakeNotes(), "ok ok");
        ask("Spawn");
        String refused = TakeNotes();
        EXPECT_TRUE(Has(refused, "limit_exceeded") && Has(refused, "at most 5 spawned nodes")) << refused.c_str();
        ask("Clone");
        EXPECT_TRUE(Has(TakeNotes(), "limit_exceeded"));
        EXPECT_EQ(ChildCount(Root(), "Shot"), 2u);

        // A removal by the script frees its nodes at once, one by the app too
        ask("Remove");
        ask("Spawn");
        EXPECT_EQ(TakeNotes(), "ok");
        Frame();
        ask("Spawn");
        EXPECT_TRUE(Has(TakeNotes(), "limit_exceeded"));
        Root().RemoveChild(&Node("Shot"));
        Root().RemoveChild(&Node("Shot"));
        ask("Clone");
        EXPECT_EQ(TakeNotes(), "ok");

        Runtime().GetVm().SetLimits(LuauLimits{.spawnedNodes = 0, .frameSpawns = 2});
        FrameArena::Advance();
        ask("Spawn");
        ask("Clone");
        EXPECT_EQ(TakeNotes(), "ok ok");
        ask("Spawn");
        refused = TakeNotes();
        EXPECT_TRUE(Has(refused, "limit_exceeded") && Has(refused, "at most 2 spawn and clone calls")) << refused.c_str();
        FrameArena::Advance();
        ask("Spawn");
        EXPECT_EQ(TakeNotes(), "ok");
    }

    TEST_F(ScriptSpawnTest, ClonesOfTheLastCloneKeepTheirIdsShort) {
        WriteSpawnScript("chain.luau", R"(
function S:start() self.last = self:node("Marked") end
function S:update()
    for _ = 1, 50 do
        local copy = self:clone(self.last, "")
        self.last:remove()
        self.last = copy
    end
end)");
        Load(Format(R"({}<node name="Marked" refId="spawnChain"/>)", ScriptNode("Actor", "chain.luau")));

        for (int i = 0; i < 8; ++i) {
            Frame();
        }

        EXPECT_EQ(Script("Actor")._error, "");
        // A number is free again once its node has left, so the highest is what one frame holds
        EXPECT_LE(Node("Marked").GetRefId().ToStringView().size(), StringView("spawnChain-52").size());
    }

    TEST_F(ScriptSpawnTest, ACloneWhoseIdsDoNotFitTheInternBudgetIsRefused) {
        WriteSpawnScript("spent.luau", R"(
function S:start()
    self:note(code(function() self:clone("Marked", "") end))
end)");
        Load(Format(R"({}<node name="Marked" refId="spawnSpent"/>)", ScriptNode("Actor", "spent.luau")));
        Runtime().GetHost().SetInternBytes(0);
        const size_t before = Root().GetChildren().size();

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "limit_exceeded");
        EXPECT_EQ(Root().GetChildren().size(), before);
    }

    TEST_F(ScriptSpawnTest, AStopCannotSpawnOrClone) {
        WriteSpawnScript("last.luau", R"(
function S:stop()
    local log = self:find("Log", "ScriptProbeComponent")
    log:Note(code(function() self:spawn("nodes/SpawnBullet", "") end))
    log:Note(code(function() self:clone("Log", "") end))
end)");
        Load(ScriptNode("Actor", "last.luau"));
        Frame();
        const size_t before = Root().GetChildren().size();

        Node("Actor").RemoveComponent("ScriptComponent"_intern);

        EXPECT_EQ(TakeNotes(), "not_callable not_callable");
        EXPECT_EQ(Root().GetChildren().size(), before);
    }

    TEST_F(ScriptSpawnTest, ANodeFileIsReadOnceUntilAConfigChanges) {
        WriteSpawnScript("again.luau", R"(
function S:start()
    self:on("ActionEvent", function()
        self:note(tostring(self:spawn("nodes/SpawnBullet", ""):component("TransformComponent").x))
    end)
end)");
        Load(ScriptNode("Actor", "again.luau"));
        Frame();
        const auto ask = [] { InputEvents::ActionEvent::Emit("Spawn"_intern); };

        ask();
        EXPECT_EQ(TakeNotes(), "3");
        WriteBullet(8.0f);
        ask();
        EXPECT_EQ(TakeNotes(), "3");

        ConfigEvents::ConfigChangedEvent::Emit("SpawnBullet"_intern, ConfigEvents::ConfigChangeCause::Reloaded);
        ask();
        EXPECT_EQ(TakeNotes(), "8");
    }

    TEST_F(ScriptSpawnTest, TheScriptOfTheGuidesSpawnRecipeFiresBulletsAndRemovesThem) {
        const Path root = AbsoluteNormalPath(Path(__FILE__).Parent().Parent().Parent());
        const String text = ReadFile(root / "tools" / "control" / "guide" / "scripts.md");
        const StringView guide(text);
        constexpr StringView kOpen = "```lua\n";
        const size_t recipe = guide.find("## Spawn and remove nodes");
        ASSERT_NE(recipe, StringView::npos);
        const size_t open = guide.find(kOpen, recipe);
        ASSERT_NE(open, StringView::npos);
        const size_t end = guide.find("\n```", open + kOpen.size());
        ASSERT_NE(end, StringView::npos);
        WriteFile(_dir / "gun.luau", guide.substr(open + kOpen.size(), end - open - kOpen.size()));
        WriteNodeFile("Bullet.xml", Format(R"(<node contentVersion="{}" name="Bullet"><components><component type="TransformComponent"/></components></node>)", kContentVersion));
        Load(ScriptNode("Gun", "gun.luau"));
        Require(Node("Gun").FindTransform()).SetPosition2D({100.0f, 30.0f});
        Frame();

        InputEvents::ActionEvent::Emit("Jump"_intern);

        TransformComponent& bullet = Require(Node("Bullet").FindTransform());
        EXPECT_FLOAT_EQ(bullet.GetPosition2D().x, 100.0f);
        EXPECT_FLOAT_EQ(bullet.GetPosition2D().y, 30.0f);
        Frame();
        EXPECT_LT(bullet.GetPosition2D().y, 30.0f);
        for (int i = 0; i < 8; ++i) {
            Frame();
        }
        EXPECT_EQ(FindNodeBelow(Root(), "Bullet"), nullptr) << "a bullet past the top is removed";

        // One removed by someone else is forgotten without an error
        InputEvents::ActionEvent::Emit("Jump"_intern);
        Root().RemoveChild(&Node("Bullet"));
        Frame();
        EXPECT_EQ(Script("Gun")._error, "");
    }

    TEST_F(ScriptSpawnTest, AClickedNodeRemovesItselfAndSpawnsAnotherFromItsHandler) {
        const IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
        CoreManager::GetRendererManager().SetRenderer(renderer);
        constexpr StringView kButton = R"(<component type="RectComponent" width="100" height="100"/><component type="ClickableComponent" actionName="{}"/>)";
        WriteNodeFile("SpawnButton.xml",
                      Format(R"(<node contentVersion="{}" name="Next"><components><component type="TransformComponent"/>{}</components></node>)", kContentVersion, Format(kButton, "Next")));
        WriteSpawnScript("button.luau", R"(
function S:start()
    self:on("ActionEvent", function(_, event)
        self:note(event.action)
        if event.action == "Hit" then
            self:spawn("nodes/SpawnButton", "")
            self:node():remove()
        end
    end)
end)");
        Load(ScriptNode("Button", "button.luau", Format(kButton, "Hit")));
        Frame();
        _manager->DrawAll();

        PressLeftAt(10.0f, 10.0f);
        // Hidden at once: the next press of the same frame does not reach it
        PressLeftAt(10.0f, 10.0f);

        EXPECT_EQ(TakeNotes(), "Hit");
        Frame();
        EXPECT_EQ(FindNodeBelow(Root(), "Button"), nullptr);
        EXPECT_EQ(ChildCount(Root(), "Next"), 1u);
        _manager.Reset();
        CoreManager::GetRendererManager().SetRenderer({});
    }

    TEST_F(ScriptSpawnTest, AContactHandlerRemovesTheSensorAndTheBallAndSpawnsABody) {
        constexpr StringView kBall = R"(<component type="RectComponent" width="40" height="40"/><component type="RigidBodyComponent"/><component type="SphereColliderComponent"/>)";
        WriteNodeFile("SpawnPebble.xml",
                      Format(R"(<node contentVersion="{}" name="Pebble"><components><component type="TransformComponent" x="380" y="100"/>{}</components></node>)", kContentVersion, kBall));
        WriteSpawnScript("zone.luau", R"(
function S:start()
    self:on("ActionEvent", function(_, event)
        if event.action == "Enter" then
            self:note("entered " .. event.value)
            self:node(event.value):remove()
            self:node():remove()
            self:spawn("nodes/SpawnPebble", "")
        end
    end)
end)");
        Load(Format(
            R"(<node name="World"><components><component type="PhysicsWorld2DComponent"/></components></node>{}<node name="Ball"><components><component type="TransformComponent" x="380" y="100"/>{}</components></node>)",
            ScriptNode(
                "Zone", "zone.luau",
                R"(<component type="RectComponent" width="200" height="40"/><component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent" sensor="true" enterAction="Enter"/>)",
                300.0f),
            kBall));
        Require(Node("Zone").FindTransform()).SetPosition2D({300.0f, 200.0f});

        for (int i = 0; i < 128 && FindNodeBelow(Root(), "Pebble") == nullptr; ++i) {
            Frame();
        }

        EXPECT_EQ(TakeNotes(), "entered Ball");
        EXPECT_EQ(FindNodeBelow(Root(), "Zone"), nullptr);
        EXPECT_EQ(FindNodeBelow(Root(), "Ball"), nullptr);
        const float spawnedAt = Require(Node("Pebble").FindTransform()).GetPosition2D().y;
        for (int i = 0; i < 16; ++i) {
            Frame();
        }
        EXPECT_GT(Require(Node("Pebble").FindTransform()).GetPosition2D().y, spawnedAt) << "the spawned body falls";
    }

    TEST_F(ScriptSpawnTest, ARemovalFromAnEventOfAPausedAppLeavesAtTheNextUpdate) {
        WriteSpawnScript("paused.luau", R"(
function S:start()
    self:on("ActionEvent", function()
        self:node("Board"):remove()
    end)
end)");
        Load(Format("{}{}", ScriptNode("Actor", "paused.luau"), kBoard));
        Frame();
        CoreManager::GetPause().SetPaused(true);

        InputEvents::ActionEvent::Emit("Remove"_intern);
        EXPECT_TRUE(Node("Board").IsPendingRemoval());
        CoreManager::GetTime().Hold();
        _manager->UpdateAll();

        EXPECT_EQ(FindNodeBelow(Root(), "Board"), nullptr);
        CoreManager::GetPause().SetPaused(false);
    }

    TEST_F(ScriptSpawnTest, AStopOfAPlayLeavesTheEditedSceneAsItWasAndTheNextPlaySpawnsFromZero) {
        WriteSpawnScript("played.luau", R"(
function S:start()
    self:spawn("nodes/SpawnBullet", "")
    self:spawn("nodes/SpawnBullet", "Board")
    self:clone("Board/Template", "Board")
    self:node("Board/Template/Drop"):remove()
    self:note("spawned")
end)");
        Load(Format("{}{}", ScriptNode("Actor", "played.luau"), kBoard));
        EngineEnvironment::UseSceneManager(_manager);
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.Clear();
        const size_t edited = NodeCount(Root());
        _session.BeginEditing();

        for (int play = 0; play < 2; ++play) {
            _session.Play(true);
            // What one Play spawns: two bullets of two nodes and the template of three
            Runtime().GetVm().SetLimits(LuauLimits{.spawnedNodes = 7});
            Frame();
            EXPECT_EQ(Script("Actor")._error, "") << "play " << play;
            EXPECT_EQ(TakeNotes(), "spawned");
            EXPECT_EQ(NodeCount(Root()), edited + 6);

            _session.Stop();

            EXPECT_EQ(NodeCount(Root()), edited);
            EXPECT_EQ(ChildCount(Node("Board"), "Template"), 1u);
            EXPECT_EQ(ChildCount(Require(FindNodeBelow(Node("Board"), "Template")), "Drop"), 1u);
            EXPECT_FALSE(history.IsDirty());
        }
        history.Clear();
    }

    TEST_F(ScriptSpawnTest, ASceneSaveOfARunningAppWritesNoSpawnedNode) {
        WriteSpawnScript("saved.luau", R"(
function S:start()
    self:spawn("nodes/SpawnBullet", "", "SpawnedAtTheRoot")
    self:clone("Board/Template", "Board", "SpawnedUnderTheBoard")
    self:note("spawned")
end)");
        const Path root = _dir / "root";
        MakeDirectory(root);
        MakeDirectory(root / "config");
        const Path sceneFile = root / "config" / "SceneConfig.xml";
        WriteFile(sceneFile, Format(R"(<SceneManager contentVersion="{}"><scenes><scene type="Scene" name="Main"><nodes>{}{}{}</nodes></scene></scenes></SceneManager>)", kContentVersion, kLogNode,
                                    ScriptNode("Actor", "saved.luau"), kBoard));
        FileSystem files;
        files.AddContentRoot(root);
        files.Initialize();
        ConfigManager configs{files};
        configs.Initialize();
        _manager = LoadSceneManager(configs.GetConfig(ConfigNames::scene), MakeFileSystemNodeLoader(files));
        _manager->Initialize();
        Scene* const main = _manager->GetSceneByName("Main"_intern);
        ControlService service;
        RegisterSceneSaveControl(service, [main] { return main; }, [&configs] { return &configs; });
        Frame();
        ASSERT_EQ(TakeNotes(), "spawned");

        const ControlReply reply = CallControlText(service, 1, "scene_save", {});

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const String saved = ReadFile(sceneFile);
        EXPECT_TRUE(Has(saved, "Template")) << saved.c_str();
        EXPECT_FALSE(Has(saved, "Spawned")) << saved.c_str();
        _manager.Reset();
        service.Shutdown();
    }

    TEST_F(ScriptSpawnTest, ASteadyFrameAmongSpawnedNodesAllocatesNothing) {
        constexpr int kSpawned = 300;
        WriteNodeFile("SpawnMover.xml",
                      Format(R"(<node contentVersion="{}" name="Mover"><components><component type="TransformComponent"/><component type="ScriptComponent" script="{}"/></components></node>)",
                             kContentVersion, VirtualPath("mover.luau")));
        WriteSpawnScript("mover.luau", R"(
function S:start() self.body = self:component("TransformComponent") end
function S:update(dt) self.body.x = self.body.x + dt end)");
        WriteSpawnScript("filler.luau", Format(R"(
function S:start()
    self:spawn("nodes/SpawnMover", "")
    for _ = 1, {} do self:spawn("nodes/SpawnBullet", "") end
end)",
                                               kSpawned));
        Load(ScriptNode("Actor", "filler.luau"));
        for (int i = 0; i < 3; ++i) {
            Frame();
        }
        ASSERT_EQ(Script("Actor")._error, "");
        ASSERT_EQ(ChildCount(Root(), "Bullet"), static_cast<size_t>(kSpawned));
        const float moved = SceneXOf(&Node("Mover"));

        ExpectNoAllocations([this] { Frame(); });

        EXPECT_GT(SceneXOf(&Node("Mover")), moved);
    }

}  // namespace BECore::Tests
