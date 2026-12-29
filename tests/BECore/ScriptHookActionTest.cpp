// Every hook of a script, and OnDetached() and OnEnabledChanged() of a component, run every action on the tree their contract has: each cell ends in the
// refusal the docs name or in a tree that holds each node once

#include "ScriptHookActionTest.h"

#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <BECore/ScriptNodeFilesFixture.h>
#include <Common/ControlTestSupport.h>
#include <Common/LogRecorder.h>
#include <Events/InputEvents.h>
#include <Generated/ScriptHookActionTest.gen.hpp>
#include <LuauHost/ScriptComponent.h>
#include <LuauHost/ScriptControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void HookProbeComponent::OnDetached() {
        if (detached) {
            detached();
        }
    }

    void HookProbeComponent::OnEnabledChanged() {
        // What the action takes out may be this component's own node
        const IntrusivePtr<HookProbeComponent> keep(this);
        if (enabledChanged) {
            enabledChanged();
        }
    }

    namespace {

        /// Every node below @p node stands once, under the parent it names, in @p scene, with its components, and none is on its way out
        void ExpectSound(const SceneNode& node, const Scene& scene, HashSet<const SceneNode*>& seen) {
            for (const auto& component : node.GetComponents()) {
                EXPECT_EQ(component->TryGetNode(), &node) << node.GetName().CStr();
            }
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                SCOPED_TRACE(child->GetName().CStr());
                EXPECT_TRUE(seen.insert(child.Get()).second) << "the node stands twice";
                EXPECT_EQ(child->GetParent(), &node);
                EXPECT_EQ(child->TryGetScene(), &scene);
                EXPECT_FALSE(child->IsPendingRemoval());
                ExpectSound(*child, scene, seen);
            }
        }

        void ExpectSoundTree(Scene& scene) {
            HashSet<const SceneNode*> seen;
            ExpectSound(scene.GetRootNode(), scene, seen);
        }

        /// The nodes below @p node, by identity, with those on their way out marked
        void AppendNodes(String& out, const SceneNode& node) {
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                out += Format("{}{} ", child->GetRuntimeId(), child->IsPendingRemoval() ? "-" : "").c_str();
                AppendNodes(out, *child);
            }
        }

        CORE_ENUM(HookTrigger, uint8_t, Removal, ScriptWrite, Reload, Dump, DumpLoad, Event)

        struct Hook {
            const char* name;
            HookTrigger trigger;
            /// What the script declares for the hook; `act(instance)` runs the action once
            const char* code;
            /// The edits of the tree by the script itself are refused from it
            bool sealed = false;
        };

        constexpr const char* kStop = "function S:stop() act(self) end";
        constexpr const char* kSave = "function S:save() act(self) return {} end\nfunction S:restore() end";
        constexpr const char* kRestore = "function S:save() return {} end\nfunction S:restore() act(self) end";
        constexpr const char* kSaveLookup = R"(function S:restore() end
setmetatable(S, { __index = function(_, key)
    if key == "save" then
        act(victim)
        return function() return {} end
    end
end }))";
        constexpr const char* kRestoreLookup = R"(function S:save() return {} end
setmetatable(S, { __index = function(_, key)
    if key == "restore" then
        act(victim)
        return function() end
    end
end }))";
        constexpr const char* kStopLookup = R"(setmetatable(S, { __index = function(_, key)
    if key == "stop" then
        act(victim)
        return function() end
    end
end }))";

        constexpr Hook kHooks[] = {
            {"stop at a removal", HookTrigger::Removal, kStop, true},
            {"stop at a write of script", HookTrigger::ScriptWrite, kStop, true},
            {"save at a reload", HookTrigger::Reload, kSave},
            {"save at a state dump", HookTrigger::Dump, kSave, true},
            {"restore at a reload", HookTrigger::Reload, kRestore},
            {"restore at a dump load", HookTrigger::DumpLoad, kRestore},
            {"an event handler", HookTrigger::Event, ""},
            {"__index looking up save at a reload", HookTrigger::Reload, kSaveLookup},
            {"__index looking up save at a state dump", HookTrigger::Dump, kSaveLookup, true},
            {"__index looking up restore at a state dump", HookTrigger::Dump, kRestoreLookup, true},
            {"__index looking up stop at a removal", HookTrigger::Removal, kStopLookup, true},
            {"__index looking up stop at a write of script", HookTrigger::ScriptWrite, kStopLookup, true},
        };

        /// What the test does first, so that the call has something to put into the tree
        CORE_ENUM(Preparation, uint8_t, None, TakeItemAway, MoveFocus)

        /// Whether the call asks the scene to insert a node, which it refuses while a subtree leaves; `MayAsk` for one that a kept instance may serve
        CORE_ENUM(Insert, uint8_t, None, MayAsk, Asks)

        constexpr StringView kRefusal = "a subtree is being removed";

        struct Action {
            const char* name;
            /// Lua over the instance `v`; `PARENT` is the path of the node the actor stands under
            const char* code;
            /// An edit of the tree by the script itself
            bool edit = false;
            /// Run from the event handler it leaves other nodes than there were
            bool changesTree = true;
            /// Also with the actor under the world, so that the node acted on is once its parent and once another
            bool bothPlacements = false;
            Preparation preparation = Preparation::None;
            Insert inserts = Insert::None;
        };

        constexpr Action kActions[] = {
            {.name = "remove self", .code = "v:node():remove()", .edit = true},
            {.name = "remove sibling", .code = "v:node(PARENT .. '/Sibling'):remove()", .edit = true},
            {.name = "remove parent", .code = "v:node(PARENT):remove()", .edit = true},
            {.name = "spawn beside", .code = "v:spawn('nodes/HookLeaf', PARENT)", .edit = true},
            {.name = "spawn below", .code = "v:spawn('nodes/HookLeaf', v:node())", .edit = true},
            {.name = "clone beside", .code = "v:clone(PARENT .. '/Sibling', PARENT)", .edit = true},
            {.name = "clone below", .code = "v:clone(PARENT .. '/Sibling', v:node())", .edit = true},
            {.name = "board Show of a new key",
             .code = "v:find('Board', 'ItemBoardComponent'):Show({ items = { { key = 7, zone = 'Hand', index = 0 } } })",
             .bothPlacements = true,
             .inserts = Insert::Asks},
            {.name = "board FinishMoves", .code = "v:find('Board', 'ItemBoardComponent'):FinishMoves()", .bothPlacements = true, .preparation = Preparation::TakeItemAway, .inserts = Insert::MayAsk},
            {.name = "write of the board's prefab", .code = "v:find('Board', 'ItemBoardComponent').prefab = 'nodes/HookOther'", .bothPlacements = true, .inserts = Insert::Asks},
            {.name = "board disabled", .code = "v:find('Board', 'ItemBoardComponent'):SetEnabled(false)", .changesTree = false, .bothPlacements = true},
            {.name = "world LoadNow", .code = "v:find('World', 'WorldStreamingComponent'):LoadNow()", .bothPlacements = true, .preparation = Preparation::MoveFocus, .inserts = Insert::Asks},
            {.name = "world AddPiece", .code = "v:find('World', 'WorldStreamingComponent'):AddPiece('nodes/HookPiece', { x = 0, y = 0, z = 0 }, 2)", .bothPlacements = true},
            {.name = "world ClearPieces", .code = "v:find('World', 'WorldStreamingComponent'):ClearPieces()", .bothPlacements = true},
            {.name = "world disabled", .code = "v:find('World', 'WorldStreamingComponent'):SetEnabled(false)", .changesTree = false, .bothPlacements = true},
            {.name = "write of its own script", .code = "v:component('ScriptComponent').script = OTHER", .changesTree = false},
            {.name = "its own component disabled", .code = "v:component('ScriptComponent'):SetEnabled(false)", .changesTree = false},
        };

        CORE_ENUM(Placement, uint8_t, UnderBoard, UnderWorld)

        constexpr float kFarPiece = 100.0f;

        class ScriptHookActionTest : public ScriptNodeFilesTest {
        protected:
            ScriptHookActionTest() : ScriptNodeFilesTest("script_hook") {}

            void SetUp() override {
                ScriptNodeFilesTest::SetUp();
                // The pieces of the world are then read on this thread
                CoreManager::GetControlService().SetManualClock(true);
                CoreManager::GetSceneEditHistory().Clear();
                RegisterScriptControl(_service);
                for (const char* item : {"HookTile", "HookOther"}) {
                    WriteNodeFile(item, R"(<components><component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/></components>)");
                }
                WriteNodeFile("HookLeaf", {});
                WriteNodeFile("HookPiece", R"(<components><component type="TransformComponent"/></components>)");
                WriteScript("hook_other.luau", {});
            }

            void TearDown() override {
                _session.Reset();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetControlService().SetManualClock(false);
                ScriptNodeFilesTest::TearDown();
            }

            void Frames() {
                for (int i = 0; i < 2; ++i) {
                    FrameArena::Advance();
                    Frame();
                }
            }

            /// The scene of one cell: the actor and a sibling under the board or the world, a board with a moving and a leaving item, a world with one
            /// piece in and one far away
            void Arrange(const char* parent, const char* script) {
                const String actors = Format(R"({}<node name="Sibling"/>)", ScriptNode("Actor", script));
                const bool underBoard = StringView(parent) == "Board";
                Load(Format(
                    R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="nodes/HookTile"><moves><move from="Hand" to="Discard" duration="1000"/></moves></component></components><children>
<node name="Hand"><components><component type="TransformComponent"/><component type="RowZoneComponent"/></components></node>
<node name="Discard"><components><component type="TransformComponent" y="100"/><component type="RowZoneComponent"/></components></node>{}</children></node>
<node name="Focus" refId="Focus"><components><component type="TransformComponent"/></components></node>
<node name="World"><components><component type="WorldStreamingComponent" focus="Focus" loadDistance="10" unloadMargin="5"/></components><children>{}</children></node>)",
                    underBoard ? actors : String(), underBoard ? String() : actors));
                EngineEnvironment::UseSceneManager(_manager);
                WorldStreamingComponent& world = Require(Node("World").GetComponent<WorldStreamingComponent>());
                world.AddPiece("nodes/HookPiece"_intern, Vec3d{}, 2.0f);
                world.AddPiece("nodes/HookPiece"_intern, Vec3d{kFarPiece, 0.0, 0.0}, 2.0f);
                Frames();
                ItemBoardComponent& board = Require(Node("Board").GetComponent<ItemBoardComponent>());
                board.Show(MakeBoardView({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)}));
                Frames();
                board.Show(MakeBoardView({MakeBoardItem(1, "Discard"_intern, 0)}));
                ASSERT_TRUE(board.IsMoving());
                ASSERT_NE(FindNodeBelow(Root(), "HookPiece 0"), nullptr);
                Log().notes.clear();
            }

            void Prepare(Preparation preparation) {
                switch (preparation) {
                    case Preparation::None:
                        break;
                    case Preparation::TakeItemAway: {
                        SceneNode& item = Require(Require(Node("Board").GetComponent<ItemBoardComponent>()).FindItemNode(1));
                        Require(item.GetParent()).RemoveChild(&item);
                        break;
                    }
                    case Preparation::MoveFocus:
                        Require(Node("Focus").FindTransform()).SetPosition({kFarPiece, 0.0f, 0.0f});
                        break;
                }
            }

            String Dump() {
                const auto text = SerializeStateDump(CaptureStateDump("TestApp", *_manager));
                EXPECT_TRUE(text.has_value());
                return text.value_or(String{});
            }

            void LoadDump(const String& text) {
                const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(text.data()), text.size()}, "TestApp");
                ASSERT_TRUE(dump.has_value());
                const auto loaded = LoadStateDump(*dump, _session);
                ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
            }

            /// Makes the hook of @p hook run, the script file of the actor being @p body
            void Fire(const Hook& hook, const char* script, StringView body) {
                switch (hook.trigger) {
                    case HookTrigger::Removal: {
                        SceneNode& actor = Node("Actor");
                        Require(actor.GetParent()).RemoveChild(&actor);
                        break;
                    }
                    case HookTrigger::ScriptWrite: {
                        ScriptComponent& component = Script("Actor");
                        component._script = VirtualPath("hook_other.luau");
                        component.OnPropertyWritten("script");
                        break;
                    }
                    case HookTrigger::Reload:
                        WriteScript(script, Format("{}\n-- again", body));
                        CallControlText(_service, 1, "script_reload", "{}");
                        break;
                    case HookTrigger::Dump:
                        (void)Dump();
                        break;
                    case HookTrigger::DumpLoad:
                        LoadDump(Dump());
                        break;
                    case HookTrigger::Event:
                        InputEvents::ActionEvent::Emit("Go"_intern);
                        break;
                }
            }

            ControlService _service;
            PlaySession _session;
        };

    }  // namespace

    TEST_F(ScriptHookActionTest, EveryActionFromEveryHookIsRefusedOrLeavesASoundTree) {
        int cells = 0;
        for (const Hook& hook : kHooks) {
            for (const Action& action : kActions) {
                for (const Placement placement : {Placement::UnderBoard, Placement::UnderWorld}) {
                    if (placement == Placement::UnderWorld && !action.bothPlacements) {
                        continue;
                    }
                    const char* const parent = placement == Placement::UnderBoard ? "Board" : "World";
                    SCOPED_TRACE(Format("{}: {}, the actor under {}", hook.name, action.name, parent).c_str());
                    ++cells;
                    _session.Reset();
                    EngineEnvironment::UseSceneManager({});
                    _manager.Reset();
                    const bool isEvent = hook.trigger == HookTrigger::Event;
                    const String body = Format("local PARENT, OTHER = '{}', '{}'\n{}\nlocal function act(v)\n    if done then return end\n    done = true\n    log:Note(code(function() {} end))\nend\n"
                                               "function S:start() victim = self log = self:find('Log', 'ScriptProbeComponent') {} end\n{}",
                                               parent, VirtualPath("hook_other.luau"), kCode, action.code, isEvent ? "self:on('ActionEvent', act)" : "", hook.code);
                    WriteScript("hook.luau", body);
                    ASSERT_NO_FATAL_FAILURE(Arrange(parent, "hook.luau"));
                    Prepare(action.preparation);
                    String before;
                    AppendNodes(before, Root());
                    LogRecorder log;

                    Fire(hook, "hook.luau", body);
                    String atOnce;
                    AppendNodes(atOnce, Root());
                    Frames();

                    EXPECT_EQ(TakeNotes(), hook.sealed && action.edit ? "not_callable" : "ok");
                    ExpectSoundTree(Require(Root().TryGetScene()));
                    LogEvent::Flush();
                    // The one error a cell may have: the scene refuses the insert of a call made from a `stop` of a removal
                    const bool refused = hook.trigger == HookTrigger::Removal && action.inserts != Insert::None;
                    for (const String& error : log.Messages(LogLevel::Error, {})) {
                        if (!refused || StringView(error.data(), error.size()).find(kRefusal) == StringView::npos) {
                            ADD_FAILURE() << error.c_str();
                        }
                    }
                    if (refused && action.inserts == Insert::Asks) {
                        EXPECT_GT(log.Count(LogLevel::Error, {kRefusal}), 0u);
                    }
                    if (isEvent) {
                        String after;
                        AppendNodes(after, Root());
                        EXPECT_EQ(atOnce != before || after != before, action.changesTree);
                    }
                }
            }
        }
        EXPECT_GT(cells, 0);
    }

    TEST_F(ScriptHookActionTest, ABoardAskedForNodesWhileItsSubtreeLeavesInsertsNone) {
        WriteScript("leaving.luau", Format(R"({}
function S:start() log = self:find('Log', 'ScriptProbeComponent') end
function S:stop()
    local board = self:find('Board', 'ItemBoardComponent')
    log:Note(code(function()
        board:Show({{ items = {{ {{ key = 7, zone = 'Hand', index = 0 }} }} }})
        board.prefab = 'nodes/HookOther'
    end))
end)",
                                           kCode));
        for (const bool sceneDies : {false, true}) {
            SCOPED_TRACE(sceneDies ? "the scene dies" : "the node of the board is removed");
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            ASSERT_NO_FATAL_FAILURE(Arrange("Board", "leaving.luau"));
            const IntrusivePtr<SceneNode> board(&Node("Board"));
            const IntrusivePtr<ScriptProbeComponent> notes(&Log());
            const size_t nodes = CountSubtreeNodes(*board);
            LogRecorder log;

            if (sceneDies) {
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
            } else {
                Root().RemoveChild(board.Get());
            }

            EXPECT_EQ(TakeNotes(*notes), "ok");
            EXPECT_EQ(CountSubtreeNodes(*board), nodes);
            LogEvent::Flush();
            EXPECT_GT(log.Count(LogLevel::Error, {kRefusal}), 0u);
            EXPECT_EQ(log.Count(LogLevel::Error, {}), log.Count(LogLevel::Error, {kRefusal}));
        }
    }

    TEST_F(ScriptHookActionTest, AWorldAskedToLoadWhileItsSubtreeLeavesMakesNothing) {
        WriteScript("load.luau", Format(R"({}
function S:start() log = self:find('Log', 'ScriptProbeComponent') end
function S:stop()
    local world = self:find('World', 'WorldStreamingComponent')
    log:Note(code(function() world:LoadNow() end))
end)",
                                        kCode));
        for (const bool sceneDies : {false, true}) {
            SCOPED_TRACE(sceneDies ? "the scene dies" : "the node of the world is removed");
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            ASSERT_NO_FATAL_FAILURE(Arrange("World", "load.luau"));
            Prepare(Preparation::MoveFocus);
            const IntrusivePtr<SceneNode> node(&Node("World"));
            const IntrusivePtr<WorldStreamingComponent> world(&Require(node->GetComponent<WorldStreamingComponent>()));
            const IntrusivePtr<ScriptProbeComponent> notes(&Log());
            const size_t nodes = CountSubtreeNodes(*node);
            LogRecorder log;

            if (sceneDies) {
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
            } else {
                Root().RemoveChild(node.Get());
            }

            EXPECT_EQ(TakeNotes(*notes), "ok");
            EXPECT_EQ(CountSubtreeNodes(*node), nodes);
            EXPECT_EQ(world->GetLoadedCount(), 0);
            LogEvent::Flush();
            EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        }
    }

    TEST_F(ScriptHookActionTest, ARemovedItemWhoseStopShowsANewKeyGetsItAfterTheRemoval) {
        WriteScript("item.luau", Format(R"({}
function S:start() log = self:find('Log', 'ScriptProbeComponent') end
function S:stop()
    if done then return end
    done = true
    local board = self:find('Board', 'ItemBoardComponent')
    log:Note(code(function()
        board:Show({{ items = {{ {{ key = 1, zone = 'Hand', index = 0 }}, {{ key = 7, zone = 'Hand', index = 1 }} }} }})
    end))
end)",
                                        kCode));
        WriteNodeFile(
            "HookStopItem",
            Format(R"(<components><component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/><component type="ScriptComponent" script="{}"/></components>)",
                   VirtualPath("item.luau")));
        Load(R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="nodes/HookStopItem"/></components><children>
<node name="Hand"><components><component type="TransformComponent"/><component type="RowZoneComponent"/></components></node></children></node>)");
        EngineEnvironment::UseSceneManager(_manager);
        ItemBoardComponent& board = Require(Node("Board").GetComponent<ItemBoardComponent>());
        board.Show(MakeBoardView({MakeBoardItem(1, "Hand"_intern, 0)}));
        Frames();
        const IntrusivePtr<SceneNode> item(&Require(board.FindItemNode(1)));
        const size_t children = Node("Board").GetChildren().size();
        LogRecorder log;

        Node("Board").RemoveChild(item.Get());

        EXPECT_EQ(TakeNotes(), "ok");
        EXPECT_EQ(Node("Board").GetChildren().size(), children - 1);
        LogEvent::Flush();
        EXPECT_GT(log.Count(LogLevel::Error, {kRefusal}), 0u);

        Frames();

        EXPECT_NE(board.FindItemNode(7), nullptr);
        ExpectSoundTree(Require(Root().TryGetScene()));
    }

    TEST_F(ScriptHookActionTest, TheLookupOfStopEditsNoTreeEither) {
        WriteScript("lookup.luau", Format(R"({}
function S:start() log = self:find('Log', 'ScriptProbeComponent') victim = self end
setmetatable(S, {{ __index = function(_, key)
    if key == "stop" then
        log:Note(code(function() victim:spawn("nodes/HookLeaf", "Parent") end))
    end
end }}))",
                                          kCode));
        Load(Format(R"(<node name="Parent"><children>{}</children></node>)", ScriptNode("Actor", "lookup.luau")));
        Frames();

        Node("Parent").RemoveChild(&Node("Actor"));

        EXPECT_EQ(TakeNotes(), "not_callable");
        EXPECT_TRUE(Node("Parent").GetChildren().empty());
    }

    namespace {

        /// What the hooks of the probe do; `actor` holds it, `sibling` stands beside it and `elsewhere` takes moved nodes
        struct ProbeScene {
            Scene& scene;
            SceneNode& parent;
            SceneNode& actor;
            SceneNode& sibling;
            SceneNode& elsewhere;
            ControlService& service;
        };

        struct ProbeAction {
            const char* name;
            void (*run)(const ProbeScene& at);
        };

        /// The contract of OnDetached() allows no edit of the tree (IComponent.h): the removal that waits for a safe point, and the switch of scenes
        constexpr ProbeAction kDetachedActions[] = {
            {"deferred removal of the sibling", [](const ProbeScene& at) { at.scene.RemoveNodeLater(at.sibling); }},
            {"deferred removal of its own node", [](const ProbeScene& at) { at.scene.RemoveNodeLater(at.actor); }},
            {"deferred removal of the parent", [](const ProbeScene& at) { at.scene.RemoveNodeLater(at.parent); }},
            {"scene switch", [](const ProbeScene&) { CoreManager::GetSceneManager().SetActiveScene("Other"_intern); }},
        };

        constexpr ProbeAction kEnabledActions[] = {
            {"insert beside", [](const ProbeScene& at) { at.parent.AddChild("New"_intern); }},
            {"insert below", [](const ProbeScene& at) { at.actor.AddChild("New"_intern); }},
            {"removal of the sibling", [](const ProbeScene& at) { at.parent.RemoveChild(&at.sibling); }},
            {"removal of its own node", [](const ProbeScene& at) { at.parent.RemoveChild(&at.actor); }},
            {"move of the sibling", [](const ProbeScene& at) { EXPECT_TRUE(at.scene.MoveNode(at.sibling, &at.elsewhere)); }},
            {"move of its own node", [](const ProbeScene& at) { EXPECT_TRUE(at.scene.MoveNode(at.actor, &at.elsewhere)); }},
            {"scene switch", [](const ProbeScene&) { CoreManager::GetSceneManager().SetActiveScene("Other"_intern); }},
            {"script_reload", [](const ProbeScene& at) { CallControlText(at.service, 1, "script_reload", "{}"); }},
        };

        CORE_ENUM(ProbeTrigger, uint8_t, Removal, DeferredRemoval, Disable, Enable)

        struct ProbeRow {
            const char* name;
            ProbeTrigger trigger;
            Span<const ProbeAction> actions;
        };

        constexpr ProbeRow kProbeRows[] = {
            {"OnDetached at a removal", ProbeTrigger::Removal, kDetachedActions},
            {"OnDetached at a deferred removal", ProbeTrigger::DeferredRemoval, kDetachedActions},
            {"OnEnabledChanged off", ProbeTrigger::Disable, kEnabledActions},
            {"OnEnabledChanged on", ProbeTrigger::Enable, kEnabledActions},
        };

    }  // namespace

    TEST_F(ScriptHookActionTest, TheHooksOfAComponentLeaveASoundTreeAfterEveryActionTheyAllow) {
        int cells = 0;
        for (const ProbeRow& row : kProbeRows) {
            for (const ProbeAction& action : row.actions) {
                SCOPED_TRACE(Format("{}: {}", row.name, action.name).c_str());
                ++cells;
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                WriteScript("idle.luau", "function S:update() end");
                Load(Format(
                    R"(<node name="Parent"><children><node name="Actor"><components><component type="HookProbeComponent" enabled="{}"/></components></node><node name="Sibling"/></children></node>
<node name="Elsewhere"/>{})",
                    row.trigger == ProbeTrigger::Enable ? "false" : "true", ScriptNode("Scripted", "idle.luau")));
                EngineEnvironment::UseSceneManager(_manager);
                Frames();
                // A changed text, so that `script_reload` of a hook runs a chunk and swaps the instance
                WriteScript("idle.luau", "function S:update() end function S:stop() end");
                Scene& scene = Require(Root().TryGetScene());
                const IntrusivePtr<SceneNode> actor(&Node("Actor"));
                const IntrusivePtr<SceneNode> sibling(&Node("Sibling"));
                const IntrusivePtr<SceneNode> parent(&Node("Parent"));
                const ProbeScene at{scene, *parent, *actor, *sibling, Node("Elsewhere"), _service};
                HookProbeComponent& probe = Require(actor->GetComponent<HookProbeComponent>());
                int ran = 0;
                const auto act = [&ran, &action, &at] {
                    ++ran;
                    action.run(at);
                };
                switch (row.trigger) {
                    case ProbeTrigger::Removal:
                        probe.detached = act;
                        parent->RemoveChild(actor.Get());
                        break;
                    case ProbeTrigger::DeferredRemoval:
                        probe.detached = act;
                        scene.RemoveNodeLater(*actor);
                        break;
                    case ProbeTrigger::Disable:
                        probe.enabledChanged = act;
                        probe.SetEnabled(false);
                        break;
                    case ProbeTrigger::Enable:
                        probe.enabledChanged = act;
                        probe.SetEnabled(true);
                        break;
                }
                Frames();
                // A scene that is not active keeps what is on its way out
                CoreManager::GetSceneManager().SetActiveScene("Main"_intern);
                Frames();

                EXPECT_EQ(ran, 1);
                probe.detached = {};
                probe.enabledChanged = {};
                ExpectSoundTree(scene);
            }
        }
        EXPECT_GT(cells, 0);
    }

}  // namespace BECore::Tests
