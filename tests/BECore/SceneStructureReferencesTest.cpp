// Every structural command, its undo, its redo and a save with reload keep each reference on the node it named.

#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/SceneReferencesFixture.h>
#include <Common/Printers.h>

namespace BECore::Tests {

    namespace {

        /// What a command says the references are after it, told from those before it
        using Expectation = MoveOnlyFunction<ResolvedReferences(ResolvedReferences)>;

        struct Row;

        class SceneStructureReferencesTest : public SceneReferencesFixture, public ::testing::WithParamInterface<Row> {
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
            // New Node File is left out: it breaks the references to the node it replaces (new-node-file-breaks-refs).
            // A move into or out of an instance is left out: the ids change their scope, the references drop with no message and no document says so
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

    }  // namespace

}  // namespace BECore::Tests
