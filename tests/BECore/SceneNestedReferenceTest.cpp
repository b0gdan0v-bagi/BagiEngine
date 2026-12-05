#include <BECore/Config/XmlDocument.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        /// A node file called @p name with @p children below it
        String NodeWith(StringView name, StringView children) {
            return Format(R"(<node name="{}"><children>{}</children></node>)", name, children);
        }

        constexpr const char* kLeafNode = R"(<node name="Leaf"><components>
  <component type="TransformComponent" x="1" y="1"/>
  <component type="RectComponent" width="1" height="1"/>
</components></node>)";

        /// The node reached from @p from by the child names of @p path ("A/B"), empty when one is missing
        pugi::xml_node NodeAt(pugi::xml_node from, StringView path) {
            while (from && !path.empty()) {
                const size_t slash = path.find('/');
                const String name{path.substr(0, slash)};
                from = from.child("children").find_child_by_attribute("node", "name", name.c_str());
                path = slash == StringView::npos ? StringView{} : path.substr(slash + 1);
            }
            return from;
        }

        pugi::xml_node SceneNodeCalled(const pugi::xml_document& doc, const char* name) {
            return doc.document_element().child("scenes").child("scene").child("nodes").find_child_by_attribute("node", "name", name);
        }

        pugi::xml_node ComponentOf(pugi::xml_node node, const char* type) {
            return node.child("components").find_child_by_attribute("component", "type", type);
        }

        Vector<String> ChildNames(pugi::xml_node node) {
            Vector<String> names;
            for (pugi::xml_node child : node.child("children").children("node")) {
                names.emplace_back(child.attribute("name").as_string());
            }
            return names;
        }

        bool HasRefAnywhere(pugi::xml_node root) {
            return !root.find_node([](pugi::xml_node node) { return StringView{node.name()} == "node" && node.attribute("ref"); }).empty();
        }

        constexpr const char* kMiddleNode = R"(<node name="Middle"><components><component type="TransformComponent" x="2"/></components>
  <children><node ref="nodes/Leaf"/></children></node>)";

        constexpr const char* kOuterNode = R"(<node name="Outer"><components><component type="TransformComponent" x="3"/><component type="RectComponent" width="3" height="3"/></components>
  <children><node ref="nodes/Middle"/></children></node>)";

        /// An instance of Outer, and an instance of Middle under an inline node, spelled without `name` and with an override that says what the file says
        constexpr const char* kNestedSceneNodes = R"(<node ref="nodes/Outer"/><node name="Holder"><children>)"
                                                  R"(<node ref="nodes/Middle"><components><component type="TransformComponent" x="2"/></components></node></children></node>)";

        // Written by hand, comments inside and around the nested references: one in the `<children>` of an inline node, one that a patch adds and
        // one inside an inline node that a patch adds
        constexpr const char* kCommentedNestedNodes = R"(<node name="Holder"><children>
  <!-- around -->
  <node ref="nodes/Middle">
    <!-- inside -->
    <components><component type="TransformComponent" y="7"/></components>
    <!-- the leaf -->
    <patch-set at-path="children[Leaf].components[type=RectComponent]" width="5"/>
  </node>
</children></node>
<node ref="nodes/Leaf">
  <patch-add at-path="children[Added]">
    <!-- added -->
    <node ref="nodes/Middle" name="Added">
      <!-- inside the added -->
      <patch-set at-path="children[Leaf].components[type=RectComponent]" width="5"/>
    </node>
  </patch-add>
  <patch-add at-path="children[Group]"><node name="Group"><children>
    <!-- in the group -->
    <node ref="nodes/Leaf"/>
  </children></node></patch-add>
</node>)";

        /// Every authored node below @p node with the node file it is an instance of: "Name@nodes/File(..)"
        String LinksOf(const SceneNode& node) {
            String links;
            for (const auto& child : node.GetChildren()) {
                if (!child->IsGenerated()) {
                    links += Format("{}@{}({}) ", child->GetName().CStr(), child->GetSourceRef().CStr(), LinksOf(*child));
                }
            }
            return links;
        }

        /// @p message holds every one of @p parts
        void ExpectMentions(const String& message, std::initializer_list<const char*> parts) {
            for (const char* part : parts) {
                EXPECT_NE(message.find(part), String::npos) << "no '" << part << "' in: " << message.c_str();
            }
        }

    }  // namespace

    /// Node files that refer to each other, in a temp folder behind a loader that counts its reads
    class SceneNestedReferenceTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _dir = TestTempDirectory("BagiSceneNestedReferenceTest");
            MakeEmptyDirectory(_dir);
            Node("Leaf", kLeafNode);
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        void Node(const char* name, StringView xml) {
            WriteFile(_dir / "nodes" / Format("{}.xml", name), xml);
        }

        NodeFileLoader Loader() {
            return [this, files = MakeDirectoryNodeLoader(_dir)](StringView ref, pugi::xml_document& out, String& error) mutable {
                _reads.emplace_back(ref);
                return files(ref, out, error);
            };
        }

        /// Expands the scene whose `<nodes>` hold @p nodesXml into _document
        NodeExpansion Expand(StringView nodesXml, bool markSource = false) {
            const String text = SceneConfigText(nodesXml);
            EXPECT_TRUE(_document.load_string(text.c_str()));
            NodeFileLoader loader = Loader();
            return ExpandNodeReferences(_document.document_element(), loader, markSource);
        }

        Path _dir;
        pugi::xml_document _document;
        Vector<String> _reads;
    };

    TEST_F(SceneNestedReferenceTest, OverridesApplyFromTheInnerFileOutwardsToTheScene) {
        Node("Middle", NodeWith("Middle", R"(<node ref="nodes/Leaf"><components>
            <component type="TransformComponent" x="2" y="2"/><component type="RectComponent" width="2"/></components></node>)"));
        Node("Outer", NodeWith("Outer", R"(<node ref="nodes/Middle">
            <patch-set at-path="children[Leaf].components[type=TransformComponent]" y="3"/>
            <patch-set at-path="children[Leaf].components[type=RectComponent]" width="3"/></node>)"));

        const NodeExpansion result = Expand(R"(<node ref="nodes/Outer"><patch-set at-path="children[Middle].children[Leaf].components[type=RectComponent]" width="4"/></node>)");

        EXPECT_TRUE(result.Ok());
        EXPECT_TRUE(result.warnings.empty());
        EXPECT_EQ(result.expanded, 1u);
        EXPECT_FALSE(HasRefAnywhere(_document));
        const pugi::xml_node leaf = NodeAt(SceneNodeCalled(_document, "Outer"), "Middle/Leaf");
        EXPECT_STREQ(ComponentOf(leaf, "TransformComponent").attribute("x").as_string(), "2");
        EXPECT_STREQ(ComponentOf(leaf, "TransformComponent").attribute("y").as_string(), "3");
        EXPECT_STREQ(ComponentOf(leaf, "RectComponent").attribute("width").as_string(), "4");
        EXPECT_STREQ(ComponentOf(leaf, "RectComponent").attribute("height").as_string(), "1");
    }

    TEST_F(SceneNestedReferenceTest, WhatAPatchBringsIsExpandedBeforeTheNextPatchApplies) {
        Node("Box", NodeWith("Box", R"(<node name="Slot"/>)"));

        const NodeExpansion result = Expand(R"(<node ref="nodes/Box">
            <patch-add at-path="children[Added]"><node ref="nodes/Leaf" name="Added"><components><component type="TransformComponent" x="7"/></components></node></patch-add>
            <patch-set at-path="children[Added].components[type=RectComponent]" height="9"/>
            <patch-add at-path="children[Group]"><node name="Group"><children><node ref="nodes/Leaf"/></children></node></patch-add>
            <patch-set at-path="children[Slot]"><children><node ref="nodes/Leaf" name="Written"/></children></patch-set>
            <patch-set at-path="children[Slot].children[Written].components[type=RectComponent]" width="5"/>
        </node>)");

        EXPECT_TRUE(result.Ok()) << (result.errors.empty() ? "" : result.errors[0].c_str());
        EXPECT_TRUE(result.warnings.empty()) << (result.warnings.empty() ? "" : result.warnings[0].c_str());
        EXPECT_FALSE(HasRefAnywhere(_document));
        const pugi::xml_node box = SceneNodeCalled(_document, "Box");
        EXPECT_EQ(ChildNames(box), (Vector<String>{"Slot", "Added", "Group"}));
        EXPECT_STREQ(ComponentOf(NodeAt(box, "Added"), "TransformComponent").attribute("x").as_string(), "7");
        EXPECT_STREQ(ComponentOf(NodeAt(box, "Added"), "RectComponent").attribute("height").as_string(), "9");
        EXPECT_TRUE(NodeAt(box, "Group/Leaf"));
        EXPECT_STREQ(ComponentOf(NodeAt(box, "Slot/Written"), "RectComponent").attribute("width").as_string(), "5");
    }

    /// A path through the only `node` of a list adds into that node, where a whole `<children>` is a place of nodes too
    TEST_F(SceneNestedReferenceTest, TheNodesOfAListAPatchAddsToANodeAreExpanded) {
        Node("Box", NodeWith("Box", R"(<node name="Slot"/>)"));

        const NodeExpansion result = Expand(R"(<node ref="nodes/Box"><patch-add at-path="children.node[Kids]"><children name="Kids"><node ref="nodes/Leaf"/></children></patch-add></node>)");

        EXPECT_TRUE(result.Ok());
        EXPECT_TRUE(result.warnings.empty());
        EXPECT_FALSE(HasRefAnywhere(_document));
        EXPECT_TRUE(NodeAt(SceneNodeCalled(_document, "Box"), "Slot/Leaf"));
    }

    TEST_F(SceneNestedReferenceTest, AReferenceBelowInlineNodesOfASceneIsExpandedAndOneInAFieldIsData) {
        const NodeExpansion result = Expand(R"(<node name="Holder">
            <components><component type="Anything"><children><node ref="nodes/Leaf"/></children></component></components>
            <children><node name="Inner"><children><node ref="nodes/Leaf"/></children></node></children></node>)");

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 1u);
        const pugi::xml_node holder = SceneNodeCalled(_document, "Holder");
        EXPECT_TRUE(ComponentOf(NodeAt(holder, "Inner/Leaf"), "RectComponent"));
        EXPECT_STREQ(ComponentOf(holder, "Anything").child("children").child("node").attribute("ref").as_string(), "nodes/Leaf");
    }

    TEST_F(SceneNestedReferenceTest, AFileThatClosesACycleDropsThatNodeAlone) {
        Node("Self", NodeWith("Self", R"(<node ref="nodes/Self"/><node name="Kept"/>)"));
        Node("Ping", NodeWith("Ping", R"(<node ref="nodes/Pong"/>)"));
        Node("Pong", NodeWith("Pong", R"(<node ref="nodes/Ping"/>)"));

        const NodeExpansion result = Expand(R"(<node ref="nodes/Self"/><node ref="nodes/Ping"/>)");

        EXPECT_EQ(result.expanded, 2u);
        ASSERT_EQ(result.errors.size(), 2u);
        ExpectMentions(result.errors[0], {"'Main'", "node reference 'nodes/Self'", "nested reference 'nodes/Self'", "cycle: nodes/Self -> nodes/Self"});
        ExpectMentions(result.errors[1], {"node reference 'nodes/Ping'", "in node file 'nodes/Pong'", "cycle: nodes/Ping -> nodes/Pong -> nodes/Ping"});
        EXPECT_EQ(ChildNames(SceneNodeCalled(_document, "Self")), (Vector<String>{"Kept"}));
        EXPECT_EQ(ChildNames(SceneNodeCalled(_document, "Ping")), (Vector<String>{"Pong"}));
        EXPECT_TRUE(ChildNames(NodeAt(SceneNodeCalled(_document, "Ping"), "Pong")).empty());
    }

    TEST_F(SceneNestedReferenceTest, ASceneMayAddAnInstanceToAnInstanceOfTheSameFileWhileAFileThatDoesSoToItsOwnCloses) {
        Node("Box", NodeWith("Box", ""));
        Node("Wrap", NodeWith("Wrap", R"(<node ref="nodes/Box"><patch-add at-path="children[Again]"><node ref="nodes/Wrap" name="Again"/></patch-add></node>)"));

        const NodeExpansion fine = Expand(R"(<node ref="nodes/Box"><patch-add at-path="children[Twin]"><node ref="nodes/Box" name="Twin"/></patch-add></node>)");
        EXPECT_TRUE(fine.Ok()) << (fine.errors.empty() ? "" : fine.errors[0].c_str());
        EXPECT_EQ(fine.expanded, 2u);
        EXPECT_EQ(ChildNames(SceneNodeCalled(_document, "Box")), (Vector<String>{"Twin"}));

        const NodeExpansion closed = Expand(R"(<node ref="nodes/Wrap"/>)");
        ASSERT_EQ(closed.errors.size(), 1u);
        ExpectMentions(closed.errors[0], {"in node file 'nodes/Wrap'", "cycle: nodes/Wrap -> nodes/Wrap"});
        EXPECT_TRUE(ChildNames(NodeAt(SceneNodeCalled(_document, "Wrap"), "Box")).empty());
    }

    TEST_F(SceneNestedReferenceTest, FilesNestedPastTheDepthLimitStopThere) {
        const size_t files = kMaxNodeNestingDepth + 1;
        for (size_t i = 0; i < files; ++i) {
            const String next = i + 1 < files ? Format(R"(<node ref="nodes/D{}"/>)", i + 1) : String();
            Node(Format("D{}", i).c_str(), NodeWith(Format("D{}", i), next));
        }

        const NodeExpansion result = Expand(R"(<node ref="nodes/D0"/>)");

        ASSERT_EQ(result.errors.size(), 1u);
        ExpectMentions(result.errors[0], {Format("nested reference 'nodes/D{}'", kMaxNodeNestingDepth).c_str(), "deeper than"});
        size_t depth = 0;
        for (pugi::xml_node node = SceneNodeCalled(_document, "D0"); node; node = node.child("children").child("node")) {
            ++depth;
        }
        EXPECT_EQ(depth, kMaxNodeNestingDepth);
    }

    TEST_F(SceneNestedReferenceTest, TheReferencesNodeFilesBringShareOneLimitPerCall) {
        const size_t half = kMaxNestedNodeReferences / 2 + 1;
        String references;
        for (size_t i = 0; i < half; ++i) {
            references.append(R"(<node ref="nodes/Empty"/>)");
        }
        Node("Empty", R"(<node name="Empty"/>)");
        Node("Half", NodeWith("Half", references));

        const NodeExpansion result = Expand(R"(<node ref="nodes/Half" name="First"/><node ref="nodes/Half" name="Second"/>)");

        EXPECT_EQ(result.expanded, 2u);
        const size_t over = 2 * half - kMaxNestedNodeReferences;
        ASSERT_EQ(result.errors.size(), over);
        ExpectMentions(result.errors.back(), {"nested reference 'nodes/Empty'", "nested in node files"});
        EXPECT_EQ(ChildNames(SceneNodeCalled(_document, "First")).size(), half);
        EXPECT_EQ(ChildNames(SceneNodeCalled(_document, "Second")).size(), half - over);
    }

    TEST_F(SceneNestedReferenceTest, ANestedReferenceThatCannotBeUsedLeavesTheRestOfTheInstance) {
        Node("Panel", NodeWith("Panel", R"(<node ref="nodes/Missing"/><node name="Kept"/><node ref="nodes/Leaf"><components><component type="Nothing"/></components></node>)"));

        const NodeExpansion result = Expand(R"(<node ref="nodes/Panel"><patch-add at-path="children[Broken]"><node ref="nodes/Leaf" name="Broken" foo="1"/></patch-add></node>)");

        EXPECT_EQ(result.expanded, 1u);
        ASSERT_EQ(result.errors.size(), 3u);
        ExpectMentions(result.errors[0], {"'Main'", "node reference 'nodes/Panel'", "nested reference 'nodes/Missing' in node file 'nodes/Panel'", "does not exist"});
        ExpectMentions(result.errors[1], {"nested reference 'nodes/Leaf'", "'Nothing'"});
        ExpectMentions(result.errors[2], {"node reference 'nodes/Panel': nested reference 'nodes/Leaf': ", "'foo'"});
        EXPECT_EQ(ChildNames(SceneNodeCalled(_document, "Panel")), (Vector<String>{"Kept"}));
    }

    TEST_F(SceneNestedReferenceTest, AStalePatchOfANestedReferenceIsAWarning) {
        Node("Panel", NodeWith("Panel", R"(<node ref="nodes/Leaf"><patch-remove at-path="children[Gone]"/></node>)"));

        const NodeExpansion result = Expand(R"(<node ref="nodes/Panel"/>)");

        EXPECT_TRUE(result.Ok());
        ASSERT_EQ(result.warnings.size(), 1u);
        ExpectMentions(result.warnings[0], {"'Main'", "node reference 'nodes/Panel'", "nested reference 'nodes/Leaf' in node file 'nodes/Panel'", "children[Gone]"});
        EXPECT_TRUE(NodeAt(SceneNodeCalled(_document, "Panel"), "Leaf"));
    }

    /// What a writer judges a reference by: the warnings of its own text, apart from what the node files bring with them
    TEST_F(SceneNestedReferenceTest, ExpandingOneReferenceKeepsWhatItsTextSaysApartFromWhatTheFilesBring) {
        Node("Panel", NodeWith("Panel", R"(<node ref="nodes/Leaf"><patch-remove at-path="children[InTheFile]"/></node><node ref="nodes/Missing"/>)"));
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(R"(<node ref="nodes/Panel"><patch-remove at-path="children[Own]"/>
            <patch-add at-path="children[Added]"><node ref="nodes/Leaf" name="Added"><patch-remove at-path="children[OwnToo]"/></node></patch-add></node>)"));

        pugi::xml_document out;
        String error;
        Vector<String> warnings;
        NestedNodeFindings nested;
        NodeFileLoader loader = Loader();
        ASSERT_TRUE(ExpandNodeReference(reference.document_element(), loader, false, out, error, &warnings, &nested)) << error.c_str();

        ASSERT_EQ(warnings.size(), 2u);
        ExpectMentions(warnings[0], {"children[Own]"});
        ExpectMentions(warnings[1], {"nested reference 'nodes/Leaf': ", "children[OwnToo]"});
        ASSERT_EQ(nested.warnings.size(), 1u);
        ExpectMentions(nested.warnings[0], {"in node file 'nodes/Panel'", "children[InTheFile]"});
        ASSERT_EQ(nested.errors.size(), 1u);
        ExpectMentions(nested.errors[0], {"nested reference 'nodes/Missing'"});
    }

    /// What a caller that must lose nothing of a reference goes by: a removal or a missing anchor loses nothing
    TEST_F(SceneNestedReferenceTest, ExpandingOneReferenceTellsWhichWritesOfItsTextHadNoPlace) {
        Node("Panel", NodeWith("Panel", R"(<node ref="nodes/Leaf"><patch-set at-path="children[InTheFile]" layer="1"/></node>)"));
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string(R"(<node ref="nodes/Panel"><patch-remove at-path="children[Removed]"/><patch-set at-path="children[Set]" layer="1"/>
            <patch-add at-path="children[Added]" after="Nobody"><node ref="nodes/Leaf" name="Added"><components><component type="TransformComponent">
                <patch-set at-path="points[Below]" x="1"/></component></components></node></patch-add></node>)"));

        pugi::xml_document out;
        String error;
        Vector<String> warnings;
        NestedNodeFindings nested;
        NodeFileLoader loader = Loader();
        ASSERT_TRUE(ExpandNodeReference(reference.document_element(), loader, false, out, error, &warnings, &nested)) << error.c_str();

        EXPECT_EQ(warnings.size(), 4u);
        ASSERT_EQ(nested.skippedWrites.size(), 2u);
        ExpectMentions(nested.skippedWrites[0], {"children[Set]"});
        ExpectMentions(nested.skippedWrites[1], {"nested reference 'nodes/Leaf': ", "component 'TransformComponent'", "points[Below]"});
    }

    TEST_F(SceneNestedReferenceTest, EveryInstanceOfEveryLevelIsMarkedWithItsFile) {
        Node("Middle", NodeWith("Middle", R"(<node ref="nodes/Leaf"/><node name="Plain"/>)"));
        Node("Outer", NodeWith("Outer", R"(<node ref="nodes/Middle"/>)"));

        ASSERT_TRUE(Expand(R"(<node ref="nodes/Outer"/>)", true).Ok());

        const pugi::xml_node outer = SceneNodeCalled(_document, "Outer");
        EXPECT_STREQ(outer.attribute("sourceRef").as_string(), "nodes/Outer");
        EXPECT_STREQ(NodeAt(outer, "Middle").attribute("sourceRef").as_string(), "nodes/Middle");
        EXPECT_STREQ(NodeAt(outer, "Middle/Leaf").attribute("sourceRef").as_string(), "nodes/Leaf");
        EXPECT_FALSE(NodeAt(outer, "Middle/Plain").attribute("sourceRef"));
    }

    TEST_F(SceneNestedReferenceTest, AFileIsReadOnceInACallHoweverOftenItIsNested) {
        Node("Pair", NodeWith("Pair", R"(<node ref="nodes/Leaf" name="A"/><node ref="nodes/Leaf" name="B"/>)"));

        ASSERT_TRUE(Expand(R"(<node ref="nodes/Pair"/><node ref="nodes/Pair"/><node ref="nodes/Leaf"/>)").Ok());

        EXPECT_EQ(_reads, (Vector<String>{"nodes/Pair", "nodes/Leaf"}));
    }

    /// What a node file document, the cook and the checks expand: the content of a file, which that file may not refer to
    TEST_F(SceneNestedReferenceTest, TheContentOfAFileIsExpandedWithTheFileInItsChain) {
        pugi::xml_document file;
        ASSERT_TRUE(file.load_string(R"(<node name="F"><children><node ref="nodes/Leaf"/><node ref="nodes/F"/></children></node>)"));
        const StringView chain[] = {"nodes/F"};

        NodeFileLoader loader = Loader();
        const NodeExpansion result = ExpandChildReferences(file.document_element(), loader, chain);

        EXPECT_EQ(result.expanded, 1u);
        ASSERT_EQ(result.errors.size(), 1u);
        ExpectMentions(result.errors[0], {"nested reference 'nodes/F'", "cycle: nodes/F -> nodes/F"});
        EXPECT_EQ(ChildNames(file.document_element()), (Vector<String>{"Leaf"}));
    }

    TEST_F(SceneNestedReferenceTest, APatchCannotMakeAReferenceOfANode) {
        Node("Panel", NodeWith("Panel", R"(<node name="Kept"/>)"));

        const NodeExpansion result = Expand(R"(<node ref="nodes/Panel"><patch-set at-path="children[Kept]" ref="nodes/Leaf" layer="4"/></node>)");

        EXPECT_TRUE(result.Ok());
        ASSERT_EQ(result.warnings.size(), 1u);
        ExpectMentions(result.warnings[0], {"children[Kept]", "'ref'"});
        const pugi::xml_node kept = NodeAt(SceneNodeCalled(_document, "Panel"), "Kept");
        EXPECT_STREQ(kept.attribute("layer").as_string(), "4");
        EXPECT_FALSE(kept.attribute("ref"));
    }

    /// A scene over nested node files, saved by WriteSceneToConfig and loaded again
    class SceneNestedReferenceSaveTest : public SceneNestedReferenceTest {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            SceneNestedReferenceTest::SetUp();
            Node("Middle", kMiddleNode);
            Node("Outer", kOuterNode);
            _files = MakeDirectoryNodeLoader(_dir);
        }

        void TearDown() override {
            _manager.Reset();
            SceneNestedReferenceTest::TearDown();
        }

        /// Use through ASSERT_NO_FATAL_FAILURE
        void Load(StringView nodesXml) {
            const String text = SceneConfigText(nodesXml);
            ASSERT_TRUE(_config.LoadFromString(text));
            _manager = LoadSceneManager(_config.GetRoot(), _files);
            _manager->Initialize();
            ASSERT_NE(_manager->GetSceneByName("Main"_intern), nullptr);
        }

        /// As Load for a file on disk, whose comments the document keeps. Use through ASSERT_NO_FATAL_FAILURE
        void LoadFile(StringView nodesXml) {
            WriteFile(_dir / "SceneConfig.xml", SceneConfigText(nodesXml));
            ASSERT_TRUE(_config.LoadFromFile(_dir / "SceneConfig.xml"));
            _manager = LoadSceneManager(_config.GetRoot(), _files);
            _manager->Initialize();
            ASSERT_NE(_manager->GetSceneByName("Main"_intern), nullptr);
        }

        void Resize(StringView path, float width) {
            RectComponent& rect = Require(At(path).GetComponent<RectComponent>());
            rect.SetSize({width, rect.GetSize().y});
        }

        Scene& Main() {
            return *_manager->GetSceneByName("Main"_intern);
        }

        /// The node reached from the scene root by the names of @p path ("Outer/Middle")
        SceneNode& At(StringView path) {
            SceneNode* node = &Main().GetRootNode();
            while (!path.empty()) {
                const size_t slash = path.find('/');
                const StringView name = path.substr(0, slash);
                path = slash == StringView::npos ? StringView{} : path.substr(slash + 1);
                SceneNode* found = nullptr;
                for (const auto& child : node->GetChildren()) {
                    found = found == nullptr && child->GetName().ToStringView() == name ? child.Get() : found;
                }
                node = &Require(found);
            }
            return *node;
        }

        void Move(StringView path, float x) {
            MoveToX(Require(At(path).GetComponent<TransformComponent>()), x);
        }

        /// An authored instance of @p ref under the node of @p path, as the editor drops one
        SceneNode& Drop(const char* ref, StringView path) {
            pugi::xml_document reference;
            reference.append_child("node").append_attribute("ref").set_value(ref);
            const IntrusivePtr<SceneNode> instance = Main().InstantiateNode(reference.document_element(), _files, &At(path));
            SceneNode& node = Require(instance);
            node.SetGenerated(false);
            return node;
        }

        pugi::xml_node SavedNodes() const {
            return _config.GetRoot().GetPugiNode().child("scenes").child("scene").child("nodes");
        }

        String SavedNodeText(const char* attribute, const char* value) const {
            return XmlText(SavedNodes().find_child_by_attribute("node", attribute, value));
        }

        void Save() {
            _notes.clear();
            ASSERT_TRUE(WriteSceneToConfig(_config.GetRoot().GetPugiNode(), Main(), &_files, &_notes));
        }

        /// The saved document loads with the data and the instances of the live scene
        void ExpectReloadsAsLive() {
            XmlDocument saved;
            ASSERT_TRUE(saved.LoadFromString(_config.ToText()));
            const IntrusivePtr<SceneManager> reloaded = LoadSceneManager(saved.GetRoot(), _files);
            reloaded->Initialize();
            Scene& scene = Require(reloaded->GetSceneByName("Main"_intern));
            EXPECT_EQ(LinksOf(scene.GetRootNode()), LinksOf(Main().GetRootNode()));
            EXPECT_EQ(AuthoredNodesText(scene.GetRootNode()), AuthoredNodesText(Main().GetRootNode()));
        }

        XmlDocument _config;
        NodeFileLoader _files;
        IntrusivePtr<SceneManager> _manager;
        Vector<String> _notes;
    };

    TEST_F(SceneNestedReferenceSaveTest, AnUnchangedSceneKeepsItsNestedReferencesAsWritten) {
        ASSERT_NO_FATAL_FAILURE(Load(kNestedSceneNodes));
        const String before = XmlText(_config.GetRoot().GetPugiNode());

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_EQ(XmlText(_config.GetRoot().GetPugiNode()), before);
        EXPECT_TRUE(_notes.empty());
        EXPECT_EQ(LinksOf(Main().GetRootNode()), "Outer@nodes/Outer(Middle@nodes/Middle(Leaf@nodes/Leaf() ) ) Holder@(Middle@nodes/Middle(Leaf@nodes/Leaf() ) ) ");
    }

    TEST_F(SceneNestedReferenceSaveTest, AnEditInsideANestedInstanceIsAPatchOfTheReferenceAroundIt) {
        ASSERT_NO_FATAL_FAILURE(Load(kNestedSceneNodes));
        Move("Outer/Middle", 20.0f);
        Move("Outer/Middle/Leaf", 30.0f);
        Move("Holder/Middle/Leaf", 40.0f);

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_TRUE(_notes.empty()) << (_notes.empty() ? "" : _notes[0].c_str());
        EXPECT_EQ(SavedNodeText("ref", "nodes/Outer"), R"(<node ref="nodes/Outer"><patch-set at-path="children[Middle].components[type=TransformComponent]" x="20"/>)"
                                                       R"(<patch-set at-path="children[Middle].children[Leaf].components[type=TransformComponent]" x="30"/></node>)");
        EXPECT_EQ(SavedNodeText("name", "Holder"), R"(<node name="Holder"><children><node ref="nodes/Middle"><components><component type="TransformComponent" x="2"/></components>)"
                                                   R"(<patch-set at-path="children[Leaf].components[type=TransformComponent]" x="40"/></node></children></node>)");
        ASSERT_NO_FATAL_FAILURE(ExpectReloadsAsLive());

        const String once = XmlText(_config.GetRoot().GetPugiNode());
        ASSERT_NO_FATAL_FAILURE(Save());
        EXPECT_EQ(XmlText(_config.GetRoot().GetPugiNode()), once);
    }

    TEST_F(SceneNestedReferenceSaveTest, AnotherNodeFileUnderOneNameIsARemoveAndAnAddOfAReference) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Outer"/><node ref="nodes/Middle"/>)"));
        At("Outer").RemoveChild(&At("Outer/Middle"));
        Drop("nodes/Leaf", "Outer").SetName("Middle"_intern);
        At("Middle").RemoveChild(&At("Middle/Leaf"));
        Drop("nodes/Middle", "Middle").SetName("Added"_intern);
        Move("Middle/Added/Leaf", 50.0f);

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_TRUE(_notes.empty()) << (_notes.empty() ? "" : _notes[0].c_str());
        EXPECT_EQ(SavedNodeText("ref", "nodes/Outer"),
                  R"(<node ref="nodes/Outer"><patch-remove at-path="children[Middle]"/><patch-add at-path="children[Middle]"><node ref="nodes/Leaf" name="Middle"/></patch-add></node>)");
        EXPECT_EQ(SavedNodeText("ref", "nodes/Middle"),
                  R"(<node ref="nodes/Middle"><patch-remove at-path="children[Leaf]"/><patch-add at-path="children[Added]">)"
                  R"(<node ref="nodes/Middle" name="Added"><patch-set at-path="children[Leaf].components[type=TransformComponent]" x="50"/></node></patch-add></node>)");
        ASSERT_NO_FATAL_FAILURE(ExpectReloadsAsLive());
    }

    /// The patches of the files are theirs: a stale one, and a reference that cannot be used, say nothing about the instance around them
    TEST_F(SceneNestedReferenceSaveTest, WhatANodeFileGetsWrongBelowItLeavesItsInstanceABareReference) {
        Node("Stale", NodeWith("Stale", R"(<node ref="nodes/Leaf"><patch-remove at-path="children[Gone]"/></node><node ref="nodes/Missing"/>)"));
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Stale"/>)"));

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_TRUE(_notes.empty()) << (_notes.empty() ? "" : _notes[0].c_str());
        EXPECT_EQ(XmlText(SavedNodes()), R"(<nodes><node ref="nodes/Stale"/></nodes>)");

        Move("Stale/Leaf", 60.0f);
        ASSERT_NO_FATAL_FAILURE(Save());
        EXPECT_TRUE(_notes.empty()) << (_notes.empty() ? "" : _notes[0].c_str());
        EXPECT_EQ(XmlText(SavedNodes()), R"(<nodes><node ref="nodes/Stale"><patch-set at-path="children[Leaf].components[type=TransformComponent]" x="60"/></node></nodes>)");
    }

    TEST_F(SceneNestedReferenceSaveTest, ANestedInstanceNoReferenceCanSayIsInlineWithANoteAndTheOneAroundItStays) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Outer"/>)"));
        SceneNode& leaf = At("Outer/Middle/Leaf");
        const IntrusivePtr<TransformComponent> transform = leaf.GetComponent<TransformComponent>();
        leaf.RemoveComponent("TransformComponent"_intern);
        leaf.AddComponent(transform);

        ASSERT_NO_FATAL_FAILURE(Save());

        ASSERT_EQ(_notes.size(), 1u);
        ExpectMentions(_notes[0], {"node 'Leaf': written inline", "order"});
        const pugi::xml_node outer = SavedNodes().child("node");
        EXPECT_STREQ(outer.attribute("ref").value(), "nodes/Outer");
        const pugi::xml_node added = outer.child("patch-add");
        EXPECT_STREQ(added.attribute("at-path").value(), "children[Middle].children[Leaf]");
        EXPECT_FALSE(added.child("node").attribute("ref"));
        leaf.SetSourceRef(PoolString{});
        ASSERT_NO_FATAL_FAILURE(ExpectReloadsAsLive());
    }

    TEST_F(SceneNestedReferenceSaveTest, AnInstanceBelowOneThatIsWrittenInlineKeepsItsReference) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Outer"/>)"));
        SceneNode& outer = At("Outer");
        const IntrusivePtr<TransformComponent> transform = outer.GetComponent<TransformComponent>();
        outer.RemoveComponent("TransformComponent"_intern);
        outer.AddComponent(transform);
        Move("Outer/Middle/Leaf", 70.0f);

        ASSERT_NO_FATAL_FAILURE(Save());

        ASSERT_EQ(_notes.size(), 1u);
        ExpectMentions(_notes[0], {"node 'Outer': written inline"});
        EXPECT_EQ(XmlText(SavedNodes().child("node").child("children")),
                  R"(<children><node ref="nodes/Middle" name="Middle"><patch-set at-path="children[Leaf].components[type=TransformComponent]" x="70"/></node></children>)");
        outer.SetSourceRef(PoolString{});
        ASSERT_NO_FATAL_FAILURE(ExpectReloadsAsLive());
    }

    TEST_F(SceneNestedReferenceSaveTest, ANestedReferenceOfTheSceneFileIsEditedWhereItStands) {
        ASSERT_NO_FATAL_FAILURE(LoadFile(kCommentedNestedNodes));
        const String loaded = XmlText(SavedNodes());
        ASSERT_NO_FATAL_FAILURE(Save());
        ASSERT_EQ(XmlText(SavedNodes()), loaded);

        // One override edited, one added, one taken away
        Resize("Holder/Middle/Leaf", 6.0f);
        Move("Holder/Middle/Leaf", 8.0f);
        MoveToY(Require(At("Holder/Middle").GetComponent<TransformComponent>()), 0.0f);
        // The same in the reference a patch adds, and in the one an added inline node holds
        Resize("Leaf/Added/Leaf", 6.0f);
        Move("Leaf/Added", 9.0f);
        Move("Leaf/Group/Leaf", 10.0f);

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_TRUE(_notes.empty()) << (_notes.empty() ? "" : _notes[0].c_str());
        EXPECT_EQ(XmlText(SavedNodes().find_child_by_attribute("node", "name", "Holder")),
                  R"(<node name="Holder"><children><!-- around --><node ref="nodes/Middle"><!-- inside --><!-- the leaf -->)"
                  R"(<patch-set at-path="children[Leaf].components[type=RectComponent]" width="6"/>)"
                  R"(<patch-set at-path="children[Leaf].components[type=TransformComponent]" x="8"/></node></children></node>)");
        EXPECT_EQ(XmlText(SavedNodes().find_child_by_attribute("node", "ref", "nodes/Leaf")),
                  R"(<node ref="nodes/Leaf"><patch-add at-path="children[Added]"><!-- added --><node ref="nodes/Middle" name="Added">)"
                  R"(<components><component type="TransformComponent" x="9"/></components><!-- inside the added -->)"
                  R"(<patch-set at-path="children[Leaf].components[type=RectComponent]" width="6"/></node></patch-add>)"
                  R"(<patch-add at-path="children[Group]"><node name="Group"><children><!-- in the group -->)"
                  R"(<node ref="nodes/Leaf"><components><component type="TransformComponent" x="10"/></components></node></children></node></patch-add></node>)");
        ASSERT_NO_FATAL_FAILURE(ExpectReloadsAsLive());
    }

    TEST_F(SceneNestedReferenceSaveTest, AnotherNodeFileUnderOneNameTakesThePlaceOfTheReferenceInTheFile) {
        ASSERT_NO_FATAL_FAILURE(LoadFile(kCommentedNestedNodes));
        At("Holder").RemoveChild(&At("Holder/Middle"));
        Drop("nodes/Leaf", "Holder").SetName("Middle"_intern);
        At("Leaf").RemoveChild(&At("Leaf/Added"));
        SceneNode& added = Drop("nodes/Outer", "Leaf");
        added.SetName("Added"_intern);
        ASSERT_TRUE(Main().MoveNode(added, &At("Leaf"), 0));

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_TRUE(_notes.empty()) << (_notes.empty() ? "" : _notes[0].c_str());
        EXPECT_EQ(XmlText(SavedNodes().find_child_by_attribute("node", "name", "Holder").child("children").child("node")), R"(<node ref="nodes/Leaf" name="Middle"/>)");
        EXPECT_EQ(XmlText(SavedNodes().find_child_by_attribute("node", "ref", "nodes/Leaf").child("patch-add").child("node")), R"(<node ref="nodes/Outer" name="Added"/>)");
        ASSERT_NO_FATAL_FAILURE(ExpectReloadsAsLive());
    }

    TEST_F(SceneNestedReferenceSaveTest, ADuplicateOfAnInstanceKeepsTheInstancesItHolds) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Outer"/>)"));
        Drop("nodes/Leaf", "Outer/Middle").SetName("Second"_intern);
        ASSERT_TRUE(Main().DuplicateNode(At("Outer")));

        ASSERT_NO_FATAL_FAILURE(Save());

        EXPECT_TRUE(_notes.empty()) << (_notes.empty() ? "" : _notes[0].c_str());
        EXPECT_EQ(LinksOf(At("Outer (copy)")), LinksOf(At("Outer")));
        const pugi::xml_node copy = SavedNodes().find_child_by_attribute("node", "name", "Outer (copy)");
        EXPECT_STREQ(copy.attribute("ref").value(), "nodes/Outer");
        EXPECT_STREQ(copy.child("patch-add").child("node").attribute("ref").value(), "nodes/Leaf");
        ASSERT_NO_FATAL_FAILURE(ExpectReloadsAsLive());
    }

}  // namespace BECore::Tests
