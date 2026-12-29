// A scene_put or a layout import that moves nodes keeps every reference on the node it named, or is refused as a whole

#include <BECore/Scene/SceneControlImport.h>
#include <BECore/SceneReferencesFixture.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
#include <initializer_list>

namespace BECore::Tests {

    namespace {

        class ScenePutReferencesTest : public SceneReferencesFixture {
        public:
            /// The snapshot entry that keeps the node at @p path as it is
            String Entry(StringView path) const {
                return Format(R"({{"id":{}}})", Node(path).GetRuntimeId());
            }

            String Entries(std::initializer_list<StringView> paths) const {
                String entries;
                for (const StringView path : paths) {
                    if (!entries.empty()) {
                        entries += ",";
                    }
                    entries += Entry(path);
                }
                return entries;
            }

            /// A put of the root that leaves its children as they are but for `First`, which gets @p first as its children, and for `Other`
            String PutOfRoot(StringView first, StringView other = {}) const {
                const String otherEntry = other.empty() ? Entry("Other") : String(other.data(), other.size());
                return Format(R"({{"node":null,"snapshot":{{"children":[{},{},{{"id":{},"children":[{}]}},{}]}}}})", Entries({"Hud", "Far", "Into", "Group"}), otherEntry, Node("First").GetRuntimeId(),
                              first, Entry("Second"));
            }

            /// Moves `Group/Item/Twig`, which `Other` names, into `First`; @p other is the entry of `Other`
            String PutOfTwigIntoFirst(StringView other) const {
                const String first = Format(R"({},{{"id":{},"name":"Moved"}})", Entries({"First/A", "First/B", "First/C", "First/Chip"}), Node("Group/Item/Twig").GetRuntimeId());
                return PutOfRoot(first, other);
            }

            /// The names and ids of every node, in the order of the tree
            String Tree() const {
                String tree;
                const auto walk = [&tree](const auto& self, const SceneNode& node) -> void {
                    tree += Format("{}:{}:{}(", node.GetName().CStr(), node.GetRefId().CStr(), node.GetInstanceId().CStr()).c_str();
                    for (const auto& child : node.GetChildren()) {
                        self(self, *child);
                    }
                    tree += ")";
                };
                walk(walk, _scene->GetRootNode());
                return tree;
            }

            void ExpectPut(StringView params) {
                const ControlReply reply = Call("scene_put", params);
                ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            }
        };

        TEST_F(ScenePutReferencesTest, ALockedHolderRefusesThePutAndLeavesNoTrace) {
            Node("Other").SetEditorFlags(EditorFlags::Locked);
            const String tree = Tree();
            const ResolvedReferences references = References();

            const ControlReply reply = Call("scene_put", PutOfTwigIntoFirst({}));

            EXPECT_EQ(reply.ErrorCode(), "invalid_params");
            EXPECT_NE(reply.ErrorMessage().find("of the node 'Other' (SrLinkComponent, field target)"), String::npos) << reply.ErrorMessage().c_str();
            EXPECT_EQ(Tree(), tree);
            EXPECT_EQ(References(), references);
            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
            EXPECT_FALSE(History().IsDirty());
        }

        TEST_F(ScenePutReferencesTest, APutThatWritesTheReferenceKeepsTheClientsText) {
            const String other = Format(R"({{"id":{},"components":[{{"type":"SrLinkComponent","target":"far"}}]}})", Node("Other").GetRuntimeId());

            ASSERT_NO_FATAL_FAILURE(ExpectPut(PutOfTwigIntoFirst(other)));

            EXPECT_EQ(Require(Node("Other").GetComponent<SrLinkComponent>()).target.GetText(), "far"_intern);
        }

        TEST_F(ScenePutReferencesTest, AHolderThatThePutTakesOutRefusesNothing) {
            Node("Other").SetEditorFlags(EditorFlags::Locked);
            const String first = Format("{},{}", Entries({"First/A", "First/B", "First/C", "First/Chip"}), Entry("Group/Item/Twig"));
            const String params = Format(R"({{"node":null,"snapshot":{{"children":[{},{{"id":{},"children":[{}]}},{}]}}}})", Entries({"Hud", "Far", "Into", "Group"}), Node("First").GetRuntimeId(),
                                         first, Entry("Second"));

            ASSERT_NO_FATAL_FAILURE(ExpectPut(params));
        }

        TEST_F(ScenePutReferencesTest, AMoveIntoANewNodeBelowAnInstanceKeepsTheReferences) {
            const ResolvedReferences before = References();
            const String first = Format(R"({},{{"name":"Box","children":[{}]}})", Entries({"First/A", "First/B", "First/C", "First/Chip"}), Entry("Group/Item"));
            const String params = PutOfRoot(first);

            ASSERT_NO_FATAL_FAILURE(ExpectPut(params));

            Node("First/Box/Item");
            EXPECT_EQ(References(), before);
            EXPECT_EQ(History().GetSteps().GetStepCount(), 1u);
            ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
            EXPECT_EQ(References(), before);
        }

        // The entry that stays moves up in the list the put writes, so it is found by what it says and not by its place
        TEST_F(ScenePutReferencesTest, ALinkOfAScriptStaysThroughAListEditOfThePut) {
            const String link = R"({"type":"SrLinkComponent","target":"leaf","link":"first"})";
            ASSERT_NO_FATAL_FAILURE(ExpectPut(Format(
                R"({{"node":"Far","snapshot":{{"components":[{},{{"type":"ScriptComponent","values":[{{"name":"gone","type":"node","value":"far"}},{{"name":"door","type":"node","value":"twig"}}]}}]}}}})",
                link)));
            const String far = Format(R"({{"id":{},"components":[{},{{"type":"ScriptComponent","values":[{{"name":"door","type":"node","value":"twig"}}]}}]}})", Node("Far").GetRuntimeId(), link);
            const String first = Format("{},{}", Entries({"First/A", "First/B", "First/C", "First/Chip"}), Entry("Group/Item/Twig"));
            const String params = Format(R"({{"node":null,"snapshot":{{"children":[{},{},{},{},{},{{"id":{},"children":[{}]}},{}]}}}})", Entry("Hud"), far, Entry("Into"), Entry("Group"),
                                         Entry("Other"), Node("First").GetRuntimeId(), first, Entry("Second"));

            ASSERT_NO_FATAL_FAILURE(ExpectPut(params));

            const ControlReply reply = Call("scene_get", R"({"node":"Far","component":"ScriptComponent","path":"values.unused[0].value"})");
            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            EXPECT_EQ(FindReferencedNode(Node("Far"), StringView(StringOf(reply.Result(), "value"))), &Node("First/Twig"));
        }

        /// `Second`, an instance, stands below `Group`, which the imports take as their layout root
        class SceneImportReferencesTest : public ScenePutReferencesTest {
        public:
            void SetUp() override {
                ScenePutReferencesTest::SetUp();
                RegisterSceneImportControl(_service, [this] { return _scene; }, [] { return true; }, History(), _fileSystem);
                ASSERT_TRUE(History().MoveNode(*_scene, Node("Second"), &Node("Group")));
                History().Clear();
                // `Twig`, which `Other` names, goes into a node the import makes below the instance
                const Vector<uint8_t> file =
                    MakeGlb(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"name":"Second","children":[1]},{"name":"Box","children":[2]},{"name":"Twig"}]})", {});
                WriteFile(_folder / "root" / "assets" / "level.glb", StringView(reinterpret_cast<const char*>(file.data()), file.size()));
            }

            ControlReply Import() {
                return Call("scene_import_layout", R"({"file":"assets/level.glb","name":"Group"})");
            }
        };

        TEST_F(SceneImportReferencesTest, AnImportThatMovesUnderAnInstanceKeepsTheReferences) {
            const ResolvedReferences before = References();

            const ControlReply reply = Import();

            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
            Node("Group/Second/Box/Twig");
            EXPECT_EQ(References(), before);
            EXPECT_EQ(History().GetSteps().GetStepCount(), 1u);
            ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
            EXPECT_EQ(References(), before);
        }

        TEST_F(SceneImportReferencesTest, ALockedHolderRefusesTheImportAndLeavesNoTrace) {
            Node("Other").SetEditorFlags(EditorFlags::Locked);
            const String tree = Tree();

            const ControlReply reply = Import();

            EXPECT_EQ(reply.ErrorCode(), "invalid_params");
            EXPECT_NE(reply.ErrorMessage().find("of the node 'Other' (SrLinkComponent, field target)"), String::npos) << reply.ErrorMessage().c_str();
            EXPECT_EQ(Tree(), tree);
            EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
            EXPECT_FALSE(History().IsDirty());
        }

    }  // namespace

}  // namespace BECore::Tests
