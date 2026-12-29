#include <BECore/Config/ContentVersion.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kHudNode = R"(<node name="Hud" layer="10"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="RectComponent" width="3" height="4"/>
  <component type="QuadRendererComponent"><color r="9" g="8" b="7" a="255"/></component>
</components></node>)";

        constexpr const char* kPlainNode = R"(<node name="B"><components>
  <component type="TransformComponent" x="5" y="6"/>
  <component type="RectComponent" width="7" height="8"/>
</components></node>)";

        pugi::xml_document Parse(const char* text) {
            pugi::xml_document doc;
            const pugi::xml_parse_result result = doc.load_string(text);
            EXPECT_TRUE(result) << result.description();
            return doc;
        }

        /// The names of the `<node>` elements of the scene `sceneName`, in order
        Vector<String> NodeNames(pugi::xml_node root, const char* sceneName) {
            Vector<String> names;
            for (pugi::xml_node scene : root.child("scenes").children("scene")) {
                if (StringView{scene.attribute("name").as_string()} != sceneName) {
                    continue;
                }
                for (pugi::xml_node node : scene.child("nodes").children("node")) {
                    names.emplace_back(node.attribute("name").as_string());
                }
            }
            return names;
        }

        /// A node file at the current content version, as the file-system loader wants it
        String CurrentNode(const char* name) {
            return Format("<node name=\"{}\" contentVersion=\"{}\"/>", name, kContentVersion);
        }

        /// The first `<node>` of the first scene
        pugi::xml_node FirstNode(const pugi::xml_document& doc) {
            return doc.document_element().child("scenes").child("scene").child("nodes").child("node");
        }

        /// The `<component type="..">` of a `<node>`
        pugi::xml_node ComponentOf(pugi::xml_node node, const char* type) {
            for (pugi::xml_node component : node.child("components").children("component")) {
                if (StringView{component.attribute("type").as_string()} == type) {
                    return component;
                }
            }
            return {};
        }

        pugi::xml_document ParseWithComments(const String& text) {
            pugi::xml_document doc;
            const pugi::xml_parse_result result = doc.load_string(text.c_str(), pugi::parse_full);
            EXPECT_TRUE(result) << result.description();
            return doc;
        }

        /// Takes every comment out of the subtree, so an expansion of a commented text can be compared with the plain one
        void RemoveComments(pugi::xml_node node) {
            for (pugi::xml_node child = node.first_child(); child;) {
                const pugi::xml_node next = child.next_sibling();
                if (child.type() == pugi::node_comment) {
                    node.remove_child(child);
                } else {
                    RemoveComments(child);
                }
                child = next;
            }
        }

        size_t Count(pugi::xml_node node, const char* childName) {
            return static_cast<size_t>(std::distance(node.children(childName).begin(), node.children(childName).end()));
        }

        /// References to `nodes/Hud` that are invalid, each for another reason (the file has no `Nothing` component)
        constexpr const char* kInvalidReferences[] = {
            R"(<node ref="nodes/Hud" foo="1"/>)",
            R"(<node ref="nodes/Hud"><children/></node>)",
            R"(<node ref="nodes/Hud"><components/><components/></node>)",
            R"(<node ref="nodes/Hud"><components><other/></components></node>)",
            R"(<node ref="nodes/Hud"><components><component x="1"/></components></node>)",
            R"(<node ref="nodes/Hud"><components><component type="" x="1"/></components></node>)",
            R"(<node ref="nodes/Hud"><components><component type="TransformComponent" x="1"/><component type="TransformComponent" y="1"/></components></node>)",
            R"(<node ref="nodes/Hud"><components><component type="Nothing" x="1"/></components></node>)",
            R"(<node ref="nodes/Hud" name="N"><components><component type="TransformComponent" x="1"/><component type="Nothing"/></components></node>)",
            R"(<node ref="nodes/Hud"><components><component type="QuadRendererComponent" color="1,2,3,4"><color r="1"/></component></components></node>)",
            R"(<node ref="nodes/Hud"><patch-move at-path="components"/></node>)",
            R"(<node ref="nodes/Hud"><components><patch-remove at-path="components"/></components></node>)",
            R"(<node ref="nodes/Hud" name="N"><components><component type="TransformComponent" x="1"/></components><patch-set at-path="components[type=RectComponent]"/></node>)",
            R"(<node ref="nodes/Hud"><components><component type="TransformComponent" x="1"><patch-set at-path="rotation[" w="1"/></component></components><patch-remove at-path="components[type=RectComponent]"/></node>)",
        };

        bool Mentions(const String& error, const char* part) {
            return StringView{error.c_str()}.find(part) != StringView::npos;
        }

    }  // namespace

    /// Node files in a temp folder, loaded through the directory loader; no engine services.
    class SceneNodeFilesTest : public ::testing::Test {
    protected:
        void SetUp() override {
            // One folder per test and per process (ctest runs the tests in parallel processes)
            _dir = TestTempDirectory("BagiSceneNodeFilesTest");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / "nodes" / "Hud.xml", kHudNode);
            WriteFile(_dir / "nodes" / "B.xml", kPlainNode);
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        /// Expands @p sceneXml (a SceneConfig text) against the folder
        NodeExpansion Expand(const String& sceneXml, pugi::xml_document& doc) {
            const pugi::xml_parse_result parsed = doc.load_string(sceneXml.c_str());
            EXPECT_TRUE(parsed) << parsed.description();
            return ExpandNodeReferences(doc.document_element(), MakeDirectoryNodeLoader(_dir));
        }

        /// An expansion that failed once: one error that names the scene and the reference
        void ExpectOneError(const NodeExpansion& result, const char* reference) {
            EXPECT_FALSE(result.Ok());
            EXPECT_EQ(result.expanded, 0u);
            ASSERT_EQ(result.errors.size(), 1u);
            EXPECT_TRUE(Mentions(result.errors[0], "'Main'")) << result.errors[0].c_str();
            EXPECT_TRUE(Mentions(result.errors[0], reference)) << result.errors[0].c_str();
        }

        Path _dir;
    };

    TEST(SceneNodeFilesRefTest, ValidReferences) {
        EXPECT_TRUE(IsValidNodeRef("a"));
        EXPECT_TRUE(IsValidNodeRef("nodes/MahjongHud"));
        EXPECT_TRUE(IsValidNodeRef("a-b_c/D1"));
        EXPECT_TRUE(IsValidNodeRef("a/b/c/d"));
    }

    TEST(SceneNodeFilesRefTest, InvalidReferences) {
        for (const char* ref : {"", "/", "/a", "a/", "a//b", "../a", "a/../b", "./a", "a/./b", "a\\b", "a.xml", "a b", "config/a.xml", "a:b"}) {
            EXPECT_FALSE(IsValidNodeRef(ref)) << "'" << ref << "'";
        }
    }

    TEST(SceneNodeFilesRefTest, APathGivesAReferenceOnlyWhenItStartsWithTheMountPoint) {
        EXPECT_EQ(NodeRefOfPath("config/nodes/Hud.xml"), "nodes/Hud");
        EXPECT_EQ(NodeRefOfPath("config/nodes/Hud.XML"), "nodes/Hud");
        // Under the mount point once `.` is folded, but a cut at a fixed offset would give the valid reference `g/nodes/Hud`
        EXPECT_EQ(NodeRefOfPath("./config/nodes/Hud.xml"), "");
    }

    TEST_F(SceneNodeFilesTest, ReferenceIsReplacedInPlace) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node name="A"/><node ref="nodes/Hud"/><node name="C"/>)"), doc);

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 1u);
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "Hud", "C"}));

        pugi::xml_node hud = doc.document_element().child("scenes").child("scene").child("nodes").child("node").next_sibling("node");
        EXPECT_STREQ(hud.attribute("layer").as_string(), "10");
        EXPECT_FALSE(hud.attribute("ref"));
        pugi::xml_node components = hud.child("components");
        ASSERT_TRUE(components);
        EXPECT_STREQ(components.first_child().attribute("type").as_string(), "TransformComponent");
        EXPECT_STREQ(components.first_child().next_sibling().attribute("width").as_string(), "3");
        EXPECT_STREQ(components.first_child().next_sibling().next_sibling().child("color").attribute("r").as_string(), "9");
    }

    TEST_F(SceneNodeFilesTest, ReferencesKeepTheOrderOfTheReferences) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/B"/><node name="A"/><node ref="nodes/Hud"/><node ref="nodes/B"/>)"), doc);

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 3u);
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"B", "A", "Hud", "B"}));
    }

    TEST_F(SceneNodeFilesTest, ReferencesInTwoScenes) {
        pugi::xml_document doc;
        const auto result = Expand(
            R"(<SceneManager><scenes>
  <scene type="Scene" name="One"><nodes><node ref="nodes/Hud"/><node name="X"/></nodes></scene>
  <scene type="Scene" name="Two"><nodes><node name="Y"/><node ref="nodes/B"/></nodes></scene>
</scenes></SceneManager>)",
            doc);

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 2u);
        EXPECT_EQ(NodeNames(doc.document_element(), "One"), (Vector<String>{"Hud", "X"}));
        EXPECT_EQ(NodeNames(doc.document_element(), "Two"), (Vector<String>{"Y", "B"}));
    }

    TEST_F(SceneNodeFilesTest, DocumentWithoutReferencesIsUnchanged) {
        const char* text = R"(<SceneManager><scenes>
  <scene type="Scene" name="Main" viewWidth="10" viewHeight="20"><nodes>
    <node name="A" layer="2"><components><component type="TransformComponent" x="1" y="2"/><component type="RectComponent" width="3" height="4"/></components></node>
    <node name="B"/>
  </nodes></scene>
</scenes></SceneManager>)";
        pugi::xml_document doc;
        ASSERT_TRUE(doc.load_string(text));
        const String before = XmlTextIndented(doc);

        const auto result = ExpandNodeReferences(doc.document_element(), MakeDirectoryNodeLoader(_dir));

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 0u);
        EXPECT_EQ(XmlTextIndented(doc), before);
    }

    TEST_F(SceneNodeFilesTest, ConfigWithoutScenesIsHarmless) {
        pugi::xml_document doc;
        ASSERT_TRUE(doc.load_string("<SceneManager/>"));
        const auto result = ExpandNodeReferences(doc.document_element(), MakeDirectoryNodeLoader(_dir));
        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 0u);

        // An empty node (no document element at all) is not a crash either
        EXPECT_TRUE(ExpandNodeReferences(pugi::xml_node{}, MakeDirectoryNodeLoader(_dir)).Ok());
    }

    TEST_F(SceneNodeFilesTest, MissingFileIsOneErrorAndTheNeighboursStay) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node name="A"/><node ref="nodes/Nothing"/><node name="C"/>)"), doc);

        ExpectOneError(result, "nodes/Nothing");
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "C"}));
    }

    TEST_F(SceneNodeFilesTest, DocumentElementThatIsNotANodeIsAnError) {
        WriteFile(_dir / "nodes" / "NotNode.xml", R"(<scene name="X"/>)");
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node name="A"/><node ref="nodes/NotNode"/><node name="C"/>)"), doc);

        ExpectOneError(result, "nodes/NotNode");
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "C"}));
    }

    TEST_F(SceneNodeFilesTest, NodeThatIsAReferenceItselfIsAnError) {
        WriteFile(_dir / "nodes" / "Nested.xml", R"(<node ref="nodes/B"/>)");
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node name="A"/><node ref="nodes/Nested"/><node name="C"/>)"), doc);

        ExpectOneError(result, "nodes/Nested");
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "C"}));
    }

    TEST_F(SceneNodeFilesTest, SelfReferenceCannotLoop) {
        WriteFile(_dir / "nodes" / "Self.xml", R"(<node ref="nodes/Self"/>)");
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Self"/>)"), doc);

        ExpectOneError(result, "nodes/Self");
        EXPECT_TRUE(NodeNames(doc.document_element(), "Main").empty());
    }

    TEST_F(SceneNodeFilesTest, FileThatDoesNotParseIsAnError) {
        WriteFile(_dir / "nodes" / "Broken.xml", "<node name=\"Broken\"><components></node>");
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node name="A"/><node ref="nodes/Broken"/><node name="C"/>)"), doc);

        ExpectOneError(result, "nodes/Broken");
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "C"}));
    }

    TEST_F(SceneNodeFilesTest, InvalidReferenceIsAnError) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node name="A"/><node ref="../nodes/B"/><node name="C"/>)"), doc);

        ExpectOneError(result, "../nodes/B");
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "C"}));
    }

    TEST_F(SceneNodeFilesTest, ReferenceWithAnUnsupportedAttributeIsAnError) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node name="A"/><node ref="nodes/B" foo="1"/><node name="C"/>)"), doc);

        ExpectOneError(result, "nodes/B");
        EXPECT_TRUE(Mentions(result.errors[0], "'foo'")) << result.errors[0].c_str();
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "C"}));
    }

    TEST_F(SceneNodeFilesTest, ReferenceWithAChildThatIsNotComponentsIsAnError) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node name="A"/><node ref="nodes/B"><children/></node><node name="C"/>)"), doc);

        ExpectOneError(result, "nodes/B");
        EXPECT_TRUE(Mentions(result.errors[0], "'children'")) << result.errors[0].c_str();
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "C"}));
    }

    TEST_F(SceneNodeFilesTest, ErrorsAndExpansionsAreCountedTogether) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Hud"/><node ref="nodes/Nothing"/><node ref="nodes/B"/><node ref="bad ref"/>)"), doc);

        EXPECT_FALSE(result.Ok());
        EXPECT_EQ(result.expanded, 2u);
        EXPECT_EQ(result.errors.size(), 2u);
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"Hud", "B"}));
    }

    TEST_F(SceneNodeFilesTest, CustomLoaderIsAsked) {
        Vector<String> asked;
        const NodeFileLoader loader = [&asked](StringView ref, pugi::xml_document& out, String& error) {
            asked.emplace_back(ref);
            if (ref == "known") {
                return static_cast<bool>(out.load_string(R"(<node name="Known"/>)"));
            }
            error = "unknown";
            return false;
        };
        pugi::xml_document doc = Parse(SceneConfigText(R"(<node ref="known"/><node ref="other"/>)").c_str());

        const auto result = ExpandNodeReferences(doc.document_element(), loader);

        EXPECT_EQ(asked.size(), 2u);
        EXPECT_EQ(result.expanded, 1u);
        ASSERT_EQ(result.errors.size(), 1u);
        EXPECT_TRUE(Mentions(result.errors[0], "unknown"));
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"Known"}));
    }

    TEST_F(SceneNodeFilesTest, AFileIsLoadedOncePerExpansionHoweverManyReferencesNameIt) {
        Vector<String> asked;
        const NodeFileLoader loader = [&asked](StringView ref, pugi::xml_document& out, String&) {
            asked.emplace_back(ref);
            return static_cast<bool>(out.load_string(kHudNode));
        };
        pugi::xml_document doc = Parse(SceneConfigText(R"(<node ref="nodes/Hud"/><node ref="nodes/Hud" name="Two"/><node ref="nodes/Hud" name="Three" layer="4"/>)").c_str());

        const auto result = ExpandNodeReferences(doc.document_element(), loader);

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 3u);
        EXPECT_EQ(asked, (Vector<String>{"nodes/Hud"}));
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"Hud", "Two", "Three"}));
    }

    TEST_F(SceneNodeFilesTest, AFileThatFailsToLoadIsReportedByEachReferenceAndAskedOnce) {
        int asked = 0;
        const NodeFileLoader loader = [&asked](StringView, pugi::xml_document&, String& error) {
            ++asked;
            error = "no such luck";
            return false;
        };
        pugi::xml_document doc = Parse(SceneConfigText(R"(<node ref="gone"/><node ref="gone"/><node name="Keep"/>)").c_str());

        const auto result = ExpandNodeReferences(doc.document_element(), loader);

        EXPECT_EQ(asked, 1);
        EXPECT_EQ(result.expanded, 0u);
        ASSERT_EQ(result.errors.size(), 2u);
        for (const String& error : result.errors) {
            EXPECT_TRUE(Mentions(error, "'Main'")) << error.c_str();
            EXPECT_TRUE(Mentions(error, "'gone'")) << error.c_str();
            EXPECT_TRUE(Mentions(error, "no such luck")) << error.c_str();
        }
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"Keep"}));
    }

    TEST_F(SceneNodeFilesTest, OverridesOfOneReferenceDoNotReachTheNextReferenceOfTheSameFile) {
        const NodeFileLoader loader = [](StringView, pugi::xml_document& out, String&) { return static_cast<bool>(out.load_string(kHudNode)); };
        pugi::xml_document doc = Parse(SceneConfigText(R"(<node ref="nodes/Hud" name="One"><components>
  <component type="TransformComponent" x="100"/></components></node><node ref="nodes/Hud"><components>
  <component type="Nothing"/></components></node><node ref="nodes/Hud"/>)")
                                           .c_str());

        const auto result = ExpandNodeReferences(doc.document_element(), loader);

        // The invalid override of the second drops that reference only; the third is the file as it is
        EXPECT_EQ(result.expanded, 2u);
        ASSERT_EQ(result.errors.size(), 1u);
        const pugi::xml_node first = FirstNode(doc);
        const pugi::xml_node third = first.next_sibling("node");
        EXPECT_STREQ(first.attribute("name").as_string(), "One");
        EXPECT_STREQ(ComponentOf(first, "TransformComponent").attribute("x").as_string(), "100");
        EXPECT_STREQ(third.attribute("name").as_string(), "Hud");
        EXPECT_STREQ(ComponentOf(third, "TransformComponent").attribute("x").as_string(), "1");
    }

    TEST_F(SceneNodeFilesTest, DirectoryLoaderResolvesASubFolder) {
        WriteFile(_dir / "deep" / "er" / "Leaf.xml", R"(<node name="Leaf"/>)");
        const NodeFileLoader loader = MakeDirectoryNodeLoader(_dir);

        pugi::xml_document out;
        String error;
        EXPECT_TRUE(loader("deep/er/Leaf", out, error)) << error.c_str();
        EXPECT_STREQ(out.document_element().attribute("name").as_string(), "Leaf");

        pugi::xml_document missing;
        EXPECT_FALSE(loader("deep/er/Nothing", missing, error));
        EXPECT_FALSE(error.empty());

        // An invalid reference is refused before any path is built
        error.clear();
        pugi::xml_document escaped;
        EXPECT_FALSE(loader("../Leaf", escaped, error));
        EXPECT_FALSE(error.empty());
    }

    TEST_F(SceneNodeFilesTest, FileSystemLoaderUsesTheContentLayers) {
        const auto engineRoot = _dir / "engineRoot";
        const auto appRoot = _dir / "appRoot";
        WriteFile(engineRoot / "config" / "nodes" / "Shared.xml", CurrentNode("FromEngine"));
        WriteFile(appRoot / "config" / "nodes" / "Shared.xml", CurrentNode("FromGame"));
        WriteFile(engineRoot / "config" / "nodes" / "Only.xml", CurrentNode("OnlyEngine"));

        FileSystem fs;
        fs.AddContentRoot(engineRoot);
        fs.AddContentRoot(appRoot);
        fs.Initialize();
        const NodeFileLoader loader = MakeFileSystemNodeLoader(fs);

        pugi::xml_document shared;
        pugi::xml_document only;
        String error;
        ASSERT_TRUE(loader("nodes/Shared", shared, error)) << error.c_str();
        ASSERT_TRUE(loader("nodes/Only", only, error)) << error.c_str();
        EXPECT_STREQ(shared.document_element().attribute("name").as_string(), "FromGame");
        EXPECT_STREQ(only.document_element().attribute("name").as_string(), "OnlyEngine");

        pugi::xml_document missing;
        EXPECT_FALSE(loader("nodes/Nothing", missing, error));
        EXPECT_FALSE(loader("../nodes/Only", missing, error));
    }

    TEST_F(SceneNodeFilesTest, LoadSceneDocumentExpandsNextToTheFile) {
        WriteFile(_dir / "SceneConfig.xml", SceneConfigText(R"(<node name="A"/><node ref="nodes/Hud"/><node ref="nodes/B"/>)"));

        pugi::xml_document doc;
        const auto result = LoadSceneDocument(_dir / "SceneConfig.xml", doc);

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 2u);
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "Hud", "B"}));
    }

    TEST_F(SceneNodeFilesTest, LoadSceneDocumentReportsABadReferenceAndKeepsTheScene) {
        WriteFile(_dir / "SceneConfig.xml", SceneConfigText(R"(<node name="A"/><node ref="nodes/Nothing"/>)"));

        pugi::xml_document doc;
        const auto result = LoadSceneDocument(_dir / "SceneConfig.xml", doc);

        ExpectOneError(result, "nodes/Nothing");
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A"}));
    }

    TEST_F(SceneNodeFilesTest, LoadSceneDocumentOfAMissingFileIsAnError) {
        pugi::xml_document doc;
        const auto result = LoadSceneDocument(_dir / "NoSuchSceneConfig.xml", doc);

        EXPECT_FALSE(result.Ok());
        EXPECT_EQ(result.errors.size(), 1u);
        EXPECT_FALSE(doc.document_element());
    }

    TEST_F(SceneNodeFilesTest, LoadSceneDocumentOfABrokenFileIsAnError) {
        WriteFile(_dir / "Broken.xml", "<SceneManager><scenes>");

        pugi::xml_document doc;
        const auto result = LoadSceneDocument(_dir / "Broken.xml", doc);

        EXPECT_FALSE(result.Ok());
        EXPECT_EQ(result.errors.size(), 1u);
        EXPECT_FALSE(doc.document_element());
    }

    TEST_F(SceneNodeFilesTest, ANodeFileAndASceneFileInANonAsciiFolderAreExpanded) {
        const auto folder = _dir / "caf\xC3\xA9";
        WriteFile(folder / "nodes" / "Hud.xml", kHudNode);
        WriteFile(folder / "Sc\xC3\xA8ne.xml", SceneConfigText(R"(<node name="A"/><node ref="nodes/Hud"/>)"));

        pugi::xml_document doc;
        const auto result = LoadSceneDocument(folder / "Sc\xC3\xA8ne.xml", doc);

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "Hud"}));
    }

    TEST_F(SceneNodeFilesTest, ASceneFileThatIsAFolderCannotBeRead) {
        pugi::xml_document doc;
        const auto result = LoadSceneDocument(_dir / "nodes", doc);

        EXPECT_FALSE(result.Ok());
        ASSERT_EQ(result.errors.size(), 1u);
        EXPECT_TRUE(Mentions(result.errors[0], "cannot be read")) << result.errors[0].c_str();
    }

    TEST_F(SceneNodeFilesTest, AnXmlAndABinOfOneReferenceInOneLayerAreRefusedWithBothNames) {
        const auto root = _dir / "root";
        WriteFile(root / "config" / "nodes" / "Twice.xml", CurrentNode("Twice"));
        WriteFile(root / "config" / "nodes" / "Twice.bin", "not read: the refusal comes first");
        FileSystem fs;
        fs.AddContentRoot(root);
        fs.Initialize();

        pugi::xml_document doc;
        String error;
        EXPECT_FALSE(MakeFileSystemNodeLoader(fs)("nodes/Twice", doc, error));
        EXPECT_TRUE(Mentions(error, "Twice.xml")) << error.c_str();
        EXPECT_TRUE(Mentions(error, "Twice.bin")) << error.c_str();
        EXPECT_TRUE(Mentions(error, "keep one")) << error.c_str();
    }

    // ---- content version --------------------------------------------------------------------------------------------------

    /// The file-system loader checks the content version of the node file it reads: the reason names the file and the versions
    TEST_F(SceneNodeFilesTest, FileSystemLoaderRefusesAnOlderAndANewerNodeFile) {
        ASSERT_GT(kContentVersion, 0u);
        const auto root = _dir / "root";
        WriteFile(root / "config" / "nodes" / "Old.xml", Format("<node name=\"Old\" contentVersion=\"{}\"/>", kContentVersion - 1));
        WriteFile(root / "config" / "nodes" / "New.xml", Format("<node name=\"New\" contentVersion=\"{}\"/>", kContentVersion + 1));
        WriteFile(root / "config" / "nodes" / "Bad.xml", R"(<node name="Bad" contentVersion="two"/>)");
        WriteFile(root / "config" / "nodes" / "Now.xml", CurrentNode("Now"));
        FileSystem fs;
        fs.AddContentRoot(root);
        fs.Initialize();
        const NodeFileLoader loader = MakeFileSystemNodeLoader(fs);

        pugi::xml_document doc;
        String error;
        EXPECT_FALSE(loader("nodes/Old", doc, error));
        EXPECT_TRUE(Mentions(error, "config/nodes/Old.xml: content version")) << error.c_str();
        EXPECT_TRUE(Mentions(error, "migrate.py")) << error.c_str();
        error.clear();
        EXPECT_FALSE(loader("nodes/New", doc, error));
        EXPECT_TRUE(Mentions(error, "newer than this engine reads")) << error.c_str();
        error.clear();
        EXPECT_FALSE(loader("nodes/Bad", doc, error));
        EXPECT_TRUE(Mentions(error, "is not a whole number")) << error.c_str();
        error.clear();
        EXPECT_TRUE(loader("nodes/Now", doc, error)) << error.c_str();
    }

    TEST_F(SceneNodeFilesTest, AnOlderNodeFileIsADroppedReferenceInTheExpansion) {
        ASSERT_GT(kContentVersion, 0u);
        const auto root = _dir / "root";
        WriteFile(root / "config" / "nodes" / "Old.xml", Format("<node name=\"Old\" contentVersion=\"{}\"/>", kContentVersion - 1));
        WriteFile(root / "config" / "nodes" / "Now.xml", CurrentNode("Now"));
        FileSystem fs;
        fs.AddContentRoot(root);
        fs.Initialize();

        pugi::xml_document doc;
        ASSERT_TRUE(doc.load_string(SceneConfigText(R"(<node ref="nodes/Now"/><node ref="nodes/Old"/><node name="Inline"/>)").c_str()));
        const NodeExpansion result = ExpandNodeReferences(doc.document_element(), MakeFileSystemNodeLoader(fs));

        EXPECT_EQ(result.expanded, 1u);
        ASSERT_EQ(result.errors.size(), 1u);
        EXPECT_TRUE(Mentions(result.errors[0], "'Main'")) << result.errors[0].c_str();
        EXPECT_TRUE(Mentions(result.errors[0], "nodes/Old")) << result.errors[0].c_str();
        EXPECT_TRUE(Mentions(result.errors[0], "content version")) << result.errors[0].c_str();
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"Now", "Inline"}));
    }

    TEST_F(SceneNodeFilesTest, DirectoryLoaderReadsAnyVersion) {
        WriteFile(_dir / "nodes" / "Zero.xml", R"(<node name="Zero" contentVersion="0"/>)");
        WriteFile(_dir / "nodes" / "Far.xml", R"(<node name="Far" contentVersion="999"/>)");
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Zero"/><node ref="nodes/Far"/>)"), doc);

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"Zero", "Far"}));
    }

    TEST_F(SceneNodeFilesTest, TheExpandedCopyHasNoContentVersion) {
        WriteFile(_dir / "nodes" / "Stamped.xml", Format("<node name=\"Stamped\" layer=\"3\" contentVersion=\"{}\"/>", kContentVersion));
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Stamped"/>)"), doc);

        ASSERT_TRUE(result.Ok());
        const pugi::xml_node node = doc.document_element().child("scenes").child("scene").child("nodes").child("node");
        EXPECT_STREQ(node.attribute("name").as_string(), "Stamped");
        EXPECT_STREQ(node.attribute("layer").as_string(), "3");
        EXPECT_FALSE(node.attribute("contentVersion"));
    }

    // ---- overrides ---------------------------------------------------------------------------------------------------------

    TEST_F(SceneNodeFilesTest, NameAndLayerOverrideTheNodes) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Hud" name="Left" layer="3"/><node ref="nodes/B" layer="5"/>)"), doc);

        ASSERT_TRUE(result.Ok()) << (result.errors.empty() ? "" : result.errors[0].c_str());
        EXPECT_EQ(result.expanded, 2u);
        const pugi::xml_node hud = FirstNode(doc);
        EXPECT_STREQ(hud.attribute("name").as_string(), "Left");
        EXPECT_STREQ(hud.attribute("layer").as_string(), "3");
        EXPECT_FALSE(hud.attribute("ref"));
        // A node file without a layer gets one
        const pugi::xml_node plain = hud.next_sibling("node");
        EXPECT_STREQ(plain.attribute("name").as_string(), "B");
        EXPECT_STREQ(plain.attribute("layer").as_string(), "5");
    }

    TEST_F(SceneNodeFilesTest, NameOnlyKeepsTheLayerOfTheFile) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Hud" name="Left"/>)"), doc);

        ASSERT_TRUE(result.Ok());
        EXPECT_STREQ(FirstNode(doc).attribute("name").as_string(), "Left");
        EXPECT_STREQ(FirstNode(doc).attribute("layer").as_string(), "10");
    }

    TEST_F(SceneNodeFilesTest, ComponentAttributeOverrideChangesOneValueAndAddsNewOnes) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Hud"><components>
  <component type="TransformComponent" x="40" scaleX="2"/>
</components></node>)"),
                                   doc);

        ASSERT_TRUE(result.Ok());
        const pugi::xml_node transform = ComponentOf(FirstNode(doc), "TransformComponent");
        EXPECT_STREQ(transform.attribute("x").as_string(), "40");
        EXPECT_STREQ(transform.attribute("y").as_string(), "2");
        EXPECT_STREQ(transform.attribute("scaleX").as_string(), "2");
        EXPECT_STREQ(transform.attribute("type").as_string(), "TransformComponent");
        const pugi::xml_node rect = ComponentOf(FirstNode(doc), "RectComponent");
        EXPECT_STREQ(rect.attribute("width").as_string(), "3");
        EXPECT_STREQ(rect.attribute("height").as_string(), "4");
    }

    TEST_F(SceneNodeFilesTest, ChildElementOverrideReplacesTheFilesElementWhole) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Hud"><components>
  <component type="QuadRendererComponent"><color r="10" g="20"/></component>
</components></node>)"),
                                   doc);

        ASSERT_TRUE(result.Ok());
        const pugi::xml_node quad = ComponentOf(FirstNode(doc), "QuadRendererComponent");
        EXPECT_EQ(Count(quad, "color"), 1u);
        const pugi::xml_node color = quad.child("color");
        EXPECT_STREQ(color.attribute("r").as_string(), "10");
        EXPECT_STREQ(color.attribute("g").as_string(), "20");
        EXPECT_FALSE(color.attribute("b"));
        EXPECT_FALSE(color.attribute("a"));
    }

    /// A field is overridden whole in either spelling: exactly one `color` is left, in the spelling of the override
    TEST_F(SceneNodeFilesTest, AFieldIsReplacedWholeInEitherSpelling) {
        WriteFile(_dir / "nodes" / "AsAttribute.xml", R"(<node name="N"><components>
  <component type="QuadRendererComponent" color="1,2,3,4" other="x"/>
</components></node>)");
        pugi::xml_document doc;
        ASSERT_TRUE(Expand(SceneConfigText(R"(<node ref="nodes/AsAttribute"><components>
  <component type="QuadRendererComponent"><color r="9" g="8"/></component>
</components></node><node ref="nodes/Hud"><components>
  <component type="QuadRendererComponent" color="5,6,7,8"/>
</components></node>)"),
                           doc)
                        .Ok());

        // An element over a file's attribute
        const pugi::xml_node first = ComponentOf(FirstNode(doc), "QuadRendererComponent");
        EXPECT_FALSE(first.attribute("color"));
        EXPECT_EQ(Count(first, "color"), 1u);
        EXPECT_STREQ(first.child("color").attribute("r").as_string(), "9");
        EXPECT_STREQ(first.attribute("other").as_string(), "x");

        // An attribute over a file's element
        const pugi::xml_node second = ComponentOf(FirstNode(doc).next_sibling("node"), "QuadRendererComponent");
        EXPECT_STREQ(second.attribute("color").as_string(), "5,6,7,8");
        EXPECT_EQ(Count(second, "color"), 0u);
    }

    TEST_F(SceneNodeFilesTest, ElementOverrideKeepsThePlaceOfTheFilesElementAndAppendsAMissingOne) {
        WriteFile(_dir / "nodes" / "Canvas.xml", R"(<node name="Menu"><components>
  <component type="UICanvasComponent" scale="1">
    <before/>
    <elements><element name="Play"/><element name="Quit"/></elements>
    <after/>
  </component>
</components></node>)");
        pugi::xml_document doc;
        ASSERT_TRUE(Expand(SceneConfigText(R"(<node ref="nodes/Canvas"><components>
  <component type="UICanvasComponent"><elements><element name="Only"/></elements><extra v="1"/></component>
</components></node>)"),
                           doc)
                        .Ok());

        const pugi::xml_node canvas = ComponentOf(FirstNode(doc), "UICanvasComponent");
        // The whole list is replaced, not merged by name
        ASSERT_EQ(Count(canvas.child("elements"), "element"), 1u);
        EXPECT_STREQ(canvas.child("elements").child("element").attribute("name").as_string(), "Only");
        EXPECT_STREQ(canvas.attribute("scale").as_string(), "1");
        // Same position: between `before` and `after`; the new one is appended
        EXPECT_STREQ(canvas.first_child().name(), "before");
        EXPECT_STREQ(canvas.first_child().next_sibling().name(), "elements");
        EXPECT_STREQ(canvas.first_child().next_sibling().next_sibling().name(), "after");
        EXPECT_STREQ(canvas.last_child().name(), "extra");
    }

    TEST_F(SceneNodeFilesTest, InstancesOfOneFileDoNotInfluenceEachOther) {
        const String before = ReadFile(_dir / "nodes" / "Hud.xml");
        pugi::xml_document doc;
        ASSERT_TRUE(Expand(SceneConfigText(R"(<node ref="nodes/Hud" name="One"><components>
  <component type="TransformComponent" x="100"/>
</components></node><node ref="nodes/Hud" name="Two" layer="4"><components>
  <component type="TransformComponent" y="200"/><component type="QuadRendererComponent"><color r="1"/></component>
</components></node><node ref="nodes/Hud"/>)"),
                           doc)
                        .Ok());

        const pugi::xml_node one = FirstNode(doc);
        const pugi::xml_node two = one.next_sibling("node");
        const pugi::xml_node three = two.next_sibling("node");
        EXPECT_STREQ(ComponentOf(one, "TransformComponent").attribute("x").as_string(), "100");
        EXPECT_STREQ(ComponentOf(one, "TransformComponent").attribute("y").as_string(), "2");
        EXPECT_STREQ(one.attribute("layer").as_string(), "10");
        EXPECT_STREQ(ComponentOf(two, "TransformComponent").attribute("x").as_string(), "1");
        EXPECT_STREQ(ComponentOf(two, "TransformComponent").attribute("y").as_string(), "200");
        EXPECT_STREQ(two.attribute("layer").as_string(), "4");
        EXPECT_STREQ(ComponentOf(one, "QuadRendererComponent").child("color").attribute("r").as_string(), "9");
        // The third is the file as it is
        pugi::xml_document plain;
        ASSERT_TRUE(plain.load_string(kHudNode));
        EXPECT_EQ(XmlTextIndented(three), XmlTextIndented(plain.document_element()));
        EXPECT_EQ(ReadFile(_dir / "nodes" / "Hud.xml"), before);
    }

    TEST_F(SceneNodeFilesTest, OverridesOfTwoComponentsOfOneReferenceAndTheRestIsTheFiles) {
        pugi::xml_document doc;
        ASSERT_TRUE(Expand(SceneConfigText(R"(<node name="A"/><node ref="nodes/Hud" name="H"><components>
  <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="4"/></component>
  <component type="RectComponent" width="30"/>
</components></node><node name="C"/>)"),
                           doc)
                        .Ok());

        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "H", "C"}));
        const pugi::xml_node hud = FirstNode(doc).next_sibling("node");
        EXPECT_STREQ(ComponentOf(hud, "RectComponent").attribute("width").as_string(), "30");
        EXPECT_STREQ(ComponentOf(hud, "QuadRendererComponent").child("color").attribute("a").as_string(), "4");
        // The order of the components is the file's, not the reference's
        EXPECT_STREQ(hud.child("components").first_child().attribute("type").as_string(), "TransformComponent");

        // A node of the file that is not overridden is saved as the file has it
        WriteFile(_dir / "nodes" / "Two.xml", R"(<node name="T"><components><component type="TransformComponent" x="1"/><component type="QuadRendererComponent" size="3"/></components></node>)");
        pugi::xml_document second;
        ASSERT_TRUE(Expand(SceneConfigText(R"(<node ref="nodes/Two"><components><component type="TransformComponent" x="9"/></components></node>)"), second).Ok());
        pugi::xml_document file;
        ASSERT_TRUE(file.load_file((_dir / "nodes" / "Two.xml").CStr()));
        EXPECT_EQ(XmlTextIndented(ComponentOf(FirstNode(second), "QuadRendererComponent")), XmlTextIndented(ComponentOf(file.document_element(), "QuadRendererComponent")));
    }

    TEST_F(SceneNodeFilesTest, EmptyComponentsAndNoAttributesIsAPlainReference) {
        pugi::xml_document plain;
        ASSERT_TRUE(Expand(SceneConfigText(R"(<node ref="nodes/Hud"/>)"), plain).Ok());
        pugi::xml_document empty;
        ASSERT_TRUE(Expand(SceneConfigText(R"(<node ref="nodes/Hud"><components/></node>)"), empty).Ok());
        pugi::xml_document commented;
        ASSERT_TRUE(Expand(SceneConfigText(R"(<node ref="nodes/Hud"> text <!-- a comment --><components> <!-- c --> </components></node>)"), commented).Ok());

        EXPECT_EQ(XmlTextIndented(FirstNode(empty)), XmlTextIndented(FirstNode(plain)));
        EXPECT_EQ(XmlTextIndented(FirstNode(commented)), XmlTextIndented(FirstNode(plain)));
    }

    /// Every way an override is invalid: one error naming the scene and the reference, the reference dropped, the neighbours kept
    TEST_F(SceneNodeFilesTest, AnInvalidOverrideDropsTheWholeReference) {
        for (const char* reference : kInvalidReferences) {
            SCOPED_TRACE(reference);
            pugi::xml_document doc;
            const auto result = Expand(SceneConfigText(Format(R"(<node name="A"/>{}<node name="C"/>)", reference)), doc);

            ExpectOneError(result, "nodes/Hud");
            EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "C"}));
        }
    }

    TEST_F(SceneNodeFilesTest, AnUnknownComponentNamesTheTypeAndAppliesNothingBeforeIt) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Hud"><components>
  <component type="TransformComponent" x="99"/>
  <component type="NoSuchComponent" x="1"/>
</components></node>)"),
                                   doc);

        ExpectOneError(result, "nodes/Hud");
        EXPECT_TRUE(Mentions(result.errors[0], "no component 'NoSuchComponent'")) << result.errors[0].c_str();
        EXPECT_TRUE(NodeNames(doc.document_element(), "Main").empty());
    }

    TEST_F(SceneNodeFilesTest, ApplyNodeOverridesMergesIntoTheNode) {
        pugi::xml_document file = Parse(kHudNode);
        pugi::xml_document reference = Parse(R"(<node ref="nodes/Hud" name="Right" layer="2"><components>
  <component type="TransformComponent" x="7"/>
</components></node>)");
        String error;

        ASSERT_TRUE(ApplyNodeOverrides(file.document_element(), reference.document_element(), error)) << error.c_str();

        EXPECT_TRUE(error.empty());
        EXPECT_STREQ(file.document_element().attribute("name").as_string(), "Right");
        EXPECT_STREQ(file.document_element().attribute("layer").as_string(), "2");
        EXPECT_STREQ(ComponentOf(file.document_element(), "TransformComponent").attribute("x").as_string(), "7");
        EXPECT_STREQ(reference.document_element().attribute("ref").as_string(), "nodes/Hud");
    }

    /// False and the node as it was, for every invalid reference, also when a valid component comes before the bad one
    TEST_F(SceneNodeFilesTest, ApplyNodeOverridesLeavesTheNodeUntouchedOnAnError) {
        for (const char* text : kInvalidReferences) {
            SCOPED_TRACE(text);
            pugi::xml_document file = Parse(kHudNode);
            const String before = XmlTextIndented(file);
            pugi::xml_document reference = Parse(text);
            String error;

            EXPECT_FALSE(ApplyNodeOverrides(file.document_element(), reference.document_element(), error));
            EXPECT_FALSE(error.empty());
            EXPECT_EQ(XmlTextIndented(file), before);
        }

        pugi::xml_document file = Parse(kHudNode);
        const String before = XmlTextIndented(file);
        pugi::xml_document reference = Parse(R"(<node ref="nodes/Hud" name="Late" layer="1"><components>
  <component type="TransformComponent" x="99"/><component type="Nothing"/>
</components></node>)");
        String error;
        EXPECT_FALSE(ApplyNodeOverrides(file.document_element(), reference.document_element(), error));
        EXPECT_EQ(XmlTextIndented(file), before);
    }

    TEST_F(SceneNodeFilesTest, NodeFileWithoutComponentsHasNoComponentToOverride) {
        pugi::xml_document file = Parse(R"(<node name="Bare"/>)");
        pugi::xml_document reference = Parse(R"(<node ref="x"><components><component type="TransformComponent" x="1"/></components></node>)");
        String error;

        EXPECT_FALSE(ApplyNodeOverrides(file.document_element(), reference.document_element(), error));
        EXPECT_TRUE(Mentions(error, "no component 'TransformComponent'")) << error.c_str();
    }

    // ---- one reference (ExpandNodeReference) and the source mark ------------------------------------------------------------

    TEST_F(SceneNodeFilesTest, ExpandNodeReferenceGivesTheFilesNode) {
        pugi::xml_document reference = Parse(R"(<node ref="nodes/Hud"/>)");
        pugi::xml_document out;
        String error;

        ASSERT_TRUE(ExpandNodeReference(reference.document_element(), MakeDirectoryNodeLoader(_dir), false, out, error)) << error.c_str();

        EXPECT_TRUE(error.empty());
        pugi::xml_document file = Parse(kHudNode);
        EXPECT_EQ(XmlTextIndented(out.document_element()), XmlTextIndented(file.document_element()));
        EXPECT_STREQ(reference.document_element().attribute("ref").as_string(), "nodes/Hud");
    }

    /// The single form gives what the scene expansion puts in the place of the same reference
    TEST_F(SceneNodeFilesTest, ExpandNodeReferenceEqualsTheSceneExpansion) {
        constexpr const char* kReference = R"(<node ref="nodes/Hud" name="Left" layer="3"><components>
  <component type="TransformComponent" x="40"/>
  <component type="QuadRendererComponent"><color r="1" g="2"/></component>
</components></node>)";
        pugi::xml_document scene;
        ASSERT_TRUE(Expand(SceneConfigText(kReference), scene).Ok());

        pugi::xml_document reference = Parse(kReference);
        pugi::xml_document out;
        String error;
        ASSERT_TRUE(ExpandNodeReference(reference.document_element(), MakeDirectoryNodeLoader(_dir), false, out, error)) << error.c_str();

        EXPECT_EQ(XmlTextIndented(out.document_element()), XmlTextIndented(FirstNode(scene)));
        EXPECT_STREQ(out.document_element().attribute("name").as_string(), "Left");
        EXPECT_STREQ(out.document_element().attribute("layer").as_string(), "3");
    }

    TEST_F(SceneNodeFilesTest, ExpandNodeReferenceErrorsLeaveOutEmptyAndGiveTheReason) {
        pugi::xml_document missing = Parse(R"(<node ref="nodes/Nothing"/>)");
        pugi::xml_document invalidRef = Parse(R"(<node ref="../nodes/B"/>)");
        pugi::xml_document noRef = Parse(R"(<node name="A"/>)");
        for (pugi::xml_document* reference : {&missing, &invalidRef, &noRef}) {
            pugi::xml_document out;
            out.append_child("stale");
            String error;
            EXPECT_FALSE(ExpandNodeReference(reference->document_element(), MakeDirectoryNodeLoader(_dir), true, out, error));
            EXPECT_FALSE(error.empty());
            EXPECT_FALSE(out.document_element());
        }

        for (const char* text : kInvalidReferences) {
            SCOPED_TRACE(text);
            pugi::xml_document reference = Parse(text);
            pugi::xml_document out;
            String error;
            EXPECT_FALSE(ExpandNodeReference(reference.document_element(), MakeDirectoryNodeLoader(_dir), false, out, error));
            EXPECT_FALSE(error.empty());
            EXPECT_FALSE(out.document_element());
        }
    }

    TEST_F(SceneNodeFilesTest, ExpandNodeReferenceReportsTheLoadersReason) {
        const NodeFileLoader loader = [](StringView, pugi::xml_document&, String& error) {
            error = "the loader says no";
            return false;
        };
        pugi::xml_document reference = Parse(R"(<node ref="nodes/Hud"/>)");
        pugi::xml_document out;
        String error;

        EXPECT_FALSE(ExpandNodeReference(reference.document_element(), loader, false, out, error));
        EXPECT_TRUE(Mentions(error, "the loader says no")) << error.c_str();
    }

    TEST_F(SceneNodeFilesTest, MarkSourceSetsOnlyTheSourceRefOnTheCopy) {
        WriteFile(_dir / "nodes" / "Stamped.xml",
                  Format("<node name=\"Stamped\" layer=\"3\" contentVersion=\"{}\"><components><component type=\"TransformComponent\" x=\"1\"/></components></node>", kContentVersion));
        pugi::xml_document reference = Parse(R"(<node ref="nodes/Stamped" name="Own"><components><component type="TransformComponent" x="9"/></components></node>)");
        pugi::xml_document plain;
        pugi::xml_document marked;
        String error;
        ASSERT_TRUE(ExpandNodeReference(reference.document_element(), MakeDirectoryNodeLoader(_dir), false, plain, error)) << error.c_str();
        ASSERT_TRUE(ExpandNodeReference(reference.document_element(), MakeDirectoryNodeLoader(_dir), true, marked, error)) << error.c_str();

        EXPECT_FALSE(plain.document_element().attribute(kNodeSourceAttribute.data()));
        EXPECT_STREQ(marked.document_element().attribute(kNodeSourceAttribute.data()).as_string(), "nodes/Stamped");
        EXPECT_FALSE(marked.document_element().attribute("contentVersion"));
        // Nothing else differs: the mark removed, the two copies are the same text
        marked.document_element().remove_attribute(kNodeSourceAttribute.data());
        EXPECT_EQ(XmlTextIndented(marked.document_element()), XmlTextIndented(plain.document_element()));
    }

    TEST_F(SceneNodeFilesTest, ExpandNodeReferencesWithoutTheFlagLeavesNoSourceRef) {
        pugi::xml_document doc;
        ASSERT_TRUE(Expand(SceneConfigText(R"(<node ref="nodes/Hud"/><node name="Own"/><node ref="nodes/B" name="X"/>)"), doc).Ok());

        for (pugi::xml_node node : doc.document_element().child("scenes").child("scene").child("nodes").children("node")) {
            EXPECT_FALSE(node.attribute(kNodeSourceAttribute.data())) << node.attribute("name").as_string();
        }
    }

    TEST_F(SceneNodeFilesTest, ExpandNodeReferencesWithTheFlagMarksTheExpandedNodesOnly) {
        const String hudBefore = ReadFile(_dir / "nodes" / "Hud.xml");
        pugi::xml_document doc;
        ASSERT_TRUE(doc.load_string(SceneConfigText(R"(<node ref="nodes/Hud"/><node name="Own"/><node ref="nodes/B" name="X"/>)").c_str()));

        const auto result = ExpandNodeReferences(doc.document_element(), MakeDirectoryNodeLoader(_dir), true);

        ASSERT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 2u);
        const pugi::xml_node hud = FirstNode(doc);
        const pugi::xml_node own = hud.next_sibling("node");
        const pugi::xml_node second = own.next_sibling("node");
        EXPECT_STREQ(hud.attribute(kNodeSourceAttribute.data()).as_string(), "nodes/Hud");
        EXPECT_FALSE(own.attribute(kNodeSourceAttribute.data()));
        EXPECT_STREQ(second.attribute(kNodeSourceAttribute.data()).as_string(), "nodes/B");
        EXPECT_STREQ(second.attribute("name").as_string(), "X");
        EXPECT_EQ(ReadFile(_dir / "nodes" / "Hud.xml"), hudBefore);
    }

    TEST_F(SceneNodeFilesTest, LoadSceneDocumentAppliesOverridesNextToTheFile) {
        WriteFile(_dir / "SceneConfig.xml", SceneConfigText(R"(<node name="A"/><node ref="nodes/Hud" name="Left" layer="1"><components>
  <component type="TransformComponent" x="40"/>
</components></node><node ref="nodes/Hud" name="Right"/>)"));

        pugi::xml_document doc;
        const auto result = LoadSceneDocument(_dir / "SceneConfig.xml", doc);

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 2u);
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "Left", "Right"}));
        const pugi::xml_node left = FirstNode(doc).next_sibling("node");
        EXPECT_STREQ(left.attribute("layer").as_string(), "1");
        EXPECT_STREQ(ComponentOf(left, "TransformComponent").attribute("x").as_string(), "40");
        EXPECT_STREQ(ComponentOf(left.next_sibling("node"), "TransformComponent").attribute("x").as_string(), "1");
    }

    TEST_F(SceneNodeFilesTest, CommentsBetweenAndAroundTheNodesAreNoNodes) {
        pugi::xml_document doc = ParseWithComments(SceneConfigText(R"(<!-- first --><node name="A"/><!-- between --><node ref="nodes/Hud"/><!-- between --><node name="C"/><!-- last -->)"));

        const auto result = ExpandNodeReferences(doc.document_element(), MakeDirectoryNodeLoader(_dir));

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 1u);
        EXPECT_EQ(NodeNames(doc.document_element(), "Main"), (Vector<String>{"A", "Hud", "C"}));
    }

    TEST_F(SceneNodeFilesTest, CommentsInAReferenceAndItsComponentsChangeNothing) {
        const String commented = SceneConfigText(
            R"(<node ref="nodes/Hud" name="X"><!-- why --><components><!-- first --><component type="TransformComponent" x="40"><!-- inside --></component>)"
            R"(<!-- between --><component type="QuadRendererComponent"><!-- field --><color r="1" g="2" b="3" a="4"/><!-- after --></component><!-- last --></components><!-- end --></node>)");
        const String plain = SceneConfigText(R"(<node ref="nodes/Hud" name="X"><components><component type="TransformComponent" x="40"></component>)"
                                             R"(<component type="QuadRendererComponent"><color r="1" g="2" b="3" a="4"/></component></components></node>)");
        pugi::xml_document withComments = ParseWithComments(commented);
        pugi::xml_document without = ParseWithComments(plain);

        const auto commentedResult = ExpandNodeReferences(withComments.document_element(), MakeDirectoryNodeLoader(_dir));
        const auto plainResult = ExpandNodeReferences(without.document_element(), MakeDirectoryNodeLoader(_dir));

        EXPECT_TRUE(commentedResult.Ok()) << (commentedResult.errors.empty() ? "" : commentedResult.errors[0].c_str());
        EXPECT_TRUE(plainResult.Ok());
        RemoveComments(withComments);
        EXPECT_EQ(XmlTextIndented(withComments), XmlTextIndented(without));
    }

    TEST_F(SceneNodeFilesTest, ACommentInANodeFileIsNoComponentToOverride) {
        const NodeFileLoader loader = [](StringView, pugi::xml_document& out, String&) {
            return static_cast<bool>(
                out.load_string(R"(<node name="Hud"><!-- file --><components><!-- c --><component type="TransformComponent" x="1"><!-- f --></component></components></node>)", pugi::parse_full));
        };
        pugi::xml_document doc = ParseWithComments(SceneConfigText(R"(<node ref="nodes/Hud"><components><component type="TransformComponent" x="9"/></components></node>)"));

        const auto result = ExpandNodeReferences(doc.document_element(), loader);

        EXPECT_TRUE(result.Ok());
        const pugi::xml_node hud = FirstNode(doc);
        EXPECT_STREQ(hud.attribute("name").as_string(), "Hud");
        EXPECT_STREQ(ComponentOf(hud, "TransformComponent").attribute("x").as_string(), "9");
    }

    TEST_F(SceneNodeFilesTest, ThePatchesOfTheReferenceApplyAfterTheComponentOverridesWhateverTheDocumentOrder) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Hud">
  <patch-set at-path="components[type=QuadRendererComponent].color" b="70"/>
  <components><component type="QuadRendererComponent"><color r="50" g="50" b="50" a="255"/><patch-set at-path="color" g="60" b="60"/></component></components>
</node>)"),
                                   doc);

        ASSERT_TRUE(result.Ok()) << result.errors[0].c_str();
        EXPECT_TRUE(result.warnings.empty());
        const pugi::xml_node quad = ComponentOf(FirstNode(doc), "QuadRendererComponent");
        EXPECT_STREQ(quad.child("color").attribute("r").as_string(), "50");
        EXPECT_STREQ(quad.child("color").attribute("g").as_string(), "60");
        EXPECT_STREQ(quad.child("color").attribute("b").as_string(), "70");
        // What the instance holds is a plain node: no patch element is left in it
        EXPECT_EQ(XmlTextIndented(FirstNode(doc)).find("patch-"), String::npos);
    }

    TEST_F(SceneNodeFilesTest, APatchWithoutATargetIsAWarningAndTheInstanceStays) {
        pugi::xml_document doc;
        const auto result = Expand(SceneConfigText(R"(<node ref="nodes/Hud"><components>
  <component type="QuadRendererComponent"><patch-set at-path="gradient" r="1"/></component>
</components>
  <patch-remove at-path="components[type=TextComponent]"/>
  <patch-set at-path="components[type=TransformComponent]" x="40"/>
</node>)"),
                                   doc);

        EXPECT_TRUE(result.Ok());
        EXPECT_EQ(result.expanded, 1u);
        ASSERT_EQ(result.warnings.size(), 2u);
        for (const char* part : {"'Main'", "'nodes/Hud'", "component 'QuadRendererComponent'", "'gradient'"}) {
            EXPECT_TRUE(Mentions(result.warnings[0], part)) << part << ": " << result.warnings[0].c_str();
        }
        EXPECT_TRUE(Mentions(result.warnings[1], "'nodes/Hud'")) << result.warnings[1].c_str();
        EXPECT_TRUE(Mentions(result.warnings[1], "components[type=TextComponent]")) << result.warnings[1].c_str();
        EXPECT_STREQ(ComponentOf(FirstNode(doc), "TransformComponent").attribute("x").as_string(), "40");
    }

    /// References with patch elements in a scene that is loaded, with the engine services
    class SceneNodeFilesLoadTest : public SceneNodeFilesTest {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(SceneNodeFilesLoadTest, ALoadedInstanceHasTheComponentsAndChildrenItsPatchesAddAndRemove) {
        WriteFile(_dir / "nodes" / "Box.xml", R"(<node name="Box"><components>
  <component type="TransformComponent" x="1" y="2"/>
  <component type="QuadRendererComponent"/>
</components><children>
  <node name="Label"><components><component type="TransformComponent" x="3"/></components></node>
  <node name="Old"/>
</children></node>)");
        pugi::xml_document config = Parse(SceneConfigText(R"(<node ref="nodes/Box">
  <patch-add at-path="components[type=RectComponent]" after="type=TransformComponent"><component type="RectComponent" width="5" height="6"/></patch-add>
  <patch-remove at-path="components[type=QuadRendererComponent]"/>
  <patch-add at-path="children[New]" before="Label"><node name="New"/></patch-add>
  <patch-remove at-path="children[Old]"/>
  <patch-set at-path="children[Label].components[type=TransformComponent]" x="30"/>
  <patch-remove at-path="children[Gone]"/>
</node>)")
                                              .c_str());
        const LogRecorder log;
        SceneLoadFindings findings;

        const IntrusivePtr<SceneManager> manager = LoadSceneManager(XmlNode{config.document_element()}, MakeDirectoryNodeLoader(_dir), kSceneConfigName, &findings);
        manager->Initialize();

        EXPECT_TRUE(findings.expansionErrors.empty());
        EXPECT_TRUE(findings.errors.empty());
        ASSERT_EQ(findings.expansionWarnings.size(), 1u);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"nodes/Box", "children[Gone]"}), 1u);

        Scene& scene = Require(manager->GetSceneByName("Main"_intern));
        const SceneNode& box = *At(scene.GetRootNode().GetChildren(), 0);
        ASSERT_EQ(box.GetComponents().size(), 2u);
        EXPECT_FALSE(box.GetComponent<QuadRendererComponent>());
        EXPECT_EQ(GetNodeSize(box).value_or(Vec2{}).x, 5.0f);
        ASSERT_EQ(box.GetChildren().size(), 2u);
        EXPECT_EQ(box.GetChildren()[0]->GetName(), "New"_intern);
        EXPECT_EQ(box.GetChildren()[1]->GetName(), "Label"_intern);
        EXPECT_EQ(Require(box.GetChildren()[1]->GetComponent<TransformComponent>()).GetPosition2D().x, 30.0f);
    }

}  // namespace BECore::Tests
