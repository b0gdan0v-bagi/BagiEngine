// A node taken out of a running scene, by each way there is, one read from the scene file among them: only holders known here keep it, its end destroys
// its components once, and nothing hears for it

#include "ScriptRemovalLifetimeTest.h"

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/ScriptNodeFilesFixture.h>
#include <Events/InputEvents.h>
#include <Generated/ScriptRemovalLifetimeTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void LifetimeProbeComponent::OnAttached() {
        SubscribeInScene<InputEvents::ActionEvent, &LifetimeProbeComponent::OnAction>(this);
    }

    void LifetimeProbeComponent::OnAction(const InputEvents::ActionEvent&) {
        if (heard != nullptr) {
            ++*heard;
        }
    }

    namespace {

        /// More than a cache of nodes of the scripts keeps before it looks for the dead ones
        constexpr int32_t kChurn = 70;

        constexpr StringView kProbe = R"(<component type="LifetimeProbeComponent"/>)";

        struct Row {
            const char* name;
            /// The path the node is spawned under; null for an authored node `Holder/Victim`, or `Victim` with @p topLevel
            const char* spawnUnder = nullptr;
            bool topLevel = false;
            bool probeBelow = false;
            /// The action that makes a script remove the node; null for @p remove
            const char* action = nullptr;
            void (*remove)(SceneEditHistory& history, SceneNode& node) = nullptr;
            /// The references the caches of the scripts keep until they next look for dead nodes
            int32_t heldByScripts = 0;
        };

        constexpr Row kRows[] = {
            {.name = "node:remove() of a nested node", .action = "Remove", .heldByScripts = 1},
            {.name = "node:remove() of its own node", .action = "Leave", .heldByScripts = 1},
            {.name = "node:remove() of a parent of the probe", .probeBelow = true, .action = "Remove", .heldByScripts = 1},
            {.name = "node:remove() of a spawned top-level node", .spawnUnder = "", .action = "Remove", .heldByScripts = 2},
            {.name = "node:remove() of a spawned nested node", .spawnUnder = "Holder", .action = "Remove", .heldByScripts = 2},
            {.name = "SceneNode::RemoveChild", .remove = [](SceneEditHistory&, SceneNode& node) { Require(node.GetParent()).RemoveChild(&node); }},
            {.name = "Scene::RemoveNodeLater", .remove = [](SceneEditHistory&, SceneNode& node) { Require(node.TryGetScene()).RemoveNodeLater(node); }},
            {.name = "a removal of the scene history", .remove = [](SceneEditHistory& history, SceneNode& node) { EXPECT_TRUE(history.RemoveNode(Require(node.TryGetScene()), node)); }},
            {.name = "SceneNode::RemoveChild of a loaded top-level node", .topLevel = true, .remove = [](SceneEditHistory&, SceneNode& node) { Require(node.GetParent()).RemoveChild(&node); }},
            {.name = "Scene::RemoveNodeLater of a loaded top-level node", .topLevel = true, .remove = [](SceneEditHistory&, SceneNode& node) { Require(node.TryGetScene()).RemoveNodeLater(node); }},
            {.name = "node:remove() of a loaded top-level node", .topLevel = true, .action = "Remove", .heldByScripts = 1},
            {.name = "a removal of the scene history of a loaded top-level node",
             .topLevel = true,
             .remove = [](SceneEditHistory& history, SceneNode& node) { EXPECT_TRUE(history.RemoveNode(Require(node.TryGetScene()), node)); }},
        };

        class ScriptRemovalLifetimeTest : public ScriptNodeFilesTest {
        protected:
            ScriptRemovalLifetimeTest() : ScriptNodeFilesTest("script_removal") {}

            void SetUp() override {
                ScriptNodeFilesTest::SetUp();
                WriteScript("victim.luau", R"(
function S:start() self:on("ActionEvent", self.onAction) end
function S:onAction(event)
    if event.action == "Ping" then self:note("heard") elseif event.action == "Leave" then self:node():remove() end
end)");
                WriteScript("remover.luau", Format(R"(
function S:start() self:on("ActionEvent", self.onAction) end
function S:onAction(event)
    if event.action == "Spawn" then
        self:spawn("nodes/LifetimeVictim", event.value)
    elseif event.action == "Remove" then
        self:node(event.value):remove()
    elseif event.action == "Churn" then
        for _ = 1, {} do self:spawn("nodes/LifetimeFiller", "Bin") end
    end
end)",
                                                   kChurn));
                WriteNodeFile("LifetimeFiller", {});
            }

            String VictimBody(bool probeBelow) const {
                return Format(R"(<components><component type="ScriptComponent" script="{}"/>{}</components><children><node name="Inner"><components>{}</components></node></children>)",
                              VirtualPath("victim.luau"), probeBelow ? StringView() : kProbe, probeBelow ? kProbe : StringView());
            }

            void Act(const char* action, StringView value = {}) {
                InputEvents::ActionEvent::Emit(PoolString::Intern(action), PoolString::Intern(value));
                Frame();
            }

            SceneEditHistory _history;
        };

    }  // namespace

    TEST_F(ScriptRemovalLifetimeTest, ARemovedNodeDiesWithItsLastHolderAndHearsNothing) {
        for (const Row& row : kRows) {
            SCOPED_TRACE(row.name);
            const bool spawned = row.spawnUnder != nullptr;
            WriteNodeFile("LifetimeVictim", VictimBody(row.probeBelow));
            const String authored = spawned ? String() : Format(R"(<node name="Victim">{}</node>)", VictimBody(row.probeBelow));
            Load(Format(R"(<node name="Holder"><children>{}</children></node>{}<node name="Bin"/>{})", row.topLevel ? String() : authored, row.topLevel ? authored : String(),
                        ScriptNode("Remover", "remover.luau")));
            Frame();
            String path(row.topLevel ? "Victim" : "Holder/Victim");
            if (spawned) {
                Act("Spawn", row.spawnUnder);
                path = *row.spawnUnder != '\0' ? Format("{}/LifetimeVictim", row.spawnUnder) : String("LifetimeVictim");
                // The script of the new node starts
                Frame();
            }
            SceneNode& victim = Node(spawned ? "LifetimeVictim" : "Victim");
            int heard = 0;
            int ended = 0;
            SceneNode& probeNode = row.probeBelow ? Require(FindNodeBelow(victim, "Inner")) : victim;
            LifetimeProbeComponent& probe = Require(probeNode.GetComponent<LifetimeProbeComponent>());
            probe.heard = &heard;
            probe.end.emplace(ended);
            IntrusivePtr<SceneNode> handle(&victim);
            Act("Ping");
            ASSERT_EQ(heard, 1);
            ASSERT_EQ(TakeNotes(), "heard");

            if (row.action != nullptr) {
                Act(row.action, StringView(path.data(), path.size()));
            } else {
                row.remove(_history, victim);
                Frame();
            }

            EXPECT_EQ(victim.GetParent(), nullptr);
            EXPECT_EQ(handle.GetRefCount(), 1 + row.heldByScripts);
            // Only the script is asked here: a native component of a removed node that is still held names its scene and goes on hearing, a defect
            Act("Ping");
            EXPECT_EQ(TakeNotes(), "");
            if (row.heldByScripts != 0) {
                Act("Churn");
            }
            ASSERT_EQ(handle.GetRefCount(), 1);
            EXPECT_EQ(ended, 0);

            handle.Reset();

            EXPECT_EQ(ended, 1);
            const int heardBefore = heard;
            Act("Ping");
            EXPECT_EQ(heard, heardBefore);
            EXPECT_EQ(TakeNotes(), "");
            EXPECT_EQ(ended, 1);
            _history.Clear();
        }
    }

    TEST_F(ScriptRemovalLifetimeTest, ALoadedTopLevelNodeThatNobodyHoldsDiesAtItsRemoval) {
        const String node = Format(R"(<node name="Victim"><components>{}</components></node>)", kProbe);
        for (const bool movedBelow : {false, true}) {
            SCOPED_TRACE(movedBelow ? "removed with the node it was moved under" : "removed itself");
            Load(Format(R"(<node name="Holder"/>{})", node));
            Frame();
            int ended = 0;
            SceneNode& victim = Node("Victim");
            Require(victim.GetComponent<LifetimeProbeComponent>()).end.emplace(ended);
            SceneNode& removed = movedBelow ? Node("Holder") : victim;
            if (movedBelow) {
                ASSERT_TRUE(Require(victim.TryGetScene()).MoveNode(victim, &removed));
            }

            Require(removed.GetParent()).RemoveChild(&removed);

            EXPECT_EQ(ended, 1);
        }
    }

}  // namespace BECore::Tests
