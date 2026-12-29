// The control methods that edit the node tree of a scene: `scene_add_node`, `scene_remove_node`, `scene_move_node`, `scene_rename_node` and `scene_duplicate_node`.

#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SceneEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTreeNodes = R"(
<node name="A"><components><component type="TransformComponent" x="1"/></components><children>
  <node name="A1"/>
  <node name="A2" layer="3"/>
</children></node>
<node name="B"><children><node name="B1"><children><node name="Gem"/></children></node></children></node>
<node name="C"/>)";

        class StructureEvents : public SubscriptionHolder {
        public:
            StructureEvents() {
                Subscribe<SceneEvents::SceneStructureEditedEvent, &StructureEvents::OnEdited>(this);
            }

            Vector<const Scene*> scenes;

        private:
            void OnEdited(const SceneEvents::SceneStructureEditedEvent& event) {
                scenes.push_back(event.scene);
            }
        };

        class SceneControlStructureTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                const String xml = SceneConfigText(kTreeNodes);
                ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
                _manager = LoadTestScenes(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                _active = _scene;
                RegisterSceneControl(_service, [this] { return _active; }, {}, &_history);
                RegisterSceneStructureControl(_service, [this] { return _active; }, [this] { return _authoring; }, _history);
                _client = _service.OpenLocalClient("tool");
            }

            ControlReply Call(StringView method, StringView params = {}) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
                _service.Drain();
                return reply;
            }

            /// Every node as `scene_tree` lists it: ids, paths, layers and component types
            String Listing() {
                return RawOf(Call("scene_tree").Result(), "nodes");
            }

            String Tree() const {
                return TreeOf(_scene->GetRootNode());
            }

            SceneNode& Node(StringView path) {
                const auto found = FindSceneNodeByPath(_scene->GetRootNode(), path);
                return Require(found.has_value() ? *found : nullptr);
            }

            uint64_t Id(StringView path) {
                return Node(path).GetRuntimeId();
            }

            /// A node made at run time under the node at @p parent
            SceneNode& Spawn(StringView parent, PoolString name) {
                return Require(_scene->CreateNode(name, &Node(parent)));
            }

            /// `x,y` of the transform of the node at @p path
            String PlaceAt(StringView path) {
                const Vec3 place = Require(Node(path).GetComponent<TransformComponent>()).GetPosition();
                return Format("{},{}", place.x, place.y);
            }

            /// The names of the top-level nodes, in order, joined by `|`
            String RootNames() const {
                String names;
                for (const auto& child : _scene->GetRootNode().GetChildren()) {
                    names += names.empty() ? "" : "|";
                    names += child->GetName().CStr();
                }
                return names;
            }

            /// The answer `{id, node}` of a successful call
            static void ExpectNode(const ControlReply& reply, uint64_t id, StringView path) {
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                EXPECT_EQ(RawOf(reply.View(), "result"), Format(R"({{"id":{},"node":"{}"}})", id, path));
            }

            struct Refusal {
                StringView method;
                String params;
                StringView code;
            };

            /// Each call fails with its code and leaves no trace: no change, step, touch or event
            void ExpectRefused(const Vector<Refusal>& refusals) {
                const String before = Listing();
                const StructureEvents events;
                for (const Refusal& refusal : refusals) {
                    EXPECT_EQ(Call(refusal.method, refusal.params).ErrorCode(), refusal.code) << String(refusal.method).c_str() << " " << refusal.params.c_str();
                }
                EXPECT_EQ(Listing(), before);
                EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
                EXPECT_FALSE(_history.IsDirty());
                EXPECT_EQ(_service.Touches().Size(), 0u);
                EXPECT_TRUE(events.scenes.empty());
            }

            ControlService _service;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            Scene* _active = nullptr;  // what the provider gives
            bool _authoring = true;
            SceneEditHistory _history;
            IntrusivePtr<ControlClient> _client;
        };

    }  // namespace

    TEST_F(SceneControlStructureTest, AnAddedNodeIsAuthoredAndStandsAtTheIndexUnderItsParent) {
        const String name = FreshText("structureAdded");

        const ControlReply atRoot = Call("scene_add_node", Format(R"({{"name":"{}"}})", name));
        ExpectNode(atRoot, Id(name), name);
        EXPECT_FALSE(Node(name).IsGenerated());

        const ControlReply byPath = Call("scene_add_node", R"({"name":"C","parent":"A","index":1})");
        ExpectNode(byPath, Id("A/C"), "A/C");

        const ControlReply byId = Call("scene_add_node", Format(R"({{"name":"A1","parent":{},"index":99}})", Id("B")));
        ExpectNode(byId, Id("B/A1"), "B/A1");

        // A namesake in front takes the plain path, and the answer names the new node
        const ControlReply first = Call("scene_add_node", R"({"name":"A","parent":null,"index":0})");
        ExpectNode(first, Id("A"), "A");

        EXPECT_EQ(Tree(), Format("A A A1. C. A2. B B1. Gem.. A1. C {}", name));
    }

    TEST_F(SceneControlStructureTest, ARemovalTakesTheSubtreeAndAnswersWhereTheNodeWas) {
        const uint64_t byPath = Id("B/B1");
        const uint64_t byId = Id("C");

        ExpectNode(Call("scene_remove_node", R"({"node":"B/B1"})"), byPath, "B/B1");
        ExpectNode(Call("scene_remove_node", Format(R"({{"node":{}}})", byId)), byId, "C");

        EXPECT_EQ(Tree(), "A A1. A2. B");
    }

    TEST_F(SceneControlStructureTest, AMoveCountsTheIndexAfterTheNodeLeftItsPlace) {
        ExpectNode(Call("scene_move_node", R"({"node":"A/A1","parent":"A","index":1})"), Id("A/A1"), "A/A1");
        EXPECT_EQ(Tree(), "A A2. A1. B B1. Gem.. C");

        const uint64_t b1 = Id("B/B1");
        ExpectNode(Call("scene_move_node", Format(R"({{"node":{},"parent":null,"index":0}})", b1)), b1, "B1");
        EXPECT_EQ(Tree(), "B1 Gem. A A2. A1. B C");

        const uint64_t c = Id("C");
        ExpectNode(Call("scene_move_node", Format(R"({{"node":"C","parent":{}}})", Id("A"))), c, "A/C");
        EXPECT_EQ(Tree(), "B1 Gem. A A2. A1. C. B");
    }

    TEST_F(SceneControlStructureTest, ARenameKeepsTheNodeAndAnswersItsNewPath) {
        const uint64_t a2 = Id("A/A2");
        const uint64_t c = Id("C");

        ExpectNode(Call("scene_rename_node", R"({"node":"A/A2","name":"A1"})"), a2, "A/A1[1]");
        ExpectNode(Call("scene_rename_node", Format(R"({{"node":{},"name":"B"}})", c)), c, "B[1]");

        EXPECT_EQ(Tree(), "A A1. A1. B B1. Gem.. B");
    }

    TEST_F(SceneControlStructureTest, ANameIsBoundedAndHasNoControlCharacterButAnyOtherText) {
        const String longest(SceneNode::kMaxNameBytes, 'n');
        for (const StringView name : {StringView(longest), StringView(" spaced "), StringView("\xD1\x83\xD0\xB7\xD0\xB5\xD0\xBB"), StringView("a/b[1]")}) {
            EXPECT_TRUE(Call("scene_rename_node", Format(R"({{"node":"C","name":"{}"}})", name)).IsOk()) << String(name).c_str();
            EXPECT_EQ(_scene->GetRootNode().GetChildren().back()->GetName().ToStringView(), name);
            ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        }
    }

    TEST_F(SceneControlStructureTest, ARefusedCallChangesNothingAndInternsNothing) {
        const String fresh = FreshText("structureRefused");
        const String tooLong = fresh + String(SceneNode::kMaxNameBytes, 'n');
        const String control = fresh + '\x01';
        const String deleted = fresh + '\x7F';
        const auto named = [&fresh](StringView rest) { return Format(R"({{"name":"{}",{}}})", fresh, rest); };

        Vector<Refusal> refusals;
        for (const String& name : {String(R"("")"), String(R"("   ")"), Format(R"("{}\u0001")", fresh), Format(R"("{}\u007f")", fresh), Format(R"("{}\u0085")", fresh), Format(R"("{}\n")", fresh),
                                   Format("\"{}\"", tooLong), String("7")}) {
            refusals.push_back({"scene_add_node", Format(R"({{"name":{}}})", name), "invalid_params"});
            refusals.push_back({"scene_rename_node", Format(R"({{"node":"C","name":{}}})", name), "invalid_params"});
        }
        refusals.push_back({"scene_add_node", "{}", "invalid_params"});
        refusals.push_back({"scene_rename_node", R"({"node":"C"})", "invalid_params"});
        for (const StringView index : {"-1", "1.5", R"("0")", "null"}) {
            refusals.push_back({"scene_add_node", named(Format(R"("index":{})", index)), "invalid_params"});
            refusals.push_back({"scene_move_node", Format(R"({{"node":"C","parent":"A","index":{}}})", index), "invalid_params"});
        }
        refusals.push_back({"scene_add_node", named(R"("parent":true)"), "invalid_params"});
        refusals.push_back({"scene_add_node", named(R"("parent":"B\\")"), "invalid_params"});
        refusals.push_back({"scene_add_node", named(R"("parent":"Nowhere")"), "node_not_found"});
        refusals.push_back({"scene_move_node", R"({"node":"C"})", "invalid_params"});
        refusals.push_back({"scene_move_node", R"({"node":"C","parent":"Nowhere"})", "node_not_found"});
        refusals.push_back({"scene_move_node", R"({"node":"Nowhere","parent":null})", "node_not_found"});
        refusals.push_back({"scene_move_node", R"({"node":"B","parent":"B"})", "invalid_params"});
        refusals.push_back({"scene_move_node", R"({"node":"B","parent":"B/B1/Gem"})", "invalid_params"});
        refusals.push_back({"scene_remove_node", "{}", "invalid_params"});
        refusals.push_back({"scene_remove_node", R"({"node":null})", "invalid_params"});
        refusals.push_back({"scene_remove_node", R"({"node":"Nowhere"})", "node_not_found"});
        refusals.push_back({"scene_remove_node", Format(R"({{"node":{}}})", _scene->GetRootNode().GetRuntimeId()), "node_not_found"});
        refusals.push_back({"scene_rename_node", Format(R"({{"node":"Nowhere","name":"{}"}})", fresh), "node_not_found"});

        ExpectRefused(refusals);

        _active = nullptr;
        for (const Refusal& refusal :
             {Refusal{"scene_add_node", Format(R"({{"name":"{}"}})", fresh), "no_scene"}, Refusal{"scene_remove_node", R"({"node":"C"})", "no_scene"},
              Refusal{"scene_move_node", R"({"node":"C","parent":null})", "no_scene"}, Refusal{"scene_rename_node", Format(R"({{"node":"C","name":"{}"}})", fresh), "no_scene"}}) {
            EXPECT_EQ(Call(refusal.method, refusal.params).ErrorCode(), refusal.code) << String(refusal.method).c_str();
        }
        for (const String& text : {fresh, tooLong, control, deleted}) {
            EXPECT_FALSE(PoolString::Find(StringView(text)).has_value()) << text.c_str();
        }
    }

    TEST_F(SceneControlStructureTest, ANodeMadeAtRunTimeAndWhatIsBelowItAreNotEdited) {
        Spawn("C", "Spawned"_intern);
        // Not generated itself, but a save leaves it out with its parent
        Spawn("C/Spawned", "Below"_intern).SetGenerated(false);
        const String fresh = FreshText("structureGenerated");

        Vector<Refusal> refusals;
        for (const StringView node : {"C/Spawned", "C/Spawned/Below"}) {
            refusals.push_back({"scene_add_node", Format(R"({{"name":"{}","parent":"{}"}})", fresh, node), "generated_node"});
            refusals.push_back({"scene_remove_node", Format(R"({{"node":"{}"}})", node), "generated_node"});
            refusals.push_back({"scene_move_node", Format(R"({{"node":"{}","parent":null}})", node), "generated_node"});
            refusals.push_back({"scene_move_node", Format(R"({{"node":"A","parent":"{}"}})", node), "generated_node"});
            refusals.push_back({"scene_rename_node", Format(R"({{"node":"{}","name":"{}"}})", node, fresh), "generated_node"});
        }

        ExpectRefused(refusals);
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());
    }

    TEST_F(SceneControlStructureTest, NoEditMakesATreeDeeperThanAPathNames) {
        // A chain below C whose last node is two levels short of the most a path names
        SceneNode* deepest = &Node("C");
        String path = "C";
        for (size_t depth = 2; depth <= SceneNodePathLimits::kMaxSegments - 2; ++depth) {
            deepest = &Require(_scene->CreateNode("d"_intern, deepest));
            deepest->SetGenerated(false);
            path += "/d";
        }
        const uint64_t id = deepest->GetRuntimeId();

        // B is three levels high
        EXPECT_EQ(Call("scene_move_node", Format(R"({{"node":"B","parent":{}}})", id)).ErrorCode(), "invalid_params");
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        ASSERT_TRUE(Call("scene_move_node", Format(R"({{"node":"B/B1","parent":{}}})", id)).IsOk());
        const String full = path + "/B1/Gem";

        EXPECT_EQ(Call("scene_add_node", Format(R"({{"name":"C","parent":"{}"}})", full)).ErrorCode(), "invalid_params");
        EXPECT_TRUE(Call("scene_add_node", Format(R"({{"name":"C","parent":"{}/B1"}})", path)).IsOk());
    }

    TEST_F(SceneControlStructureTest, OutsideTheAuthoringModeANodeTakesOnlyANameThePoolHolds) {
        _authoring = false;
        const String fresh = FreshText("structureGame");

        ExpectRefused({{"scene_add_node", Format(R"({{"name":"{}"}})", fresh), "interning"}, {"scene_rename_node", Format(R"({{"node":"C","name":"{}"}})", fresh), "interning"}});
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());

        EXPECT_TRUE(Call("scene_add_node", R"({"name":"Gem"})").IsOk());
        EXPECT_TRUE(Call("scene_rename_node", R"({"node":"C","name":"B1"})").IsOk());
        EXPECT_EQ(Tree(), "A A1. A2. B B1. Gem.. B1 Gem");
    }

    TEST_F(SceneControlStructureTest, EachEditIsAStepThatUndoAndRedoRestoreWithTheSameIds) {
        const String loaded = Listing();

        ASSERT_TRUE(Call("scene_add_node", R"({"name":"Gem","parent":"A","index":0})").IsOk());
        ASSERT_TRUE(Call("scene_rename_node", R"({"node":"A/A2","name":"C"})").IsOk());
        ASSERT_TRUE(Call("scene_move_node", R"({"node":"B/B1","parent":"A","index":1})").IsOk());
        ASSERT_TRUE(Call("scene_remove_node", R"({"node":"A/B1"})").IsOk());
        const String edited = Listing();
        ASSERT_NE(edited, loaded);
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 4u);

        // Twice: the second round runs on what the first one made anew
        for (int round = 0; round < 2; ++round) {
            EXPECT_TRUE(_history.IsDirty());
            while (_history.GetSteps().CanUndo()) {
                ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
            }
            EXPECT_EQ(Listing(), loaded);
            EXPECT_FALSE(_history.IsDirty());
            while (_history.GetSteps().CanRedo()) {
                ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
            }
            EXPECT_EQ(Listing(), edited);
        }
    }

    TEST_F(SceneControlStructureTest, AChangeIsAnnouncedAndReportedAsATouchOfItsNode) {
        const StructureEvents events;
        const uint64_t removed = Id("B");

        const ControlReply added = Call("scene_add_node", R"({"name":"Gem"})");
        ASSERT_TRUE(Call("scene_move_node", R"({"node":"C","parent":"A"})").IsOk());
        ASSERT_TRUE(Call("scene_rename_node", R"({"node":"A/C","name":"Gem"})").IsOk());
        ASSERT_TRUE(Call("scene_remove_node", R"({"node":"B"})").IsOk());

        EXPECT_EQ(events.scenes, (Vector<const Scene*>{_scene, _scene, _scene, _scene}));
        ASSERT_EQ(_service.Touches().Size(), 4u);
        EXPECT_EQ(_service.Touches().At(0).nodeId, MemberOf(added.Result(), "id").AsUint64().value_or(0));
        EXPECT_EQ(_service.Touches().At(1).nodeId, Id("A/Gem"));
        EXPECT_EQ(_service.Touches().At(2).nodeId, Id("A/Gem"));
        EXPECT_EQ(_service.Touches().At(3).nodeId, removed);
        EXPECT_EQ(_service.Touches().At(3).client.Get(), _client.Get());
    }

    TEST_F(SceneControlStructureTest, ACallThatChangesNothingSucceedsWithNoStepAndNoEvent) {
        const StructureEvents events;
        const String loaded = Listing();

        ExpectNode(Call("scene_rename_node", R"({"node":"A/A1","name":"A1"})"), Id("A/A1"), "A/A1");
        ExpectNode(Call("scene_move_node", R"({"node":"A/A1","parent":"A","index":0})"), Id("A/A1"), "A/A1");
        // The last child, moved to the end
        ExpectNode(Call("scene_move_node", R"({"node":"C","parent":null})"), Id("C"), "C");

        EXPECT_EQ(Listing(), loaded);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(_history.IsDirty());
        EXPECT_TRUE(events.scenes.empty());
        EXPECT_EQ(_service.Touches().Size(), 3u);
    }

    TEST_F(SceneControlStructureTest, AnAddedAndARenamedNodeAreInTheSavedScene) {
        const String added = FreshText("structureSaved");
        const String renamed = FreshText("structureRenamed");
        ASSERT_TRUE(Call("scene_add_node", Format(R"({{"name":"{}","parent":"B"}})", added)).IsOk());
        ASSERT_TRUE(Call("scene_rename_node", Format(R"({{"node":"C","name":"{}"}})", renamed)).IsOk());
        pugi::xml_document document;
        ASSERT_TRUE(document.load_string(SceneConfigText(kTreeNodes).c_str()));

        ASSERT_TRUE(WriteSceneToConfig(document.document_element(), *_scene));

        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(XmlText(document.document_element()).c_str()));
        const IntrusivePtr<SceneManager> saved = LoadTestScenes(deserializer);
        saved->Initialize();
        Scene& scene = Require(saved->GetSceneByName("Main"_intern));
        EXPECT_EQ(TreeOf(scene.GetRootNode()), Format("A A1. A2. B B1. Gem.. {}. {}", added, renamed));
    }

    TEST_F(SceneControlStructureTest, ACopyStandsAfterTheOriginalWithAFreeNameItsOwnIdsAndTheComponentsAndChildrenOfTheOriginal) {
        const uint64_t original = Id("A");
        const uint64_t originalChild = Id("A/A1");

        const ControlReply first = Call("scene_duplicate_node", R"({"node":"A"})");
        const ControlReply second = Call("scene_duplicate_node", R"({"node":"A"})");

        EXPECT_EQ(RootNames(), "A|A (copy 2)|A (copy)|B|C");
        ExpectNode(first, Id("A (copy)"), "A (copy)");
        ExpectNode(second, Id("A (copy 2)"), "A (copy 2)");
        EXPECT_NE(Id("A (copy)"), original);
        EXPECT_NE(Id("A (copy)/A1"), originalChild);
        EXPECT_EQ(Node("A (copy)").GetChildren().size(), 2u);
        EXPECT_EQ(Node("A (copy)/A2").GetLayer(), 3);
        const ControlReply x = Call("scene_get", R"j({"node":"A (copy)","component":"TransformComponent","path":"x"})j");
        ASSERT_TRUE(x.IsOk()) << x.ErrorMessage().c_str();
        EXPECT_EQ(RawOf(x.Result(), "value"), "1.0");
    }

    TEST_F(SceneControlStructureTest, ADuplicateIsOneStepThatUndoRemovesAndRedoBringsBackWithTheSameIds) {
        ASSERT_TRUE(Call("scene_duplicate_node", R"({"node":"B"})").IsOk());
        const uint64_t copy = Id("B (copy)");
        const uint64_t gem = Id("B (copy)/B1/Gem");
        const String duplicated = Listing();

        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Duplicate B");
        EXPECT_TRUE(_history.IsDirty());
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(RootNames(), "A|B|C");
        EXPECT_FALSE(_history.IsDirty());
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Listing(), duplicated);
        EXPECT_EQ(Id("B (copy)"), copy);
        EXPECT_EQ(Id("B (copy)/B1/Gem"), gem);
    }

    TEST_F(SceneControlStructureTest, ANameMakesDuplicateAndRenameOneStepThatOneUndoTakesBack) {
        const String fresh = FreshText("structureDuplicate");

        const ControlReply reply = Call("scene_duplicate_node", Format(R"({{"node":"C","name":"{}"}})", fresh));

        ExpectNode(reply, Id(fresh), fresh);
        EXPECT_EQ(RootNames(), Format("A|B|C|{}", fresh));
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetLabel(0), "Duplicate C");
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(RootNames(), "A|B|C");
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(RootNames(), Format("A|B|C|{}", fresh));
    }

    TEST_F(SceneControlStructureTest, ADuplicateIsAnnouncedOnceAndReportedAsATouchOfTheCopy) {
        const StructureEvents events;

        const ControlReply reply = Call("scene_duplicate_node", R"({"node":"C","name":"Gem"})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(events.scenes, (Vector<const Scene*>{_scene}));
        ASSERT_EQ(_service.Touches().Size(), 1u);
        EXPECT_EQ(_service.Touches().At(0).nodeId, Id("Gem"));
    }

    TEST_F(SceneControlStructureTest, ADuplicateThatIsRefusedChangesNothingAndLeavesNoStepTouchOrEvent) {
        Spawn("C", "Spawned"_intern);
        Spawn("C/Spawned", "Below"_intern).SetGenerated(false);
        const String fresh = FreshText("structureDuplicateRefused");

        Vector<Refusal> refusals = {
            {"scene_duplicate_node", "{}", "invalid_params"},
            {"scene_duplicate_node", R"({"node":null})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"Nowhere"})", "node_not_found"},
            {"scene_duplicate_node", Format(R"({{"node":{}}})", _scene->GetRootNode().GetRuntimeId()), "node_not_found"},
            {"scene_duplicate_node", R"({"node":"C/Spawned"})", "generated_node"},
            {"scene_duplicate_node", R"({"node":"C/Spawned/Below"})", "generated_node"},
            {"scene_duplicate_node", Format(R"({{"node":"C/Spawned","name":"{}"}})", fresh), "generated_node"},
            {"scene_duplicate_node", R"({"node":"C","name":""})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"C","name":7})", "invalid_params"},
            {"scene_duplicate_node", Format(R"({{"node":"C","name":"{}\u0001"}})", fresh), "invalid_params"},
        };
        ExpectRefused(refusals);
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());

        _active = nullptr;
        EXPECT_EQ(Call("scene_duplicate_node", R"({"node":"C"})").ErrorCode(), "no_scene");
    }

    TEST_F(SceneControlStructureTest, OutsideTheAuthoringModeTheNameOfACopyIsOneThePoolHolds) {
        _authoring = false;
        const String fresh = FreshText("structureDuplicateGame");

        ExpectRefused({{"scene_duplicate_node", Format(R"({{"node":"C","name":"{}"}})", fresh), "interning"}});
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());

        EXPECT_TRUE(Call("scene_duplicate_node", R"({"node":"C","name":"Gem"})").IsOk());
        EXPECT_EQ(RootNames(), "A|B|C|Gem");
    }

    TEST_F(SceneControlStructureTest, ANodeIsAddedWithItsLayerAndComponentsAsOneStep) {
        const String fresh = FreshText("structureWhole");

        const ControlReply reply =
            Call("scene_add_node", Format(R"({{"name":"{}","parent":"C","layer":4,"components":[{{"type":"TransformComponent","x":7,"y":8}},{{"type":"QuadRendererComponent"}}]}})", fresh));

        const String path = Format("C/{}", fresh);
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        ExpectNode(reply, Id(path), path);
        EXPECT_EQ(Node(path).GetLayer(), 4);
        EXPECT_EQ(PlaceAt(path), "7,8");
        EXPECT_EQ(Node(path).GetComponents().size(), 2u);
        EXPECT_FALSE(Node(path).IsGenerated());
        const String added = Listing();
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(_scene->GetRootNode().GetChildren().back()->GetChildren().size(), 0u);
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Listing(), added);
        EXPECT_EQ(PlaceAt(path), "7,8");
    }

    TEST_F(SceneControlStructureTest, ANodeWithABadLayerOrComponentIsNotAddedAndInternsNothing) {
        const String fresh = FreshText("structureWholeRefused");
        const auto add = [&fresh](StringView members) { return Format(R"({{"name":"{}",{}}})", fresh, members); };

        ExpectRefused({
            {"scene_add_node", add(R"("layer":1.5)"), "invalid_params"},
            {"scene_add_node", add(R"("layer":3000000000)"), "invalid_params"},
            {"scene_add_node", add(R"("components":{})"), "bad_snapshot"},
            {"scene_add_node", add(R"("components":[{"x":1}])"), "bad_snapshot"},
            {"scene_add_node", add(R"("components":[{"type":"NoSuchComponent"}])"), "unknown_type"},
            {"scene_add_node", add(R"("components":[{"type":"TransformComponent"},{"type":"TransformComponent"}])"), "component_exists"},
            {"scene_add_node", add(R"("components":[{"type":"TransformComponent","x":"left"}])"), "bad_snapshot"},
        });
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());

        const ControlReply both = Call("scene_add_node", add(R"("components":[{"type":"TransformComponent","x":"left"},{"type":"RectComponent","width":"wide"}])"));
        EXPECT_NE(both.ErrorMessage().find("components[0]"), String::npos) << both.ErrorMessage().c_str();
        EXPECT_NE(both.ErrorMessage().find("components[1]"), String::npos) << both.ErrorMessage().c_str();
    }

    TEST_F(SceneControlStructureTest, CopiesInARowStandStepByStepAfterTheOriginalAsOneStep) {
        const ControlReply reply = Call("scene_duplicate_node", R"({"node":"A","count":3,"step":{"x":10,"y":2}})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(RootNames(), "A|A (copy)|A (copy 2)|A (copy 3)|B|C");
        EXPECT_EQ(PlaceAt("A"), "1,0");
        EXPECT_EQ(PlaceAt("A (copy)"), "11,2");
        EXPECT_EQ(PlaceAt("A (copy 3)"), "31,6");
        const JsonView result = reply.Result();
        EXPECT_EQ(MemberOf(result, "id").AsUint64(), Id("A (copy)"));
        EXPECT_EQ(RawOf(result, "copies"),
                  Format(R"j([{{"id":{},"node":"A (copy)"}},{{"id":{},"node":"A (copy 2)"}},{{"id":{},"node":"A (copy 3)"}}])j", Id("A (copy)"), Id("A (copy 2)"), Id("A (copy 3)")));
        EXPECT_EQ(_service.Touches().Size(), 3u);
        ASSERT_EQ(_history.GetSteps().GetStepCount(), 1u);
        ASSERT_EQ(_history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(RootNames(), "A|B|C");
        ASSERT_EQ(_history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(PlaceAt("A (copy 2)"), "21,4");
    }

    TEST_F(SceneControlStructureTest, CopiesFillAGridRowByRowWithTheOriginalInItsFirstCell) {
        const String fresh = FreshText("structureGrid");

        const ControlReply reply = Call("scene_duplicate_node", Format(R"({{"node":"A","name":"{}","count":3,"step":{{"x":10,"y":0}},"columns":2,"rowStep":{{"x":0,"y":5}}}})", fresh));

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(RootNames(), Format("A|{0}|{0}|{0}|B|C", fresh));
        EXPECT_EQ(PlaceAt(fresh), "11,0");
        EXPECT_EQ(PlaceAt(Format("{}[1]", fresh)), "1,5");
        EXPECT_EQ(PlaceAt(Format("{}[2]", fresh)), "11,5");
    }

    TEST_F(SceneControlStructureTest, CopiesThatCannotBePlacedAsAskedAreNotMade) {
        ExpectRefused({
            {"scene_duplicate_node", R"({"node":"C","count":2,"step":{"x":1,"y":1}})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"A","count":0})", "invalid_params"},
            {"scene_duplicate_node", Format(R"({{"node":"A","count":{}}})", SceneControlLimits::kMaxCopies + 1), "invalid_params"},
            {"scene_duplicate_node", R"({"node":"A","step":{"x":1}})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"A","step":{"x":1,"y":1,"w":1}})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"A","step":{"x":1,"y":1},"columns":2})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"A","step":{"x":1,"y":1},"rowStep":{"x":1,"y":1}})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"A","columns":2,"rowStep":{"x":1,"y":1}})", "invalid_params"},
        });
    }

    TEST_F(SceneControlStructureTest, CopiesThatAFloatPositionCannotHoldAreNotMade) {
        ExpectRefused({
            {"scene_duplicate_node", R"({"node":"A","step":{"x":1e39,"y":0}})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"A","step":{"x":0,"y":0,"z":-1e39}})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"A","count":10,"step":{"x":1e38,"y":0}})", "invalid_params"},
            {"scene_duplicate_node", R"({"node":"A","count":10,"step":{"x":1,"y":0},"columns":1,"rowStep":{"x":0,"y":1e38}})", "invalid_params"},
        });
    }

}  // namespace BECore::Tests
