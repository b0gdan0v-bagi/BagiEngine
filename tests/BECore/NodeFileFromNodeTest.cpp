// A node of a scene as the text of a node file: what is refused, the proof that the text loads back as the node, and where the file goes.

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Scene/NodeFileEdit/NodeFileFromNode.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/SceneEditorSaveTypes.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kHud = R"(<node name="Hud" layer="2"><components>
  <component type="TransformComponent" x="10" y="20"/>
  <component type="RectComponent" width="30" height="40"/>
  <component type="QuadRendererComponent"><color r="255" g="128" b="64" a="255"/></component>
</components><children>
  <node name="Lid"><components><component type="TransformComponent" x="1" y="2"/></components></node>
  <node name="Tag" layer="3"/>
</children></node>)";

        constexpr const char* kCanvas = R"(<node name="Panel"><components>
  <component type="UICanvasComponent" space="SceneView"><elements>
    <element type="UIElement" name="Score" x="12" y="8" width="160" height="24"/>
  </elements></component>
</components></node>)";

        constexpr const char* kScripted = R"(<node name="Actor"><components>
  <component type="TransformComponent" x="1"/>
  <component type="ScriptComponent" script="node_file_from_node/move.luau"/>
</components></node>)";

        constexpr const char* kTagged = R"(<node type="TaggedTestNode" name="Tagged" tag="3"/>)";

        constexpr const char* kHolder = R"(<node name="Holder"><children>
  <node ref="nodes/Badge" name="Badge"><components><component type="TransformComponent" x="9"/></components></node>
</children></node>)";

        constexpr const char* kBadge = R"(<node name="Badge" contentVersion="{}"><components><component type="TransformComponent" x="1" y="2"/></components></node>)";
        constexpr const char* kTaggedFile = R"(<node type="TaggedTestNode" name="Tagged" tag="1" contentVersion="{}"/>)";

    }  // namespace

    class NodeFileFromNodeTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiEngineNodeFileFromNodeTest");
            RemoveDirectory(_folder);
            WriteFile(_folder / "root" / "config" / "nodes" / "Badge.xml", Format(kBadge, kContentVersion));
            WriteFile(_folder / "root" / "config" / "nodes" / "Tagged.xml", Format(kTaggedFile, kContentVersion));
            _fileSystem.AddContentRoot(_folder / "root");
            ASSERT_TRUE(_fileSystem.SetContentOverlay(_folder / "overlay"));
            _fileSystem.Initialize();
            _loader = MakeFileSystemNodeLoader(_fileSystem);
        }

        void TearDown() override {
            _manager.Reset();
            RemoveDirectory(_folder);
        }

        /// The scene `Main` holds @p nodesXml. Use through ASSERT_NO_FATAL_FAILURE
        void Load(StringView nodesXml) {
            ASSERT_TRUE(_document.LoadFromString(SceneConfigText(nodesXml)));
            _manager = LoadSceneManager(_document.GetRoot(), _loader);
            ASSERT_TRUE(_manager);
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
        }

        SceneNode& Node(StringView name) {
            return Require(FindNodeBelow(_scene->GetRootNode(), name));
        }

        Path OverlayFile(StringView ref) const {
            return _folder / "overlay" / "config" / Format("{}.xml", ref);
        }

        Path RootFile(StringView ref) const {
            return _folder / "root" / "config" / Format("{}.xml", ref);
        }

        /// Checks, makes and writes the node file of @p name as @p ref; the file loads back as the node. Use through ASSERT_NO_FATAL_FAILURE
        void ExpectWrittenAndEqual(StringView name, StringView ref) {
            const SceneNode& node = Node(name);
            ASSERT_TRUE(CheckNodeForFile(*_scene, node).has_value());
            const auto valid = ValidateNewNodeFileRef(_fileSystem, ref);
            ASSERT_TRUE(valid.has_value()) << (valid ? "" : valid.error().c_str());
            pugi::xml_document made;
            const auto document = MakeNodeFileDocument(node, _loader, made);
            ASSERT_TRUE(document.has_value()) << (document ? "" : document.error().c_str());
            const auto written = WriteNodeFile(_fileSystem, *valid, made);
            ASSERT_TRUE(written.has_value()) << (written ? "" : written.error().c_str());
            EXPECT_EQ(*written, OverlayFile(ref));

            XmlDocument file;
            ASSERT_TRUE(file.LoadFromFile(*written));
            const pugi::xml_node root = file.GetRoot().GetPugiNode();
            EXPECT_TRUE(CheckNodeFileRoot(root, "the new file").has_value());
            EXPECT_TRUE(CheckContentVersion(root, "the new file").has_value());
            const IntrusivePtr<SceneNode> loaded = LoadFileNode(root, _loader, {}, ref);
            ASSERT_TRUE(loaded);
            EXPECT_TRUE(HoldsSameData(node, *loaded));

            // The loader the scene uses finds the file by its reference
            pugi::xml_document again;
            String error;
            EXPECT_TRUE(_loader(ref, again, error)) << error.c_str();
        }

        String Refusal(const SceneNode& node) {
            const auto checked = CheckNodeForFile(*_scene, node);
            EXPECT_FALSE(checked.has_value());
            return checked ? String() : checked.error();
        }

        Path _folder;
        FileSystem _fileSystem;
        NodeFileLoader _loader;
        XmlDocument _document;
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
    };

    TEST_F(NodeFileFromNodeTest, ANodeWithComponentsAndChildrenIsWrittenAndLoadsBackAsItself) {
        ASSERT_NO_FATAL_FAILURE(Load(kHud));
        ASSERT_NO_FATAL_FAILURE(ExpectWrittenAndEqual("Hud", "nodes/Hud"));
        const String text = ReadFile(OverlayFile("nodes/Hud"));
        EXPECT_NE(text.find("contentVersion"), String::npos);
        EXPECT_NE(text.find("name=\"Lid\""), String::npos);
    }

    TEST_F(NodeFileFromNodeTest, ACanvasAScriptAndANodeSubclassSurviveTheFile) {
        ASSERT_NO_FATAL_FAILURE(Load(String(kCanvas) + kScripted + kTagged));
        ASSERT_NO_FATAL_FAILURE(ExpectWrittenAndEqual("Panel", "nodes/Panel"));
        ASSERT_NO_FATAL_FAILURE(ExpectWrittenAndEqual("Actor", "nodes/Actor"));
        ASSERT_NO_FATAL_FAILURE(ExpectWrittenAndEqual("Tagged", "nodes/Tagged2"));
        EXPECT_NE(ReadFile(OverlayFile("nodes/Tagged2")).find("TaggedTestNode"), String::npos);
    }

    TEST_F(NodeFileFromNodeTest, AnInstanceBelowTheNodeStaysAReferenceWithItsOverride) {
        ASSERT_NO_FATAL_FAILURE(Load(kHolder));
        ASSERT_NO_FATAL_FAILURE(ExpectWrittenAndEqual("Holder", "nodes/Holder"));
        const String text = ReadFile(OverlayFile("nodes/Holder"));
        EXPECT_NE(text.find("ref=\"nodes/Badge\""), String::npos) << text.c_str();
        EXPECT_NE(text.find("x=\"9\""), String::npos) << text.c_str();
    }

    TEST_F(NodeFileFromNodeTest, TheRootAGeneratedNodeAndALockedNodeAreRefused) {
        ASSERT_NO_FATAL_FAILURE(Load(kHud));
        EXPECT_NE(Refusal(_scene->GetRootNode()).find("root"), String::npos);

        const IntrusivePtr<SceneNode> made = _scene->CreateNode("Spawned"_intern);
        EXPECT_NE(Refusal(*made).find("generated"), String::npos);
        const IntrusivePtr<SceneNode> below = _scene->CreateNode("Below"_intern, made.Get());
        below->SetGenerated(false);
        EXPECT_NE(Refusal(*below).find("below the generated node 'Spawned'"), String::npos);

        Node("Hud").SetEditorFlags(EditorFlags::Locked);
        EXPECT_NE(Refusal(Node("Hud")).find("locked"), String::npos);
        EXPECT_NE(Refusal(Node("Lid")).find("below the locked node 'Hud'"), String::npos);
    }

    TEST_F(NodeFileFromNodeTest, AnInstanceAndANodeBelowOneAreRefused) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Badge" name="Badge"/>)"));
        SceneNode& badge = Node("Badge");
        EXPECT_NE(Refusal(badge).find("instance of 'nodes/Badge'"), String::npos);

        const IntrusivePtr<SceneNode> added = _scene->CreateNode("Added"_intern, &badge);
        added->SetGenerated(false);
        EXPECT_NE(Refusal(*added).find("part of the instance 'Badge'"), String::npos);
    }

    TEST_F(NodeFileFromNodeTest, ALinkThatNoReferenceCanKeepRefusesTheNodeAndNamesTheInstance) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node name="Holder"><children><node ref="nodes/Tagged" name="Tagged"/></children></node>)"));
        Require(Node("Tagged").Cast<TaggedTestNode>()).tag = 5;
        pugi::xml_document made;
        const auto document = MakeNodeFileDocument(Node("Holder"), _loader, made);
        ASSERT_FALSE(document.has_value());
        EXPECT_NE(document.error().find("instance 'Tagged'"), String::npos) << document.error().c_str();
        EXPECT_FALSE(PathExists(_folder / "overlay" / "config" / "nodes"));
    }

    TEST_F(NodeFileFromNodeTest, ARefThatIsTakenOrNotAReferenceIsRefused) {
        WriteFile(_folder / "root" / "config" / "nodes" / "Cooked.bin", "stamp");
        WriteFile(_folder / "overlay" / "config" / "nodes" / "Edited.xml", "<node/>");
        _fileSystem.Initialize();

        EXPECT_FALSE(ValidateNewNodeFileRef(_fileSystem, "nodes/Badge").has_value());
        EXPECT_FALSE(ValidateNewNodeFileRef(_fileSystem, "nodes/Cooked").has_value());
        EXPECT_FALSE(ValidateNewNodeFileRef(_fileSystem, "nodes/Edited").has_value());
        for (const StringView bad : {"", "../outside", "nodes/../../x", "/absolute", "nodes\\Hud", "nodes/Hud.xml", "nodes//Hud", "nodes/Hu d"}) {
            EXPECT_FALSE(ValidateNewNodeFileRef(_fileSystem, bad).has_value()) << String(bad).c_str();
        }
        const auto free = ValidateNewNodeFileRef(_fileSystem, "nodes/deeper/Free");
        ASSERT_TRUE(free.has_value());
        EXPECT_EQ(*free, "nodes/deeper/Free"_intern);
    }

    TEST_F(NodeFileFromNodeTest, TheFileGoesToTheOverlayMakesItsFoldersAndNeverReplacesAFile) {
        ASSERT_NO_FATAL_FAILURE(Load(kHud));
        ASSERT_NO_FATAL_FAILURE(ExpectWrittenAndEqual("Hud", "nodes/deeper/still/Hud"));
        EXPECT_TRUE(PathExists(OverlayFile("nodes/deeper/still/Hud")));
        EXPECT_FALSE(PathExists(RootFile("nodes/deeper/still/Hud")));

        pugi::xml_document made;
        ASSERT_TRUE(MakeNodeFileDocument(Node("Hud"), _loader, made).has_value());
        const String before = ReadFile(OverlayFile("nodes/deeper/still/Hud"));
        EXPECT_FALSE(WriteNodeFile(_fileSystem, "nodes/deeper/still/Hud"_intern, made).has_value());
        EXPECT_FALSE(WriteNodeFile(_fileSystem, "nodes/Badge"_intern, made).has_value());
        EXPECT_EQ(ReadFile(OverlayFile("nodes/deeper/still/Hud")), before);
    }

    TEST_F(NodeFileFromNodeTest, AFileWrittenIntoTheOpenProjectIsCountedAsAWriteOfIt) {
        ASSERT_NO_FATAL_FAILURE(Load(kHud));
        const Path project = _folder / "project";
        WriteFile(project / "project.xml", R"(<project name="Sample" startScene="Main"/>)");
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_folder / "root");
        ASSERT_TRUE(fileSystem.SetProjectFolder(project).has_value());
        fileSystem.Initialize();
        pugi::xml_document made;
        ASSERT_TRUE(MakeNodeFileDocument(Node("Hud"), _loader, made).has_value());

        const uint64_t before = fileSystem.GetProjectWriteCount();
        ASSERT_TRUE(WriteNodeFile(fileSystem, "nodes/Hud"_intern, made).has_value());

        EXPECT_GT(fileSystem.GetProjectWriteCount(), before);
        EXPECT_NE(ReadFile(project / "project.xml").find("contentVersion"), String::npos);
    }

    TEST_F(NodeFileFromNodeTest, TheDefaultRefIsMadeOfTheNameOrEmpty) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node name="My Hud!"/><node name="Plain_1-2"/><node name="Кнопка"/>)"));
        EXPECT_EQ(DefaultNodeFileRef(Node("My Hud!")), "nodes/My_Hud_");
        EXPECT_EQ(DefaultNodeFileRef(Node("Plain_1-2")), "nodes/Plain_1-2");
        EXPECT_TRUE(DefaultNodeFileRef(Node("Кнопка")).empty());
        EXPECT_TRUE(IsValidNodeRef(DefaultNodeFileRef(Node("My Hud!"))));
    }

}  // namespace BECore::Tests
