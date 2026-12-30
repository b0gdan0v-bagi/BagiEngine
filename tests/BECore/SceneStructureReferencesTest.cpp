// Every structural command, its undo, its redo and a save with reload keep each reference on the node it named.

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReferences.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/SceneReferencesFixture.h>
#include <Common/Printers.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <initializer_list>

namespace BECore::Tests {

    namespace {

        /// What a command says the references are after it, told from those before it
        using Expectation = MoveOnlyFunction<ResolvedReferences(ResolvedReferences)>;

        struct Row;

        /// The fixture with the methods that edit the node tree, `scene_move_node` among them
        class SceneStructureControlFixture : public SceneReferencesFixture {
        public:
            void SetUp() override {
                SceneReferencesFixture::SetUp();
                RegisterSceneStructureControl(_service, [this] { return _scene; }, [] { return true; }, History());
            }
        };

        class SceneStructureReferencesTest : public SceneStructureControlFixture, public ::testing::WithParamInterface<Row> {
        public:
            static Expectation Unchanged() {
                return [](ResolvedReferences before) { return before; };
            }

            /// The nodes of the subtree of @p node
            static void CollectIdentities(const SceneNode& node, Vector<String>& identities) {
                identities.push_back(IdentityOf(&node));
                for (const auto& child : node.GetChildren()) {
                    CollectIdentities(*child, identities);
                }
            }

            /// The subtree of @p node leaves the tree: what it holds goes with it, what named it names nothing
            static Expectation WithoutSubtree(const SceneNode& node) {
                Vector<String> gone;
                CollectIdentities(node, gone);
                return [gone = eastl::move(gone)](ResolvedReferences before) {
                    const auto removed = [&gone](const String& identity) { return eastl::find(gone.begin(), gone.end(), identity) != gone.end(); };
                    ResolvedReferences after;
                    for (ResolvedReference& reference : before) {
                        if (!removed(reference.owner)) {
                            if (removed(reference.target)) {
                                reference.target = "-";
                            }
                            after.push_back(reference);
                        }
                    }
                    return after;
                };
            }

            /// The references of the copy of @p original that @p copy is: into the original they point into the copy, the rest stay
            static Expectation WithCopy(const SceneNode& original, const SceneNode& copy) {
                Vector<String> from;
                Vector<String> to;
                CollectIdentities(original, from);
                CollectIdentities(copy, to);
                EXPECT_EQ(from.size(), to.size());
                return [from = eastl::move(from), to = eastl::move(to)](ResolvedReferences before) {
                    const auto copied = [&from, &to](const String& identity) {
                        const auto found = eastl::find(from.begin(), from.end(), identity);
                        return found != from.end() ? to[static_cast<size_t>(found - from.begin())] : identity;
                    };
                    ResolvedReferences after = before;
                    for (const ResolvedReference& reference : before) {
                        if (eastl::find(from.begin(), from.end(), reference.owner) != from.end()) {
                            after.push_back({copied(reference.owner), reference.field, copied(reference.target)});
                        }
                    }
                    SortReferences(after);
                    return after;
                };
            }

            /// The `SrLinkComponent` of @p node goes: its own references with it, and the component references to it name nothing
            static Expectation WithoutLinkComponent(const SceneNode& node) {
                return [identity = IdentityOf(&node)](ResolvedReferences before) {
                    ResolvedReferences after;
                    for (ResolvedReference& reference : before) {
                        if (reference.owner != identity) {
                            if (reference.field == "link" && reference.target == identity) {
                                reference.target = "-";
                            }
                            after.push_back(reference);
                        }
                    }
                    return after;
                };
            }

            /// Writes `target` of `First/C` as a person does, which makes the field an override of the instance
            void OverrideFirstC() {
                SceneNode& node = Node("First/C");
                SrLinkComponent& link = Require(node.GetComponent<SrLinkComponent>());
                SceneEditCapture capture;
                IComponent* const components[] = {&link};
                History().BeginEdit(*_scene, capture, components);
                link.target.SetText(Require(History().MakeReference(*_scene, capture, node, Node("First/B"))));
                ASSERT_TRUE(History().CommitEdit(*_scene, capture, "Pick"));
            }

            /// A `scene_put` of the root that gives it the children @p root and `First` the children @p first, each node by its path as it is now
            void PutFirstChildren(std::initializer_list<StringView> first, std::initializer_list<StringView> root) {
                const auto entries = [this](std::initializer_list<StringView> paths, const String& firstEntry) {
                    String list;
                    for (const StringView path : paths) {
                        const String entry = path == "First" ? firstEntry : Format(R"({{"id":{}}})", Node(path).GetRuntimeId());
                        list += Format("{}{}", list.empty() ? "" : ",", entry.c_str()).c_str();
                    }
                    return list;
                };
                const String firstEntry = Format(R"({{"id":{},"children":[{}]}})", Node("First").GetRuntimeId(), entries(first, {}));
                const ControlReply reply = Call("scene_put", Format(R"({{"node":null,"snapshot":{{"children":[{}]}}}})", entries(root, firstEntry)));
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            }

            PrefabApplyResult ApplyFirst() {
                return _overrides.ApplyToPrefab(*_scene, PrefabApplyRequest::OfNode(Node("First")), History().GetJournal(), _documents, _sync);
            }

            PrefabApplyResult _applied;
        };

        struct Row {
            const char* name;
            /// Runs before the references are read; null for nothing
            void (*prepare)(SceneStructureReferencesTest&);
            /// The command; answers what the references are after it
            Expectation (*run)(SceneStructureReferencesTest&);
            /// Null for the scene history's own
            void (*undo)(SceneStructureReferencesTest&);
            void (*redo)(SceneStructureReferencesTest&);
        };

        void PrintTo(const Row& row, std::ostream* out) {
            *out << row.name;
        }

        using Test = SceneStructureReferencesTest;

        const Row kRows[] = {
            {"Add", nullptr,
             [](Test& test) {
                 EXPECT_TRUE(test.History().AddNode(*test._scene, "New"_intern, &test.Node("Group")));
                 return test.Unchanged();
             }},
            {"RemoveReferenced", nullptr,
             [](Test& test) {
                 Expectation expected = Test::WithoutSubtree(test.Node("Group"));
                 EXPECT_TRUE(test.History().RemoveNode(*test._scene, test.Node("Group")));
                 return expected;
             }},
            {"RemoveNested", nullptr,
             [](Test& test) {
                 Expectation expected = Test::WithoutSubtree(test.Node("Group/Item"));
                 EXPECT_TRUE(test.History().RemoveNode(*test._scene, test.Node("Group/Item")));
                 return expected;
             }},
            {"RemoveInstance", nullptr,
             [](Test& test) {
                 Expectation expected = Test::WithoutSubtree(test.Node("First"));
                 EXPECT_TRUE(test.History().RemoveNode(*test._scene, test.Node("First")));
                 return expected;
             }},
            {"Duplicate", nullptr,
             [](Test& test) {
                 const IntrusivePtr<SceneNode> copy = test.History().DuplicateNode(*test._scene, test.Node("Group"));
                 return Test::WithCopy(test.Node("Group"), Require(copy));
             }},
            {"DuplicateInstance", nullptr,
             [](Test& test) {
                 const IntrusivePtr<SceneNode> copy = test.History().DuplicateNode(*test._scene, test.Node("First"));
                 return Test::WithCopy(test.Node("First"), Require(copy));
             }},
            {"MoveAmongSiblings", nullptr,
             [](Test& test) {
                 EXPECT_TRUE(test.History().MoveNode(*test._scene, test.Node("Group"), nullptr, 0));
                 return test.Unchanged();
             }},
            {"MoveToAnotherParent", nullptr,
             [](Test& test) {
                 EXPECT_TRUE(test.History().MoveNode(*test._scene, test.Node("Group/Item"), &test.Node("Other")));
                 return test.Unchanged();
             }},
            {"Rename", nullptr,
             [](Test& test) {
                 EXPECT_TRUE(test.History().RenameNode(*test._scene, test.Node("Group/Item"), "Renamed"_intern));
                 return test.Unchanged();
             }},
            {"AddComponent", nullptr,
             [](Test& test) {
                 EXPECT_TRUE(test.History().AddComponent(*test._scene, test.Node("Group"), New<TransformComponent>()));
                 return test.Unchanged();
             }},
            {"RemoveReferencedComponent", nullptr,
             [](Test& test) {
                 Expectation expected = Test::WithoutLinkComponent(test.Node("Group/Item"));
                 EXPECT_TRUE(test.History().RemoveComponent(*test._scene, test.Node("Group/Item"), "SrLinkComponent"));
                 return expected;
             }},
            {"MoveComponent", nullptr,
             [](Test& test) {
                 SceneNode& item = test.Node("Group/Item");
                 SrLinkComponent& link = Require(item.GetComponent<SrLinkComponent>());
                 EXPECT_TRUE(test.History().MoveComponent(*test._scene, item, link, 0));
                 return test.Unchanged();
             }},
            {"PutSubtree", nullptr,
             [](Test& test) {
                 Expectation expected = Test::WithoutSubtree(test.Node("Group/Item/Leaf"));
                 const String params = Format(R"({{"node":"Group/Item","snapshot":{{"children":[{{"id":{}}}]}}}})", test.Node("Group/Item/Twig").GetRuntimeId());
                 const ControlReply reply = test.Call("scene_put", params);
                 EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                 return expected;
             }},
            {"ApplyInstance", [](Test& test) { test.OverrideFirstC(); },
             [](Test& test) {
                 // Every instance follows the file, so the reference the person made in the first one appears in the second
                 const String owner = IdentityOf(&test.Node("Second/C"));
                 const String target = IdentityOf(&test.Node("Second/B"));
                 test._applied = test.ApplyFirst();
                 EXPECT_TRUE(test._applied.error.empty()) << test._applied.error.c_str();
                 EXPECT_EQ(test._applied.applied, 1u);
                 return Expectation([owner, target](ResolvedReferences before) {
                     before.push_back({owner, "target", target});
                     SortReferences(before);
                     return before;
                 });
             },
             [](Test& test) {
                 const PrefabUndoResult undone = InstanceOverrides::UndoApplyToPrefab(*test._scene, test._applied.undo, test.History().GetJournal(), test._documents, test._sync);
                 EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
             },
             [](Test& test) {
                 test._applied = test.ApplyFirst();
                 EXPECT_EQ(test._applied.applied, 1u) << test._applied.error.c_str();
             }},
            {"RevertInstance", [](Test& test) { test.OverrideFirstC(); },
             [](Test& test) {
                 const String owner = IdentityOf(&test.Node("First/C"));
                 EXPECT_TRUE(test._overrides.RevertAll(*test._scene, test.Node("First")));
                 return Expectation([owner](ResolvedReferences before) {
                     before.erase(eastl::remove_if(before.begin(), before.end(), [&owner](const ResolvedReference& reference) { return reference.owner == owner; }), before.end());
                     return before;
                 });
             }},
            {"MoveIntoAnInstance", nullptr,
             [](Test& test) {
                 const ControlReply reply = test.Call("scene_move_node", R"({"node":"Group","parent":"First"})");
                 EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                 return test.Unchanged();
             }},
            {"MoveOutOfAnInstance", nullptr,
             [](Test& test) {
                 const ControlReply reply = test.Call("scene_move_node", R"({"node":"First/A","parent":null})");
                 EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                 return test.Unchanged();
             }},
            {"MoveAnInstanceIntoAnother", nullptr,
             [](Test& test) {
                 const ControlReply reply = test.Call("scene_move_node", R"({"node":"First","parent":"Second"})");
                 EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                 return test.Unchanged();
             }},
            {"PutIntoAnInstance", nullptr,
             [](Test& test) {
                 test.PutFirstChildren({"First/A", "First/B", "First/C", "First/Chip", "Group"}, {"Hud", "Far", "Into", "Other", "First", "Second"});
                 return test.Unchanged();
             }},
            {"PutOutOfAnInstance", nullptr,
             [](Test& test) {
                 test.PutFirstChildren({"First/B", "First/C", "First/Chip"}, {"Hud", "Far", "Into", "Group", "Other", "First", "Second", "First/A"});
                 return test.Unchanged();
             }},
            // New Node File is left out: it breaks the references to the node it replaces (new-node-file-breaks-refs)
        };

        TEST_P(SceneStructureReferencesTest, EveryReferenceStaysOnTheNodeItNamed) {
            const Row& row = GetParam();
            const ResolvedReferences loaded = References();
            ASSERT_FALSE(loaded.empty());
            for (const ResolvedReference& reference : loaded) {
                ASSERT_NE(reference.target, "-") << ::testing::PrintToString(reference).c_str();
            }
            if (row.prepare != nullptr) {
                row.prepare(*this);
            }
            const ResolvedReferences before = References();
            Expectation expectation = row.run(*this);
            const ResolvedReferences after = expectation(before);
            {
                SCOPED_TRACE("done");
                EXPECT_EQ(References(), after);
            }
            {
                SCOPED_TRACE("undone");
                if (row.undo != nullptr) {
                    row.undo(*this);
                } else {
                    ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
                }
                EXPECT_EQ(References(), before);
            }
            {
                SCOPED_TRACE("redone");
                if (row.redo != nullptr) {
                    row.redo(*this);
                } else {
                    ASSERT_EQ(History().Redo(*_scene), EditResult::Applied);
                }
                EXPECT_EQ(References(), after);
            }
            {
                SCOPED_TRACE("reloaded");
                const ResolvedReferences places = ReferencesByPlace();
                ASSERT_NO_FATAL_FAILURE(SaveAndReload());
                EXPECT_EQ(ReferencesByPlace(), places);
            }
        }

        INSTANTIATE_TEST_SUITE_P(Commands, SceneStructureReferencesTest, ::testing::ValuesIn(kRows),
                                 [](const ::testing::TestParamInfo<Row>& info) { return std::string(info.param.name); });  //-NoStd: gtest names a case by a std::string

        class SceneStructureReferencesMoveTest : public SceneStructureControlFixture {
        public:
            /// The `refId` and `instanceId` of every node, in the order of the tree
            String Ids() const {
                String ids;
                const auto walk = [&ids](const auto& self, const SceneNode& node) -> void {
                    ids += Format("{}:{}:{} ", node.GetName().CStr(), node.GetRefId().CStr(), node.GetInstanceId().CStr()).c_str();
                    for (const auto& child : node.GetChildren()) {
                        self(self, *child);
                    }
                };
                walk(walk, _scene->GetRootNode());
                return ids;
            }

            /// scene_move_node is refused, naming @p holder, and leaves no trace
            void ExpectMoveRefused(StringView params, StringView holder) {
                const HashMap<String, String> places = Places();
                const ResolvedReferences references = References();
                const String ids = Ids();
                const ControlReply reply = Call("scene_move_node", params);
                EXPECT_EQ(reply.ErrorCode(), "invalid_params");
                EXPECT_NE(reply.ErrorMessage().find(Format("of the node '{}'", holder).c_str()), String::npos) << reply.ErrorMessage().c_str();
                EXPECT_EQ(Places(), places);
                EXPECT_EQ(References(), references);
                EXPECT_EQ(Ids(), ids);
                EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
                EXPECT_FALSE(History().IsDirty());
            }
        };

        TEST_F(SceneStructureReferencesMoveTest, ALockedHolderRefusesTheMove) {
            Node("Other").SetEditorFlags(EditorFlags::Locked);
            ExpectMoveRefused(R"({"node":"Group/Item/Twig","parent":"First"})", "Other");
        }

        // The id the new instance is given for the first reference is taken back when a later one is refused
        TEST_F(SceneStructureReferencesMoveTest, ALockedTargetRefusesTheMoveAndNoIdStays) {
            pugi::xml_document document;
            document.append_child("node").append_attribute("ref").set_value("nodes/Chip");
            const IntrusivePtr<SceneNode> added = _scene->InstantiateNode(document.document_element(), _images.MakeLoader());
            Require(added).SetGenerated(false);
            Node("Group/Item/Twig").SetEditorFlags(EditorFlags::Locked);
            ExpectMoveRefused(R"({"node":"Group/Item","parent":"Chip"})", "Other");
        }

        TEST_F(SceneStructureReferencesMoveTest, TheHierarchysMoveRewritesInItsStep) {
            const ResolvedReferences before = References();
            const HierarchyModel::OperationResult result = HierarchyModel::ApplyOperation(*_scene, {HierarchyModel::OperationKind::Move, &Node("Group"), &Node("First"), Scene::kAppend}, &History());
            EXPECT_TRUE(result.changed);
            EXPECT_EQ(References(), before);
            EXPECT_EQ(History().GetSteps().GetStepCount(), 1u);
        }

        TEST_F(SceneStructureReferencesMoveTest, TheHierarchysRefusedMoveChangesNothing) {
            Node("Other").SetEditorFlags(EditorFlags::Locked);
            SceneNode& twig = Node("Group/Item/Twig");
            const HierarchyModel::OperationResult result = HierarchyModel::ApplyOperation(*_scene, {HierarchyModel::OperationKind::Move, &twig, &Node("First"), Scene::kAppend}, &History());
            EXPECT_FALSE(result.changed);
            EXPECT_EQ(&Node("Group/Item/Twig"), &twig);
            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        }

        TEST_F(SceneStructureReferencesMoveTest, AMoveThatChangesNoScopeIsTheStepOfAPlainMove) {
            ASSERT_TRUE(Call("scene_move_node", R"({"node":"Group/Item","parent":"Other"})").IsOk());
            ASSERT_TRUE(History().MoveNode(*_scene, Node("Other/Item"), &Node("Group")));
            ASSERT_EQ(History().GetSteps().GetStepCount(), 2u);
            const EditStep& asked = History().GetSteps().GetStep(0);
            const EditStep& plain = History().GetSteps().GetStep(1);
            EXPECT_EQ(asked.label, plain.label);
            EXPECT_EQ(asked.commands.size(), plain.commands.size());
        }

        // `First/A` holds `hud` by the text of its node file, which the scene does not write over
        TEST_F(SceneStructureReferencesMoveTest, ATextOfANodeFileRefusesTheMove) {
            const auto moved = MoveNodeKeepingReferences(History(), *_scene, Node("Hud"), &Node("First"), Scene::kAppend, _images.MakeLoader());
            ASSERT_FALSE(moved.has_value());
            EXPECT_NE(moved.error().find("node file 'nodes/Card'"), String::npos) << moved.error().c_str();
            EXPECT_EQ(Node("Hud").GetParent(), &_scene->GetRootNode());
            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        }

        // A moved instance takes its file along: under `Second`, which has a `hud` of its own, `First/A` would name that one
        TEST_F(SceneStructureReferencesMoveTest, ATextOfAMovedInstancesFileRefusesTheMove) {
            const IntrusivePtr<SceneNode> shadow = _scene->CreateNode("Shadow"_intern, &Node("Second"));
            Require(shadow).SetGenerated(false);
            shadow->SetRefId("hud"_intern);
            const auto moved = MoveNodeKeepingReferences(History(), *_scene, Node("First"), &Node("Second"), Scene::kAppend, _images.MakeLoader());
            ASSERT_FALSE(moved.has_value());
            EXPECT_NE(moved.error().find("node file 'nodes/Card'"), String::npos) << moved.error().c_str();
            EXPECT_EQ(Node("First").GetParent(), &_scene->GetRootNode());
            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        }

        /// `Rig`, an instance whose `Arm` names its `Hinge` by the text of the node file
        class SceneStructureReferencesMovesTest : public SceneStructureReferencesMoveTest {
        public:
            void SetUp() override {
                SceneStructureReferencesMoveTest::SetUp();
                WriteFile(_folder / "root" / "config" / "nodes" / "Rig.xml", Format(R"(<node name="Rig" contentVersion="{}"><children>
  <node name="Hinge" refId="hinge"/>
  <node name="Arm"><components><component type="SrLinkComponent" target="hinge"/></components></node>
</children></node>)",
                                                                                    kContentVersion));
                pugi::xml_document document;
                document.append_child("node").append_attribute("ref").set_value("nodes/Rig");
                const IntrusivePtr<SceneNode> added = _scene->InstantiateNode(document.document_element(), _images.MakeLoader());
                Require(added).SetGenerated(false);
            }

            std::expected<Vector<FollowedReference>, String> Broken(const PlannedMove& first, const PlannedMove& second) {
                const PlannedMove moves[] = {first, second};
                return CollectReferencesBrokenByMoves(*_scene, {moves, 2}, _images.MakeLoader(), [](const FollowedReference&) { return false; });
            }
        };

        // The hinge leaves and the arm goes where its instance goes, so its text is still the node file's
        TEST_F(SceneStructureReferencesMovesTest, ATextTakenAlongWithItsNodeFileRefuses) {
            const auto broken = Broken({&Node("Rig"), &Node("Group"), Scene::kAppend}, {&Node("Rig/Hinge"), &Node("First"), Scene::kAppend});
            ASSERT_FALSE(broken.has_value());
            EXPECT_NE(broken.error().find("node file 'nodes/Rig'"), String::npos) << broken.error().c_str();
        }

        // The arm leaves the instance by itself: the scene writes it from then on, though the instance moves too
        TEST_F(SceneStructureReferencesMovesTest, ATextThatAPlainMovedNodeTakesOutOfItsInstanceIsRewritten) {
            SceneNode& arm = Node("Rig/Arm");
            const SceneNode& hinge = Node("Rig/Hinge");
            const auto broken = Broken({&Node("Rig"), &Node("Group"), Scene::kAppend}, {&arm, nullptr, Scene::kAppend});
            ASSERT_TRUE(broken.has_value()) << broken.error().c_str();
            ASSERT_EQ(broken->size(), 1u);
            EXPECT_EQ(broken->front().holder, &arm);
            EXPECT_EQ(broken->front().target, &hinge);
            EXPECT_EQ(&Node("Rig/Arm"), &arm);
        }

    }  // namespace

}  // namespace BECore::Tests
