// `self:spawn` and `self:clone` of a script (LuauHost): what they make, what they refuse and how much of it there may be

#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/ScriptSceneFixture.h>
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

}  // namespace BECore::Tests
