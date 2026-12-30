#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDepth.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scene/NodeFileEdit/NodeFileFromNode.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneDetachedRead.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// @p depth elements one inside another, a `<node>` named @p name and its `<children>` in turn, one element a line, with @p inside in the deepest one
        String DeepNode(size_t depth, StringView inside = {}, StringView name = "n") {
            String text;
            for (size_t i = 0; i < depth; ++i) {
                if (i % 2 == 0) {
                    text += Format("<node name=\"{}\">\n", i == 0 ? name : StringView("n")).c_str();
                } else {
                    text += "<children>\n";
                }
            }
            text.append(inside.data(), inside.size());
            for (size_t i = depth; i > 0; --i) {
                text += (i - 1) % 2 == 0 ? "</node>\n" : "</children>\n";
            }
            return text;
        }

        /// A scene file of one scene `Deep` with @p nodes, which stand at the depth 5
        String SceneOf(StringView nodes) {
            return Format("<SceneManager><scenes><scene type=\"Scene\" name=\"Deep\"><nodes>\n{}\n</nodes></scene></scenes></SceneManager>\n", nodes);
        }

        bool Says(StringView message, StringView part) {
            return message.find(part) != StringView::npos;
        }

        class SceneDepthLimitTest : public ::testing::Test {
        protected:
            void SetUp() override {
                MakeDirectory(_folder.Root() / "nodes");
            }

            void WriteNode(StringView ref, StringView text) const {
                WriteFile(_folder.Root() / Format("{}.xml", ref), text);
            }

            Path WriteScene(StringView nodes) const {
                const Path path = _folder.Root() / "SceneConfig.xml";
                WriteFile(path, SceneOf(nodes));
                return path;
            }

            NodeFileLoader Loader() const {
                return MakeDirectoryNodeLoader(_folder.Root());
            }

            /// The expansion of @p scene, which keeps what was cut out of the limit's reach and says so once
            void ExpectCut(const Path& scene, StringView named) const {
                pugi::xml_document out;
                const NodeExpansion expansion = LoadSceneDocument(scene, out);
                EXPECT_TRUE(expansion.cutByLimit);
                ASSERT_EQ(expansion.errors.size(), 1u);
                EXPECT_TRUE(Says(expansion.errors.front(), named)) << expansion.errors.front().c_str();
                EXPECT_TRUE(Says(expansion.errors.front(), "scene 'Deep'")) << expansion.errors.front().c_str();
                EXPECT_FALSE(FindTooDeepElement(out));
                EXPECT_TRUE(FindTooDeepElement(out, ReaderLimits::kMaxXmlNesting - 1)) << "cut above the limit";
            }

            TestTempFolder _folder{"SceneDepthLimitTest"};
        };

        /// @p node, a node file's text, with the content version a file of the product needs
        String Versioned(String node) {
            const String version = Format(" contentVersion=\"{}\"", kContentVersion);
            node.insert(node.find(' '), version);
            return node;
        }

        /// A scene `Main` loaded from a SceneConfig of the folder, with the node files beside it, and saved back
        class SceneSaveLimitTest : public SceneDepthLimitTest {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void TearDown() override {
                Unload();
            }

            Path File() const {
                return _folder.Root() / "SceneConfig.xml";
            }

            /// The scene holds a node `Box` and @p nodes. Use through ASSERT_NO_FATAL_FAILURE
            void Load(StringView nodes) {
                Unload();
                WriteFile(File(), Format("<SceneManager contentVersion=\"{}\"><scenes><scene type=\"Scene\" name=\"Main\"><nodes><node name=\"Box\"/>{}</nodes></scene></scenes></SceneManager>\n",
                                         kContentVersion, nodes));
                _config = MakeUnique<ScopedShippedConfig>(_folder.Root());
                const ConfigManager& configs = CoreManager::GetConfigManager();
                _scenes = LoadSceneManagerFromConfig(configs, configs.GetFileSystem());
                _scenes->Initialize();
            }

            void Unload() {
                _scenes.Reset();
                _config.reset();
                CoreManager::GetSceneEditHistory().Clear();
            }

            Scene& Main() const {
                return Require(_scenes->GetSceneByName("Main"_intern));
            }

            void AddMine() const {
                Main().CreateNode("Mine"_intern)->SetGenerated(false);
            }

            /// The swap of ReloadSceneFromConfig, with node files read from the folder. Use through ASSERT_NO_FATAL_FAILURE
            void Reload() const {
                SceneStateSnapshot snapshot;
                {
                    const ConfigManager& configs = CoreManager::GetConfigManager();
                    const IntrusivePtr<SceneManager> fresh = LoadSceneManagerFromConfig(configs, configs.GetFileSystem());
                    snapshot = SceneStateSnapshot::CaptureScene(*fresh, "Main"_intern);
                }
                ASSERT_TRUE(ReplaceSceneNodes(*_scenes, "Main"_intern, snapshot));
            }

            /// The reason of a refused save, empty when it wrote
            String Save(SceneSaveMode mode = SceneSaveMode::Compare) const {
                const auto saved = SaveSceneToConfig(CoreManager::GetConfigManager(), Main(), mode);
                return saved ? String() : String(saved.error());
            }

            UniquePtr<ScopedShippedConfig> _config;
            IntrusivePtr<SceneManager> _scenes;
        };

    }  // namespace

    TEST_F(SceneDepthLimitTest, ANodeFileReadsAtTheLimitAndOneElementDeeperIsRefusedWithItsNameAndLine) {
        WriteNode("nodes/Full", DeepNode(ReaderLimits::kMaxXmlNesting));
        WriteNode("nodes/Over", DeepNode(ReaderLimits::kMaxXmlNesting + 1));
        NodeFileLoader loader = Loader();
        pugi::xml_document out;
        String error;

        EXPECT_TRUE(loader("nodes/Full", out, error)) << error.c_str();

        EXPECT_FALSE(loader("nodes/Over", out, error));
        EXPECT_TRUE(StringView(error).starts_with(kNodeFileLimitError)) << error.c_str();
        EXPECT_TRUE(Says(error, "Over.xml")) << error.c_str();
        EXPECT_TRUE(Says(error, Format("line {} ", ReaderLimits::kMaxXmlNesting + 1))) << error.c_str();
        EXPECT_FALSE(out.first_child());
    }

    TEST_F(SceneDepthLimitTest, FortyThousandLevelsEndInAnError) {
        constexpr size_t kDepth = 40000;
        const Path scene = WriteScene(DeepNode(kDepth));
        pugi::xml_document out;
        const NodeExpansion read = LoadSceneDocument(scene, out);
        EXPECT_TRUE(read.cutByLimit);
        ASSERT_EQ(read.errors.size(), 1u);
        EXPECT_TRUE(Says(read.errors.front(), "SceneConfig.xml")) << read.errors.front().c_str();
        EXPECT_FALSE(out.first_child());

        XmlDocument document;
        EXPECT_FALSE(document.LoadFromFile(scene));
        EXPECT_FALSE(document.GetRefusal().empty());

        WriteNode("nodes/Huge", DeepNode(kDepth));
        NodeFileLoader loader = Loader();
        pugi::xml_document node;
        String error;
        EXPECT_FALSE(loader("nodes/Huge", node, error));
        EXPECT_TRUE(StringView(error).starts_with(kNodeFileLimitError)) << error.c_str();

        const NodeExpansion instanced = LoadSceneDocument(WriteScene("<node ref=\"nodes/Huge\"/>"), out);
        EXPECT_TRUE(instanced.cutByLimit);
        ASSERT_EQ(instanced.errors.size(), 1u);
        EXPECT_TRUE(Says(instanced.errors.front(), "nodes/Huge")) << instanced.errors.front().c_str();
        EXPECT_EQ(instanced.expanded, 0u);
    }

    TEST_F(SceneDepthLimitTest, AFileOverTheSizeLimitIsRefusedWithTheLimit) {
        const String limit = Format("{}", ReaderLimits::kMaxXmlDocumentBytes);
        const Path scene = WriteScene("<node name=\"a\"/>");
        ResizeFile(scene, ReaderLimits::kMaxXmlDocumentBytes + 1);
        pugi::xml_document out;
        const NodeExpansion read = LoadSceneDocument(scene, out);
        EXPECT_TRUE(read.cutByLimit);
        ASSERT_EQ(read.errors.size(), 1u);
        EXPECT_TRUE(Says(read.errors.front(), limit)) << read.errors.front().c_str();
        EXPECT_FALSE(out.first_child());

        WriteNode("nodes/Big", "<node name=\"a\"/>");
        ResizeFile(_folder.Root() / "nodes/Big.xml", ReaderLimits::kMaxXmlDocumentBytes + 1);
        NodeFileLoader loader = Loader();
        String error;
        EXPECT_FALSE(loader("nodes/Big", out, error));
        EXPECT_TRUE(StringView(error).starts_with(kNodeFileLimitError)) << error.c_str();
        EXPECT_TRUE(Says(error, limit)) << error.c_str();
    }

    TEST_F(SceneDepthLimitTest, FilesWithinTheLimitThatComposePastItAreCutThere) {
        WriteNode("nodes/Outer", DeepNode(200, "<node ref=\"nodes/Inner\"/>\n"));
        WriteNode("nodes/Inner", DeepNode(200));
        ExpectCut(WriteScene("<node ref=\"nodes/Outer\"/>"), "nodes/Inner");

        NodeFileLoader loader = Loader();
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string("<node ref=\"nodes/Outer\"/>"));
        pugi::xml_document out;
        String error;
        NestedNodeFindings nested;
        EXPECT_TRUE(ExpandNodeReference(reference.document_element(), loader, true, out, error, nullptr, &nested)) << error.c_str();
        EXPECT_TRUE(nested.cutByLimit);
        EXPECT_FALSE(FindTooDeepElement(out));

        pugi::xml_document content;
        ASSERT_TRUE(content.load_string(DeepNode(200, "<node ref=\"nodes/Inner\"/>\n").c_str()));
        EXPECT_TRUE(ExpandChildReferences(content.document_element(), loader).cutByLimit);
        EXPECT_FALSE(FindTooDeepElement(content));
    }

    TEST_F(SceneDepthLimitTest, APatchThatReachesPastTheLimitIsCutThere) {
        WriteNode("nodes/Deep", DeepNode(200));
        String path;
        for (int i = 0; i < 99; ++i) {
            path += "children[n].";
        }
        path += "children[extra]";
        ExpectCut(WriteScene(Format("<node ref=\"nodes/Deep\"><patch-add at-path=\"{}\">{}</patch-add></node>", path, DeepNode(100, {}, "extra"))), "nodes/Deep");
    }

    TEST_F(SceneDepthLimitTest, ADetachedReadOfADeepCompositionReturns) {
        WriteNode("nodes/Outer", DeepNode(200, "<node ref=\"nodes/Inner\"/>\n"));
        WriteNode("nodes/Inner", DeepNode(200));
        pugi::xml_document scene;
        ASSERT_TRUE(scene.load_string(SceneOf("<node ref=\"nodes/Outer\"/>").c_str()));
        NodeFileLoader loader = Loader();

        const Vector<DetachedNode> nodes = ReadSceneNodesDetached(scene.document_element().child("scenes").child("scene"), loader, DiagnosticsMode::Warn, "SceneDepthLimitTest");

        ASSERT_EQ(nodes.size(), 1u);
        EXPECT_TRUE(nodes.front().node);
        EXPECT_FALSE(nodes.front().nestedErrors.empty());
    }

    TEST_F(SceneSaveLimitTest, ASceneThatLoadedCutIsNotSavedOverItsFile) {
        WriteNode("nodes/Deep", Versioned(DeepNode(ReaderLimits::kMaxXmlNesting + 1)));
        WriteNode("nodes/Big", Versioned("<node name=\"a\"/>"));
        ResizeFile(_folder.Root() / "nodes/Big.xml", ReaderLimits::kMaxXmlDocumentBytes + 1);
        WriteNode("nodes/Outer", Versioned(DeepNode(200, "<node ref=\"nodes/Inner\"/>\n")));
        WriteNode("nodes/Inner", Versioned(DeepNode(200)));

        for (const StringView ref : {"nodes/Deep", "nodes/Big", "nodes/Outer"}) {
            SCOPED_TRACE(String(ref).c_str());
            ASSERT_NO_FATAL_FAILURE(Load(Format("<node ref=\"{}\"/>", ref)));
            const String before = ReadFile(File());
            AddMine();

            for (const SceneSaveMode mode : {SceneSaveMode::Compare, SceneSaveMode::Overwrite}) {
                const String reason = Save(mode);
                EXPECT_TRUE(Says(reason, "past a size or nesting limit")) << reason.c_str();
                EXPECT_EQ(ReadFile(File()), before);
            }
        }
    }

    TEST_F(SceneSaveLimitTest, ASceneThatLoadedCutTakesNoSaveOnceTheFileIsFixedUntilItIsLoadedAgain) {
        WriteNode("nodes/Deep", Versioned(DeepNode(ReaderLimits::kMaxXmlNesting + 1)));
        ASSERT_NO_FATAL_FAILURE(Load("<node ref=\"nodes/Deep\"/>"));
        const String before = ReadFile(File());
        WriteNode("nodes/Deep", Versioned(DeepNode(20)));
        AddMine();

        for (const SceneSaveMode mode : {SceneSaveMode::Compare, SceneSaveMode::Overwrite}) {
            const String reason = Save(mode);
            EXPECT_TRUE(Says(reason, "load the scene again")) << reason.c_str();
            EXPECT_EQ(ReadFile(File()), before);
        }

        const SceneStateSnapshot cut = SceneStateSnapshot::Capture(*_scenes);
        ASSERT_NO_FATAL_FAILURE(Reload());
        AddMine();
        EXPECT_EQ(Save(), String());
        EXPECT_TRUE(Says(ReadFile(File()), "ref=\"nodes/Deep\""));
        EXPECT_FALSE(Says(ReadFile(File()), "patch-"));

        // A Stop puts back what the scene held at the Play, so what was cut from that too
        EXPECT_TRUE(cut.Restore(*_scenes));
        EXPECT_TRUE(Main().IsCutByLimit());
    }

    TEST_F(SceneSaveLimitTest, ASceneGivenACutInstanceAtRunTimeTakesNoSave) {
        WriteNode("nodes/Outer", Versioned(DeepNode(200, "<node ref=\"nodes/Inner\"/>\n")));
        WriteNode("nodes/Inner", Versioned(DeepNode(200)));
        ASSERT_NO_FATAL_FAILURE(Load(""));
        const String before = ReadFile(File());
        pugi::xml_document reference;
        ASSERT_TRUE(reference.load_string("<node ref=\"nodes/Outer\"/>"));

        const IntrusivePtr<SceneNode> made = Main().InstantiateNode(reference.document_element(), Loader());
        ASSERT_TRUE(made);
        made->SetGenerated(false);
        WriteNode("nodes/Inner", Versioned(DeepNode(20)));

        const String reason = Save();
        EXPECT_TRUE(Says(reason, "load the scene again")) << reason.c_str();
        EXPECT_EQ(ReadFile(File()), before);
    }

    TEST_F(SceneSaveLimitTest, OnlyTheSceneThatLostContentIsMarked) {
        WriteNode("nodes/Deep", DeepNode(ReaderLimits::kMaxXmlNesting + 1));
        XmlDocument document;
        ASSERT_TRUE(document.LoadFromString("<SceneManager><scenes>"
                                            "<scene type=\"Scene\" name=\"Main\"><nodes><node ref=\"nodes/Deep\"/></nodes></scene>"
                                            "<scene type=\"Scene\" name=\"Other\"><nodes><node name=\"a\"/></nodes></scene>"
                                            "</scenes></SceneManager>"));
        const NodeFileLoader loader = Loader();

        const IntrusivePtr<SceneManager> scenes = LoadSceneManager(document.GetRoot(), loader);

        EXPECT_TRUE(Require(scenes->GetSceneByName("Main"_intern)).IsCutByLimit());
        EXPECT_FALSE(Require(scenes->GetSceneByName("Other"_intern)).IsCutByLimit());
    }

    TEST_F(SceneSaveLimitTest, ASceneWhoseReferencesLoadWholeStillSaves) {
        WriteNode("nodes/Good", Versioned(DeepNode(20)));
        ASSERT_NO_FATAL_FAILURE(Load("<node ref=\"nodes/Good\"/>"));
        AddMine();

        EXPECT_EQ(Save(), String());

        EXPECT_TRUE(Says(ReadFile(File()), "Mine"));
        EXPECT_TRUE(Says(ReadFile(File()), "ref=\"nodes/Good\""));
    }

    TEST_F(SceneSaveLimitTest, ALiveTreePastTheLimitIsNotWrittenAndTheDocumentStaysAsTheFile) {
        ASSERT_NO_FATAL_FAILURE(Load(""));
        const String before = ReadFile(File());
        const IntrusivePtr<SceneNode> chain = Main().CreateNode("Chain"_intern);
        chain->SetGenerated(false);
        SceneNode* deepest = chain.Get();
        for (size_t level = 0; level < ReaderLimits::kMaxXmlNesting / 2; ++level) {
            const IntrusivePtr<SceneNode> child = deepest->AddChild("n"_intern);
            child->SetGenerated(false);
            deepest = child.Get();
        }

        for (const SceneSaveMode mode : {SceneSaveMode::Compare, SceneSaveMode::Overwrite}) {
            const String reason = Save(mode);
            EXPECT_TRUE(Says(reason, "nested deeper")) << reason.c_str();
            EXPECT_EQ(ReadFile(File()), before);
        }

        // Left patched, the cached document would read as a change on disk, or be written by the next save
        chain->GetParent()->RemoveChild(chain.Get());
        AddMine();
        EXPECT_EQ(Save(), String());
        EXPECT_TRUE(Says(ReadFile(File()), "Mine"));
        EXPECT_FALSE(Says(ReadFile(File()), "Chain"));
    }

    TEST_F(SceneSaveLimitTest, ANodeFileDeeperThanTheLimitIsNotWritten) {
        ASSERT_NO_FATAL_FAILURE(Load(""));
        pugi::xml_document deep;
        ASSERT_TRUE(deep.load_string(DeepNode(ReaderLimits::kMaxXmlNesting + 1).c_str()));

        const auto written = WriteNodeFile(CoreManager::GetConfigManager().GetFileSystem(), "nodes/Made"_intern, deep);

        ASSERT_FALSE(written.has_value());
        EXPECT_TRUE(Says(written.error(), "nested deeper")) << written.error().c_str();
        EXPECT_FALSE(PathExists(_folder.Root() / "nodes/Made.xml"));
    }

    TEST_F(SceneSaveLimitTest, ASceneOverTheSizeLimitIsNotWrittenAndTheDocumentStaysAsTheFile) {
        ASSERT_NO_FATAL_FAILURE(Load(""));
        const String before = ReadFile(File());
        constexpr size_t kNameBytes = 4096;
        Vector<IntrusivePtr<SceneNode>> heavy;
        for (size_t i = 0; i <= ReaderLimits::kMaxXmlDocumentBytes / kNameBytes; ++i) {
            const String name = Format("{}{}", String(kNameBytes, 'n'), i);
            const IntrusivePtr<SceneNode> node = Main().CreateNode(PoolString::Intern(name));
            node->SetGenerated(false);
            heavy.push_back(node);
        }

        for (const SceneSaveMode mode : {SceneSaveMode::Compare, SceneSaveMode::Overwrite}) {
            const String reason = Save(mode);
            EXPECT_TRUE(Says(reason, "over the size")) << reason.c_str();
            EXPECT_EQ(ReadFile(File()), before);
        }

        for (const IntrusivePtr<SceneNode>& node : heavy) {
            node->GetParent()->RemoveChild(node.Get());
        }
        AddMine();
        EXPECT_EQ(Save(), String());
        EXPECT_TRUE(Says(ReadFile(File()), "Mine"));
    }

    TEST_F(SceneSaveLimitTest, ATextOverTheSizeLimitIsNotSavedByTheConfigManager) {
        ASSERT_NO_FATAL_FAILURE(Load(""));
        const String before = ReadFile(File());
        const String text = Format("<SceneManager><!--{}--></SceneManager>", String(ReaderLimits::kMaxXmlDocumentBytes, 'x'));

        EXPECT_FALSE(CoreManager::GetConfigManager().SaveConfigText(ConfigNames::scene, text));
        EXPECT_EQ(ReadFile(File()), before);
    }

    TEST_F(SceneSaveLimitTest, ANodeFileOverTheSizeLimitIsNotWritten) {
        ASSERT_NO_FATAL_FAILURE(Load(""));
        pugi::xml_document big;
        const String name(ReaderLimits::kMaxXmlDocumentBytes, 'n');
        big.append_child("node").append_attribute("name").set_value(name.c_str());

        const auto written = WriteNodeFile(CoreManager::GetConfigManager().GetFileSystem(), "nodes/Big"_intern, big);

        ASSERT_FALSE(written.has_value());
        EXPECT_TRUE(Says(written.error(), "over the")) << written.error().c_str();
        EXPECT_FALSE(PathExists(_folder.Root() / "nodes/Big.xml"));
    }

}  // namespace BECore::Tests
