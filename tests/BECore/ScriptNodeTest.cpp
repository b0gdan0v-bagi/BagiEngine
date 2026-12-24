// The node values of a script (LuauHost): `self:node`, their members, and what a removed node answers

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Events/InputEvents.h>
#include <LuauHost/ScriptComponent.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ScriptNodeTest : public ScriptSceneTest {
        protected:
            ScriptNodeTest() : ScriptSceneTest("script_node") {}

            /// The script file @p name whose chunk also has `code(f)`: `ok`, or the status name of what @p f raised
            void WriteNodeScript(const char* name, StringView body) {
                WriteScript(name, Format("{}{}", kCode, body));
            }

            static constexpr StringView kCode = R"(
local function code(f)
    local ok, message = pcall(f)
    return ok and "ok" or (string.match(message, ": ([%a_]+): ") or message)
end)";

            /// A node with a transform and a child, which scripts act on
            static constexpr StringView kTarget =
                R"(<node name="Target" layer="2"><components><component type="TransformComponent" x="1"/></components><children><node name="Kid"/></children></node>)";
        };

    }  // namespace

    TEST_F(ScriptNodeTest, TheMembersReadAndWriteTheNodeAndOneNodeIsOneValue) {
        WriteNodeScript("members.luau", R"(
function S:start()
    local me = self:node()
    local target = self:node("Target")
    local kid = target:node("Kid")
    self:note(me.name .. " " .. target.name .. " " .. kid.name .. " " .. self:node("").name)
    self:note(tostring(self:node("Nobody")) .. " " .. tostring(target:node("Nobody")) .. " " .. tostring(target:component("NoSuchComponent")))
    local seen = { [target] = "seen" }
    self:note(tostring(target == self:node("Target")) .. " " .. tostring(me == self:node("Actor")) .. " " .. tostring(target:node("") == target))
    self:note(seen[self:node("Target")] .. " " .. tostring(target == kid))
    self:note(target.layer .. " " .. tostring(target.visible) .. " " .. tostring(target:exists()))
    target.layer = -3
    target.visible = false
    target:component("TransformComponent").x = 5
    self:note(target.layer .. " " .. tostring(target.visible))
end)");
        Load(Format("{}{}", ScriptNode("Actor", "members.luau"), kTarget));

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "Actor Target Kid Root nil nil nil true true true seen false 2 true true -3 false");
        EXPECT_EQ(Node("Target").GetLayer(), -3);
        EXPECT_FALSE(Node("Target").IsVisible());
        EXPECT_FLOAT_EQ(SceneXOf(&Node("Target")), 5.0f);
    }

    TEST_F(ScriptNodeTest, WhatANodeValueDoesNotTakeIsAnError) {
        WriteNodeScript("wrong.luau", R"(
function S:start()
    local target = self:node("Target")
    self:note(code(function() target.name = "x" end))
    self:note(code(function() target.remove = 1 end))
    self:note(code(function() target.size = 1 end))
    self:note(code(function() return target.size end))
    self:note(code(function() target.layer = 1.5 end))
    self:note(code(function() target.layer = 0 / 0 end))
    self:note(code(function() target.layer = "1" end))
    self:note(code(function() target.visible = 1 end))
    self:note(code(function() return target.component("TransformComponent") end))
    self:note(code(function() return bagi.get(target, "name") end))
    self:note(code(function() bagi.set(target, "layer", 1) end))
    self:note(code(function() self:on(target, "changed", function() end) end))
    self:note(code(function() self:component("ScriptProbeComponent").number = target end))
    self:note(code(function() return self:node("\\q") end))
    self:note(code(function() self:node(""):remove() end))
end)");
        Load(Format("{}{}", ScriptNode("Actor", "wrong.luau", R"(<component type="ScriptProbeComponent"/>)"), kTarget));

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "read_only read_only not_found not_found out_of_range out_of_range type_mismatch type_mismatch bad_arguments bad_arguments bad_arguments bad_arguments type_mismatch "
                               "invalid_path bad_arguments");
        EXPECT_EQ(Node("Target").GetLayer(), 2);
    }

    TEST_F(ScriptNodeTest, ARemovedNodeAndItsComponentsAreStaleFromTheCallOn) {
        WriteNodeScript("remove.luau", R"(
function S:start()
    self.target = self:node("Target")
    self.kid = self.target:node("Kid")
    self.transform = self.target:component("TransformComponent")
    self.componentOf = self.target.component
    self.target:remove()
    self:report()
end
function S:report()
    local target = self.target
    self:note(tostring(target:exists()) .. " " .. tostring(self.kid:exists()))
    self:note(code(function() return target.name end))
    self:note(code(function() target.layer = 1 end))
    self:note(code(function() return self.componentOf(target, "TransformComponent") end))
    self:note(code(function() return target:node("Kid") end))
    self:note(code(function() target:remove() end))
    self:note(code(function() return self.transform.x end))
    self:note(tostring(self:node("Target")) .. " " .. tostring(self:find("Target", "TransformComponent")))
end
function S:update() self:report() end)");
        Load(Format("{}{}", ScriptNode("Actor", "remove.luau"), kTarget));
        const IntrusivePtr<SceneNode> target(&Node("Target"));
        // The `ok` is `remove`: a node that is gone, a second time in the same hook too, is nothing to remove
        const String stale = "false false stale_handle stale_handle stale_handle stale_handle ok stale_handle nil nil";

        Frame();

        // At the call in `start`, while the node is still in the tree, and in the `update` of the same frame, when it is gone
        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), Format("{} {}", stale, stale));
        EXPECT_EQ(target->GetParent(), nullptr);
    }

    TEST_F(ScriptNodeTest, AValueOfANodeThatCodeRemovedIsStale) {
        WriteNodeScript("held.luau", R"(
function S:start() self.target = self:node("Target") end
function S:update() self:note(tostring(self.target:exists()) .. ":" .. code(function() return self.target.name end)) end)");
        Load(Format("{}{}", ScriptNode("Actor", "held.luau"), kTarget));
        Frame();
        EXPECT_EQ(TakeNotes(), "true:ok");

        Root().RemoveChild(&Node("Target"));
        Frame();

        EXPECT_EQ(TakeNotes(), "false:stale_handle");
    }

    TEST_F(ScriptNodeTest, ANodeThatRemovesItselfRunsToTheEndOfTheCallAndStopsOnce) {
        constexpr StringView kBody = R"(
function S:leave() self:node():remove() self:note("removed:" .. tostring(self:node())) end
function S:start() self:note("start") if WHERE == "start" then self:leave() end end
function S:fixedUpdate() self:note("fixed") if WHERE == "fixedUpdate" then self:leave() end end
function S:update() self:note("update") if WHERE == "update" then self:leave() end end
function S:stop() self:note("stop") end)";
        const struct {
            const char* where;
            const char* notes;
        } cases[] = {{"start", "start removed:nil stop"}, {"fixedUpdate", "start fixed removed:nil stop"}, {"update", "start fixed update removed:nil stop"}};

        for (const auto& [where, notes] : cases) {
            SCOPED_TRACE(where);
            const String file = Format("leave_{}.luau", where);
            WriteNodeScript(file.c_str(), Format("\nlocal WHERE = \"{}\"{}", where, kBody));
            Load(ScriptNode("Actor", file.c_str()));

            Frame();
            Frame();

            EXPECT_EQ(TakeNotes(), notes);
            EXPECT_EQ(FindNodeBelow(Root(), "Actor"), nullptr);
        }
    }

    TEST_F(ScriptNodeTest, AHandlerOfARemovedNodeHearsNoMoreEvents) {
        WriteNodeScript("event.luau", R"(
function S:start() self:on("ActionEvent", self.onAction) end
function S:onAction() self:note("poked") self:node():remove() end
function S:stop() self:note("stop") end)");
        Load(ScriptNode("Actor", "event.luau"));
        Frame();

        InputEvents::ActionEvent::Emit("Poke"_intern);
        InputEvents::ActionEvent::Emit("Poke"_intern);
        EXPECT_EQ(TakeNotes(), "poked");
        Frame();

        EXPECT_EQ(TakeNotes(), "stop");
        EXPECT_EQ(FindNodeBelow(Root(), "Actor"), nullptr);
    }

    TEST_F(ScriptNodeTest, AScriptBelowARemovedNodeRunsNoMoreAndStopsOnce) {
        WriteNodeScript("victim.luau", R"(
function S:fixedUpdate() self:note("fixed") end
function S:update() self:note("update") end
function S:stop() self:note("stop") end)");
        WriteNodeScript("killer.luau", R"(
function S:update() if self.ran then self:node("Holder"):remove() end self.ran = true end)");
        // The script of the node defined last runs first
        Load(Format(R"(<node name="Holder"><children>{}</children></node>{})", ScriptNode("Victim", "victim.luau"), ScriptNode("Killer", "killer.luau")));
        Frame();
        EXPECT_EQ(TakeNotes(), "fixed update");

        Frame();
        EXPECT_EQ(TakeNotes(), "fixed stop");
        Frame();

        EXPECT_EQ(TakeNotes(), "");
        EXPECT_EQ(FindNodeBelow(Root(), "Holder"), nullptr);
    }

    TEST_F(ScriptNodeTest, RemoveFromStopOrFromAnEndedInstanceIsRefused) {
        WriteNodeScript("stop.luau", R"(
function S:stop()
    self:note(code(function() self:node("Target"):remove() end))
    self:note(code(function() self:node():remove() end))
end
function S:update() end)");
        WriteNodeScript("ended.luau", R"(
function S:update()
    local log = self:find("Log", "ScriptProbeComponent")
    local target = self:node("Target")
    self:component("ScriptProbeComponent"):RemoveScript()
    log:Note("after " .. code(function() target:remove() end))
end)");
        Load(Format("{}{}{}", ScriptNode("Actor", "stop.luau"), ScriptNode("Ended", "ended.luau", R"(<component type="ScriptProbeComponent"/>)"), kTarget));
        Frame();
        EXPECT_EQ(TakeNotes(), "after not_callable");

        Node("Actor").RemoveComponent("ScriptComponent"_intern);
        Frame();

        EXPECT_EQ(TakeNotes(), "not_callable not_callable");
        EXPECT_NE(FindNodeBelow(Root(), "Target"), nullptr);
        EXPECT_NE(FindNodeBelow(Root(), "Actor"), nullptr);
    }

    TEST_F(ScriptNodeTest, ParentAndChildrenWalkTheTreeAndLeaveOutWhatIsBeingRemoved) {
        WriteNodeScript("walk.luau", R"(
local function names(list)
    local held = {}
    for place, node in list do held[place] = node.name end
    return "[" .. table.concat(held, " ") .. "]"
end
function S:start()
    local root = self:node("")
    local box = self:node("Box")
    local first = box:children()[1]
    self:note(tostring(root:parent()) .. " " .. tostring(box:parent() == root) .. " " .. tostring(first:parent() == box) .. " " .. tostring(first == self:node("Box/A")))
    self:note(names(box:children()) .. names(first:children()))
    self:node("Box/B"):remove()
    self:note(names(box:children()))
    local read = box.children
    box:remove()
    self:note(code(function() return read(box) end) .. " " .. code(function() return first:parent() end) .. " " .. code(function() return first:worldPosition() end))
    self:note(code(function() return root.parent() end))
end)");
        Load(Format("{}{}", ScriptNode("Actor", "walk.luau"), R"(<node name="Box"><children><node name="A"/><node name="B"/><node name="C"/></children></node>)"));

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "nil true true true [A B C][] [A C] stale_handle stale_handle stale_handle bad_arguments");
    }

    TEST_F(ScriptNodeTest, AWorldPositionComposesTheTransformsAbove) {
        WriteNodeScript("place.luau", R"(
local function place(node, point)
    local at = node:worldPosition(point)
    return at == nil and "nil" or string.format("%d,%d,%d", math.round(at.x), math.round(at.y), math.round(at.z))
end
function S:start()
    local turned = self:node("Turned/Bare/Part")
    self:note(place(self:node()) .. " " .. place(self:node("Turned")) .. " " .. place(turned) .. " " .. place(turned, vector.create(5, 0, 0)))
    self:note(place(self:node("Turned/Bare")) .. " " .. place(self:node("")) .. " " .. place(self:node("Deep/Part")))
    self:note(code(function() return turned:worldPosition(1) end))
end)");
        Load(Format(
            "{}{}{}", ScriptNode("Actor", "place.luau", {}, 7.0f),
            R"(<node name="Turned"><components><component type="TransformComponent" x="100" y="50"/></components><children><node name="Bare"><children>)"
            R"(<node name="Part"><components><component type="TransformComponent" x="10"/></components></node></children></node></children></node>)",
            R"(<node name="Deep"><components><component type="TransformComponent" z="5"/></components><children><node name="Part"><components><component type="TransformComponent" x="10"/></components></node></children></node>)"));
        TransformComponent& turned = Require(Node("Turned").GetComponent<TransformComponent>());
        turned.SetRotationDegrees(90.0f);
        turned.SetScale2D({2.0f, 2.0f});
        Require(Node("Deep").GetComponent<TransformComponent>()).SetRotation(Quat::FromAxisAngle({0.0f, 1.0f, 0.0f}, std::numbers::pi_v<float> / 2.0f));

        Frame();

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "7,0,0 100,50,0 100,70,0 100,80,0 nil nil 0,0,-5 bad_arguments");
    }

    TEST_F(ScriptNodeTest, TheNodeOfAnActionIsANodeValueAndNoneIsNil) {
        WriteNodeScript("action.luau", R"(
function S:start() self:on("ActionEvent", self.heard) end
function S:heard(event)
    local node = event.node
    if node == nil then self:note(event.action .. " nil") return end
    self:note(event.action .. " " .. tostring(node == self:node()) .. " " .. tostring(node == self:node("Target")) .. " " .. tostring(node:exists()))
end)");
        Load(Format("{}{}", ScriptNode("Actor", "action.luau"), kTarget));
        Frame();
        const NodeId target = Node("Target").GetNodeId();
        const NodeId kid = Require(FindNodeBelow(Node("Target"), "Kid")).GetNodeId();

        // No script has a value of the target yet: the event makes it
        InputEvents::ActionEvent::Emit("target"_intern, PoolString{}, target);
        InputEvents::ActionEvent::Emit("own"_intern, PoolString{}, Node("Actor").GetNodeId());
        InputEvents::ActionEvent::Emit("key"_intern);
        Require(_manager->GetSceneByName("Main"_intern)).RemoveNodeLater(Node("Target"));
        Frame();
        InputEvents::ActionEvent::Emit("gone"_intern, PoolString{}, target);
        InputEvents::ActionEvent::Emit("unseen"_intern, PoolString{}, kid);

        EXPECT_EQ(Script("Actor")._error, "");
        EXPECT_EQ(TakeNotes(), "target false true true own true false true key nil gone false false false unseen false false false") << "the last node had left before any value of it was made";
    }

    TEST_F(ScriptNodeTest, ASteadyFrameThatReadsNodeValuesAllocatesNothing) {
        WriteNodeScript("steady.luau", R"(
function S:update()
    local target = self:node("Target")
    local me = self:node()
    me.layer = target.layer
    target:component("TransformComponent").x = 1
    self.kid = target:node("Kid")
    self.alive = self.kid:exists()
    for _, child in target:children() do
        self.above = child:parent()
        self.at = target:worldPosition(vector.create(1, 1, 0))
    end
end)");
        Load(Format("{}{}", ScriptNode("Actor", "steady.luau"), kTarget));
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
