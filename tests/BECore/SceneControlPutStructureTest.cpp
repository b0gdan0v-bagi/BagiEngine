// The control method `scene_put` for the tree of a scene: the nodes and components a put adds, removes, moves and reorders.

#include <BECore/Control/ControlTouches.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/SceneControlPutFixture.h>
#include <BECore/SceneControlPutTest.h>
#include <Common/FreshText.h>
#include <Common/JsonDoc.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Box"><components>
    <component type="TransformComponent" x="10" y="20" width="30" height="40" />
    <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="4" /></component>
    <component type="PutProbeComponent" level="50" />
  </components></node>
  <node name="Pair"><components>
    <component type="QuadRendererComponent"><color r="1" g="1" b="1" a="1" /></component>
    <component type="QuadRendererComponent"><color r="2" g="2" b="2" a="2" /></component>
  </components></node>
  <node name="Group"><children>
    <node name="Cell" layer="1"><children><node name="Deep" /></children></node>
    <node name="Other" />
  </children></node>
</nodes></scene></scenes></SceneManager>
)";

        constexpr StringView kClip = R"({"enabled":true,"type":"ClipRectComponent"})";

        /// A list of a snapshot with these entries
        template <typename... TEntries>
        String ListOf(const TEntries&... entries) {
            String list = "[";
            const auto append = [&list](StringView entry) {
                if (list.size() > 1) {
                    list.append(",");
                }
                list.append(entry.data(), entry.size());
            };
            (append(StringView(entries)), ...);
            list.append("]");
            return list;
        }

        /// The entry of a new node, in the shape a snapshot writes one but without its id
        String NewNode(StringView name, StringView children = "[]", StringView components = "[]") {
            return Format(R"({{"children":{},"components":{},"layer":0,"name":"{}"}})", children, components, name);
        }

        class SceneControlPutStructureTest : public ScenePutFixture {
        protected:
            void SetUp() override {
                LoadScene(kSceneConfig);
            }

            /// The entry of the root with these children
            template <typename... TEntries>
            static String RootOf(const TEntries&... entries) {
                return Format(R"({{"children":{}}})", ListOf(entries...));
            }

            /// The component entries of the node at @p path, as the snapshot writes them
            Vector<String> ComponentsOf(StringView path) {
                const String snapshot = Snapshot(path);
                const JsonDoc doc{snapshot};
                Vector<String> entries;
                for (const JsonView entry : MemberOf(doc.Root(), "components").Items()) {
                    entries.emplace_back(entry.Raw());
                }
                return entries;
            }

            /// The names of the children of @p node, joined by spaces
            static String ChildrenOf(const SceneNode& node) {
                String names;
                for (const auto& child : node.GetChildren()) {
                    if (!names.empty()) {
                        names.append(" ");
                    }
                    names.append(child->GetName().ToStringView().data(), child->GetName().ToStringView().size());
                }
                return names;
            }

            static String ComponentTypes(const SceneNode& node) {
                String types;
                for (const auto& component : node.GetComponents()) {
                    if (!types.empty()) {
                        types.append(" ");
                    }
                    types.append(component->GetTypeMeta().typeName.data(), component->GetTypeMeta().typeName.size());
                }
                return types;
            }

            /// A put that changes the tree: one step and one event, whose undo gives the scene back and whose redo gives the result back, ids included.
            /// The answer
            ControlReply PutStructure(StringView path, StringView snapshot) {
                const String before = Snapshot();
                const size_t steps = _history.GetSteps().GetStepCount();
                const PutEvents events;

                ControlReply reply = Put(path, snapshot);

                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str() << "\n" << String(snapshot).c_str();
                EXPECT_EQ(BoolOf(reply.Result(), "changed"), true);
                EXPECT_EQ(_history.GetSteps().GetStepCount(), steps + 1);
                EXPECT_EQ(events.structure, 1u);
                EXPECT_EQ(events.node, 0u);
                const String after = Snapshot();
                EXPECT_EQ(_history.Undo(*_scene), EditResult::Applied);
                EXPECT_EQ(Snapshot(), before);
                EXPECT_EQ(_history.Redo(*_scene), EditResult::Applied);
                EXPECT_EQ(Snapshot(), after);
                return reply;
            }

            bool IsTouched(uint64_t node, StringView component = {}) const {
                const ControlTouches& touches = _service.Touches();
                for (size_t i = 0; i < touches.Size(); ++i) {
                    if (touches.At(i).nodeId == node && StringView(touches.At(i).component) == component) {
                        return true;
                    }
                }
                return false;
            }
        };

    }  // namespace

    TEST_F(SceneControlPutStructureTest, NewNodesTakeTheirPlacesAndTheAnswerNamesThemParentsFirst) {
        SceneNode& group = Node("Group");
        SceneNode& spawned = Require(_scene->CreateNode("Spawned"_intern, &group));
        ASSERT_TRUE(_scene->MoveNode(spawned, &group, 0));
        const String fresh = FreshText("putAdded");
        const Vector<String> box = ComponentsOf("Box");
        const String inner = NewNode(fresh, "[]", ListOf(box[0], With(box[2], R"("label":"probe")", R"("label":"copy")"), kClip));
        const String wrap = NewNode("Wrap", ListOf(inner));
        const String edited = Format(R"({{"children":{}}})", ListOf(Snapshot("Group/Cell"), wrap, Snapshot("Group/Other")));

        const ControlReply reply = PutStructure("Group", edited);

        EXPECT_EQ(ChildrenOf(group), "Spawned Cell Wrap Other");
        SceneNode& made = Node(StringView(fresh));
        EXPECT_EQ(made.GetParent(), &Node("Wrap"));
        EXPECT_FALSE(made.IsGenerated());
        EXPECT_EQ(RawOf(reply.Result(), "added"), Format("[{},{}]", Node("Wrap").GetRuntimeId(), made.GetRuntimeId()));
        EXPECT_EQ(ComponentTypes(made), "TransformComponent PutProbeComponent ClipRectComponent");
        const PutProbeComponent& probe = Require(made.GetComponent<PutProbeComponent>());
        EXPECT_EQ(probe.label, "copy");
        EXPECT_EQ(&probe.GetNode(), &made);
        EXPECT_TRUE(IsTouched(Node("Wrap").GetRuntimeId()));
        EXPECT_TRUE(IsTouched(made.GetRuntimeId()));
        const String after = Snapshot("Group");
        EXPECT_EQ(BoolOf(Put("Group", after).Result(), "changed"), false);
        // The whole of the put list, without the braces of the entry that gave it
        const String put = WithoutIds(edited);
        EXPECT_NE(WithoutIds(after).find(put.substr(1, put.size() - 2)), String::npos) << WithoutIds(after).c_str();
    }

    TEST_F(SceneControlPutStructureTest, ANodeNoEntryNamesIsRemovedWithItsSubtree) {
        const uint64_t group = Node("Group").GetRuntimeId();

        const ControlReply reply = PutStructure("", RootOf(Snapshot("Box"), Snapshot("Pair")));

        EXPECT_EQ(RawOf(reply.Result(), "added"), "[]");
        EXPECT_EQ(ChildrenOf(_scene->GetRootNode()), "Box Pair");
        EXPECT_TRUE(IsTouched(group));
    }

    TEST_F(SceneControlPutStructureTest, NodesMoveByTheirIdsAParentBelowItsChildIncluded) {
        const SceneNode* const cell = &Node("Cell");
        const SceneNode* const group = &Node("Group");
        const SceneNode* const other = &Node("Other");
        const String swapped = With(Snapshot("Group"), ListOf(Snapshot("Group/Cell"), Snapshot("Group/Other")), ListOf(Snapshot("Group/Other")));
        const String top = With(Snapshot("Group/Cell"), ListOf(Snapshot("Group/Cell/Deep")), ListOf(Snapshot("Group/Cell/Deep"), swapped));
        const String edited = RootOf(top, Snapshot("Pair"), Snapshot("Box"));

        PutStructure("", edited);

        EXPECT_EQ(Snapshot(), edited);
        EXPECT_EQ(&Node("Cell"), cell);
        EXPECT_EQ(&Node("Group"), group);
        EXPECT_EQ(&Node("Other"), other);
        EXPECT_EQ(cell->GetParent(), &_scene->GetRootNode());
        EXPECT_EQ(group->GetParent(), cell);
        EXPECT_EQ(other->GetParent(), group);
    }

    TEST_F(SceneControlPutStructureTest, ANodeLeavesASubtreeThatGoesAndANewNodeTakesIt) {
        const SceneNode* const deep = &Node("Deep");
        const String edited = RootOf(Snapshot("Box"), Snapshot("Pair"), NewNode("Wrap", ListOf(Snapshot("Group/Cell/Deep"))));

        PutStructure("", edited);

        EXPECT_EQ(ChildrenOf(_scene->GetRootNode()), "Box Pair Wrap");
        EXPECT_EQ(&Node("Deep"), deep);
        EXPECT_EQ(deep->GetParent(), &Node("Wrap"));
        EXPECT_EQ(WithoutIds(Snapshot()), WithoutIds(edited));
    }

    TEST_F(SceneControlPutStructureTest, ComponentsAreAddedAndRemovedAtTheirPlaces) {
        SceneNode& box = Node("Box");
        const IComponent* const probe = box.GetComponent<PutProbeComponent>().Get();
        const Vector<String> entries = ComponentsOf("Box");
        const String edited = With(Snapshot("Box"), ListOf(entries[0], entries[1], entries[2]),
                                   ListOf(With(entries[0], R"("x":10.0,)", R"("x":11.0,)"), kClip, With(entries[2], R"("label":"probe")", R"("label":"kept")")));

        PutStructure("Box", edited);

        EXPECT_EQ(ComponentTypes(box), "TransformComponent ClipRectComponent PutProbeComponent");
        EXPECT_EQ(Snapshot("Box"), edited);
        EXPECT_EQ(box.GetComponent<PutProbeComponent>().Get(), probe);
        EXPECT_TRUE(IsTouched(box.GetRuntimeId(), "QuadRendererComponent"));
        EXPECT_TRUE(IsTouched(box.GetRuntimeId(), "ClipRectComponent"));
        EXPECT_TRUE(IsTouched(box.GetRuntimeId(), "TransformComponent"));
    }

    TEST_F(SceneControlPutStructureTest, TheSecondOfAComponentTypeIsWrittenButNeverRemoved) {
        const Vector<String> pair = ComponentsOf("Pair");
        const String box = Snapshot("Box");

        ExpectRefused("Pair", Format(R"({{"components":{}}})", ListOf(pair[0])), "bad_snapshot", "components");
        ExpectRefused("Pair", Format(R"({{"components":{}}})", ListOf(pair[0], pair[1], pair[1])), "bad_snapshot", "components[2]");
        ExpectRefused("Pair", R"({"components":[]})", "bad_snapshot", "components");
        PutStructure("Pair", Format(R"({{"components":{}}})", ListOf(pair[0], kClip, With(pair[1], R"("r":2)", R"("r":9)"))));

        EXPECT_EQ(ComponentTypes(Node("Pair")), "QuadRendererComponent ClipRectComponent QuadRendererComponent");
        EXPECT_EQ(Snapshot("Box"), box);
    }

    TEST_F(SceneControlPutStructureTest, ANewNodeOfASubclassTakesItsOwnFields) {
        const String scored = R"({"children":[],"components":[],"layer":3,"name":"Scored","score":7,"stamp":1,"type":"PutProbeNode"})";
        const String edited = Format(R"({{"children":{}}})", ListOf(Snapshot("Group/Cell"), Snapshot("Group/Other"), scored));

        PutStructure("Group", edited);

        EXPECT_NE(WithoutIds(Snapshot("Group")).find(scored), String::npos) << Snapshot("Group").c_str();
        EXPECT_EQ(Node("Scored").GetTypeMeta().typeName, PutProbeNode::GetStaticTypeName());
        EXPECT_EQ(static_cast<const PutProbeNode&>(Node("Scored")).score, 7);
        EXPECT_EQ(Node("Scored").GetLayer(), 3);
        ExpectRefused("Group/Scored", R"({"score":8})", "read_only", "score");
        ExpectRefused("Group", Format(R"({{"children":[{}]}})", With(scored, R"("stamp":1)", R"("stamp":2)")), "read_only", "children[0].stamp");
    }

    TEST_F(SceneControlPutStructureTest, AListEmptiedInANewComponentStaysEmptyAfterAnUndoAndARedo) {
        const Vector<String> box = ComponentsOf("Box");
        const String probe = With(box[2], R"("values":[3,4])", R"("values":[])");

        PutStructure("Group/Other", Format(R"({{"children":[{}]}})", NewNode("Empty", "[]", ListOf(probe))));

        EXPECT_TRUE(Require(Node("Empty").GetComponent<PutProbeComponent>()).values.empty());
    }

    TEST_F(SceneControlPutStructureTest, ARefusedChangeOfTheTreeChangesNothingAndInternsNothing) {
        const String fresh = FreshText("putTreeRefused");
        const String cell = Snapshot("Group/Cell");
        const String other = Snapshot("Group/Other");
        const Vector<String> box = ComponentsOf("Box");
        // A new node that would pass stands ahead of the one that is refused
        const String passing = NewNode(fresh);
        const auto refuse = [&](StringView entry, StringView code, StringView place) { ExpectRefused("Group", Format(R"({{"children":{}}})", ListOf(cell, other, passing, entry)), code, place); };
        const auto refuseComponent = [&](StringView component, StringView code, StringView place) { refuse(NewNode("Second", "[]", ListOf(component)), code, place); };

        refuse("{}", "bad_snapshot", "children[3].name");
        refuse(R"({"name":"  "})", "bad_snapshot", "children[3].name");
        refuse(R"({"name":"Second","type":"NoSuchNode"})", "unknown_type", "children[3].type");
        refuse(R"({"name":"Second","sourceRef":"nodes/Other"})", "read_only", "children[3].sourceRef");
        refuse(R"({"name":"Second","nmae":1})", "bad_snapshot", "nmae");
        refuse(R"({"name":"Second","layer":"1"})", "bad_snapshot", "children[3].layer");
        refuse(R"({"name":"Second","name":"Third"})", "bad_snapshot", "children[3].name");
        refuse(R"({"name":"Second","components":{}})", "bad_snapshot", "children[3].components");
        refuse("7", "bad_snapshot", "children[3]");
        refuseComponent(R"({"type":"NoSuchComponent"})", "unknown_type", "components[0]");
        refuseComponent(R"({"enabled":true})", "bad_snapshot", "components[0]");
        refuse(NewNode("Second", "[]", ListOf(kClip, kClip)), "component_exists", "components[1]");
        refuseComponent(With(box[2], R"("level":50)", R"("level":101)"), "bad_snapshot", "components[0].level");
        refuseComponent(With(box[2], R"("level":50)", R"("level":50,"levle":1)"), "bad_snapshot", "levle");
        refuseComponent(With(box[2], R"("serial":1)", R"("serial":2)"), "read_only", "components[0].serial");
        refuseComponent(With(box[2], R"("secret":1)", R"("secret":2)"), "hidden", "components[0].secret");
        refuseComponent(With(box[2], R"("locked":2)", R"("locked":3)"), "read_only", "components[0].part");
        refuseComponent(R"({"type":"UICanvasComponent","elements":[{"type":"UIElement","enabled":false}]})", "bad_snapshot", "elements[0].enabled");
        refuseComponent(R"({"type":"UICanvasComponent","elements":[{"type":"UIElement","children":[{"type":"UIElement","components":[{"type":"UITextComponent"},{"type":"UITextComponent"}]}]}]})",
                        "component_exists", "elements[0].children[0].components[1]");
        refuseComponent(R"({"type":"UICanvasComponent","elements":[{"type":"NoSuchElement"}]})", "bad_snapshot", "elements");

        ExpectRefused("Group", Format(R"({{"children":[{{"id":{}}}]}})", Node("Group").GetRuntimeId()), "bad_snapshot", "children[0].id");
        const auto components = [&](StringView list, StringView code, StringView place) { ExpectRefused("Box", Format(R"({{"components":{}}})", list), code, place); };
        components(ListOf(box[0], box[1], box[2], box[1]), "component_exists", "components[3]");
        components(ListOf(box[0], box[1], box[2], kClip, kClip), "component_exists", "components[4]");
        components(ListOf(box[1], box[0], box[2]), "bad_snapshot", "the order");
        components(ListOf(box[0], box[1], box[2], R"({"type":"NoSuchComponent"})"), "unknown_type", "components[3]");
        components(ListOf(kClip, box[0], box[1], With(box[2], R"("level":50)", R"("level":101)")), "bad_snapshot", "components[3].level");

        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());
    }

    TEST_F(SceneControlPutStructureTest, APutTakesNoNodeDeeperThanAPathNames) {
        // Group is one segment deep; each of these goes one below the last
        SceneNode* bottom = &Node("Group");
        String path = "Group";
        for (size_t depth = 2; depth < SceneNodePathLimits::kMaxSegments; ++depth) {
            bottom = &Require(_scene->CreateNode("D"_intern, bottom));
            bottom->SetGenerated(false);
            path.append("/D");
        }
        SceneNode& parent = Require(_scene->CreateNode("Last"_intern, bottom));
        parent.SetGenerated(false);
        SceneNode& sibling = Require(_scene->CreateNode("Sibling"_intern, bottom));
        sibling.SetGenerated(false);
        const String lastPath = path + "/Last";

        ExpectRefused(lastPath, Format(R"({{"children":[{}]}})", NewNode("Deeper")), "bad_snapshot", "children[0]");
        ExpectRefused(path, Format(R"({{"children":[{{"id":{},"children":[{{"id":{}}}]}}]}})", parent.GetRuntimeId(), sibling.GetRuntimeId()), "bad_snapshot", "children[0].children[0]");
        const ControlReply reordered = Put(path, Format(R"({{"children":[{},{}]}})", Snapshot(path + "/Sibling"), Snapshot(lastPath)));
        EXPECT_TRUE(reordered.IsOk()) << reordered.ErrorMessage().c_str();
        EXPECT_EQ(ChildrenOf(*bottom), "Sibling Last");
    }

    TEST_F(SceneControlPutStructureTest, OutsideTheAuthoringModeANewNodeTakesOnlyANameTheProgramKnows) {
        _authoring = false;
        const String fresh = FreshText("putTreeUnknown");
        const String cell = Snapshot("Group/Cell");
        const String other = Snapshot("Group/Other");

        ExpectRefused("Group", Format(R"({{"children":{}}})", ListOf(cell, other, NewNode(fresh))), "interning", "node takes only a name");
        ExpectRefused("Group", Format(R"({{"children":{}}})", ListOf(cell, other, NewNode("Box", ListOf(NewNode(fresh))))), "interning", "node takes only a name");
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());

        PutStructure("Group", Format(R"({{"children":{}}})", ListOf(cell, other, NewNode("Box"))));
    }

}  // namespace BECore::Tests
