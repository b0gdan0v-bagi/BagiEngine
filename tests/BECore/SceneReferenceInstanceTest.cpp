#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/SceneReferencesTest.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        constexpr const char* kLeafFile = R"(<node name="Leaf" refId="leaf" contentVersion="{}"><components>
  <component type="SrLinkComponent" target="leaf"/>
</components></node>)";

        constexpr const char* kPairFile = R"(<node name="Pair" refId="pair" contentVersion="{}"><components>
  <component type="SrLinkComponent" target="b"/>
</components><children>
  <node name="A" refId="a"><components><component type="SrLinkComponent" target="b" link="pair"/></components></node>
  <node name="B" refId="b"><components><component type="SrLinkComponent" target="a"/></components></node>
  <node name="C"><components><component type="SrLinkComponent"/></components></node>
  <node ref="nodes/Leaf" name="Leaf"/>
</children></node>)";

        NodeRef To(StringView text) {
            return NodeRef(PoolString::Intern(text));
        }

        String PathOf(const SceneNode* node) {
            String path = "<none>";
            if (node != nullptr) {
                path.clear();
                AppendSceneNodePath(path, *node);
            }
            return path;
        }

        /// One line per reference of the tree: its owner, the field and the node it resolves to
        void CollectTargets(SceneNode& node, Vector<String>& lines) {
            if (const auto component = node.GetComponent<SrLinkComponent>()) {
                if (!component->target.IsEmpty()) {
                    lines.push_back(Format("{}.target -> {}", PathOf(&node), PathOf(component->target.Get(node))));
                }
                if (!component->link.IsEmpty()) {
                    const SrLinkComponent* const linked = component->link.Get(node);
                    lines.push_back(Format("{}.link -> {}", PathOf(&node), PathOf(linked != nullptr ? linked->TryGetNode() : nullptr)));
                }
            }
            for (const auto& child : node.GetChildren()) {
                CollectTargets(*child, lines);
            }
        }

        size_t CountOf(StringView text, StringView part) {
            size_t count = 0;
            for (size_t at = text.find(part.data(), 0, part.size()); at != StringView::npos; at = text.find(part.data(), at + part.size(), part.size())) {
                ++count;
            }
            return count;
        }

    }  // namespace

    /// Ids and references of instances of node files, and of the copies of DuplicateNode(), over a config folder of the test's own
    class SceneReferenceInstanceTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiSceneReferenceInstanceTest");
            RemoveDirectory(_folder);
            WriteFile(_folder / "root" / "config" / "nodes" / "Leaf.xml", Format(kLeafFile, kContentVersion));
            WriteFile(_folder / "root" / "config" / "nodes" / "Pair.xml", Format(kPairFile, kContentVersion));
        }

        void TearDown() override {
            // What a test that edits set in the services, also when it failed half way
            CoreManager::GetPlaySession().Reset();
            CoreManager::GetSceneEditHistory().Clear();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            RemoveDirectory(_folder);
        }

        Path ConfigFile() const {
            return _folder / "root" / "config" / "SceneConfig.xml";
        }

        void Load(StringView nodes) {
            WriteFile(ConfigFile(), SceneConfigText(nodes));
            _fileSystem.AddContentRoot(_folder / "root");
            _fileSystem.Initialize();
            _configs.Initialize();
            _manager = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), MakeFileSystemNodeLoader(_fileSystem));
            _manager->Initialize();
            _scene = _manager->GetSceneByName("Main"_intern);
            ASSERT_NE(_scene, nullptr);
        }

        SceneNode& Node(StringView path) const {
            SceneNode* node = &_scene->GetRootNode();
            while (!path.empty()) {
                const size_t slash = path.find('/');
                const StringView name = path.substr(0, slash);
                path.remove_prefix(slash == StringView::npos ? path.size() : slash + 1);
                SceneNode* found = nullptr;
                for (const auto& child : Require(node).GetChildren()) {
                    if (child->GetName().ToStringView() == name) {
                        found = child.Get();
                    }
                }
                node = found;
            }
            return Require(node);
        }

        static SrLinkComponent& Link(const SceneNode& node) {
            return Require(node.GetComponent<SrLinkComponent>());
        }

        /// The text MakeReferenceText() gives for a reference of @p from to @p target
        static PoolString TextFor(const SceneNode& from, SceneNode& target) {
            return Require(MakeReferenceText(from, target));
        }

        Vector<String> Targets() const {
            Vector<String> lines;
            CollectTargets(_scene->GetRootNode(), lines);
            return lines;
        }

        Path _folder;
        FileSystem _fileSystem;
        ConfigManager _configs{_fileSystem};
        IntrusivePtr<SceneManager> _manager;
        Scene* _scene = nullptr;
    };

    TEST_F(SceneReferenceInstanceTest, ReferencesIntoBetweenAndOutOfInstancesSurviveASave) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Pair" name="First"/><node ref="nodes/Pair" name="Second"/>
<node name="Hud"><components><component type="SrLinkComponent"/></components></node>)"));
        SceneNode& hud = Node("Hud");
        // To a node of an instance that had no id, to an instance, from inside an instance out, and into a nested instance
        Link(hud).target = NodeRef(TextFor(hud, Node("First/C")));
        Link(hud).link = ComponentRef<SrLinkComponent>(TextFor(hud, Node("Second")));
        Link(Node("Second/A")).target = NodeRef(TextFor(Node("Second/A"), hud));
        Link(Node("First/B")).target = NodeRef(TextFor(Node("First/B"), Node("First/Leaf")));
        const Vector<String> before = Targets();

        ASSERT_TRUE(SaveSceneToConfig(_configs, *_scene).has_value());
        const String saved = ReadFile(ConfigFile());
        EXPECT_EQ(CountOf(saved, R"(<node ref="nodes/Pair" name="First" instanceId=")"), 1u) << saved.c_str();
        EXPECT_EQ(CountOf(saved, R"(<node ref="nodes/Pair" name="Second" instanceId=")"), 1u) << saved.c_str();

        pugi::xml_document document;
        ASSERT_TRUE(document.load_string(saved.c_str()));
        LogRecorder log;
        _manager = LoadSceneManager(XmlNode{document.document_element()}, MakeFileSystemNodeLoader(_fileSystem));
        _manager->Initialize();
        LogEvent::Flush();
        _scene = _manager->GetSceneByName("Main"_intern);
        ASSERT_NE(_scene, nullptr);

        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        const Vector<String> after = Targets();
        EXPECT_EQ(after, before);
        for (const String& line : after) {
            EXPECT_EQ(line.find("<none>"), String::npos) << line.c_str();
        }
    }

    TEST_F(SceneReferenceInstanceTest, AnInstanceWhoseFileGivesItsRootNoIdKeepsItsLinkWhenTheRootIsNamedFromInside) {
        WriteFile(_folder / "root" / "config" / "nodes" / "Bare.xml", Format(R"(<node name="Bare" contentVersion="{}"><children>
  <node name="Child" refId="child"><components><component type="SrLinkComponent"/></components></node>
</children></node>)",
                                                                             kContentVersion));
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Bare"/>)"));
        SceneNode& child = Node("Bare/Child");
        Link(child).target = NodeRef(TextFor(child, Node("Bare")));
        EXPECT_TRUE(Node("Bare").GetRefId().Empty());

        ASSERT_TRUE(SaveSceneToConfig(_configs, *_scene).has_value());
        const String saved = ReadFile(ConfigFile());
        EXPECT_EQ(CountOf(saved, R"(<node ref="nodes/Bare" instanceId=")"), 1u) << saved.c_str();

        pugi::xml_document document;
        ASSERT_TRUE(document.load_string(saved.c_str()));
        _manager = LoadSceneManager(XmlNode{document.document_element()}, MakeFileSystemNodeLoader(_fileSystem));
        _manager->Initialize();
        _scene = _manager->GetSceneByName("Main"_intern);
        ASSERT_NE(_scene, nullptr);
        EXPECT_EQ(Link(Node("Bare/Child")).target.Get(Node("Bare/Child")), &Node("Bare"));
    }

    TEST_F(SceneReferenceInstanceTest, TheIdOfAnInstanceIsNoOverrideOfItsNodeFile) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Pair" instanceId="first"/>)"));
        NodeFileImages images(_fileSystem);
        InstanceOverrides overrides(images);
        EXPECT_TRUE(overrides.Of(Node("Pair")).empty());
    }

    TEST_F(SceneReferenceInstanceTest, AnApplyWritesNoReferenceThatNamesNothingInsideTheNodeFile) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node ref="nodes/Pair" name="First"/><node ref="nodes/Pair" name="Second"/>)"));
        EngineEnvironment::UseSceneManager(_manager);
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.Clear();
        CoreManager::GetPlaySession().Reset();
        CoreManager::GetPlaySession().BeginEditing();
        NodeFileImages images(_fileSystem);
        NodeFileSync sync(images);
        InstanceOverrides overrides(images);
        ContentDocuments documents;
        NodeFileDocumentSource nodes(_fileSystem, []() -> ConfigManager* { return nullptr; }, [this]() -> Scene* { return _scene; });
        ContentDocumentsHandle handle = documents.Add(nodes);

        // One pick names a node that only an id of this instance reaches, the other one a node the file has an id for
        SceneNode& a = Node("First/A");
        IComponent* const components[] = {&Link(a)};
        SceneEditCapture capture;
        history.BeginEdit(*_scene, capture, components);
        const Optional<PoolString> unnamed = history.MakeReference(*_scene, capture, a, Node("First/C"));
        const Optional<PoolString> named = history.MakeReference(*_scene, capture, a, Node("First/B"));
        ASSERT_TRUE(unnamed);
        ASSERT_TRUE(named);
        Link(a).target = NodeRef(*unnamed);
        Link(a).link = ComponentRef<SrLinkComponent>(*named);
        ASSERT_TRUE(history.CommitEdit(*_scene, capture, "Pick"));

        // And a child added to the instance that names the same node
        const IntrusivePtr<SceneNode> added = _scene->CreateNode("D"_intern, &Node("First"));
        added->SetGenerated(false);
        added->AddComponent(New<SrLinkComponent>());
        Link(*added).target = NodeRef(TextFor(*added, Node("First/C")));
        ASSERT_TRUE(history.RecordAddedNode(*_scene, *added));

        LogRecorder log;
        const PrefabApplyResult result = overrides.ApplyToPrefab(*_scene, PrefabApplyRequest::OfNode(Node("First")), history.GetJournal(), documents, sync);
        LogEvent::Flush();

        EXPECT_TRUE(result.error.empty()) << result.error.c_str();
        EXPECT_EQ(result.applied, 1u);
        const auto says = [&result](StringView part) {
            return eastl::any_of(result.skipped.begin(), result.skipped.end(), [part](const String& line) { return line.find(part.data(), 0, part.size()) != String::npos; });
        };
        EXPECT_TRUE(says("SrLinkComponent.target: the reference")) << "the field";
        EXPECT_TRUE(says("child D added: the reference")) << "the added child";
        EXPECT_TRUE(says("refId: references name the node by this id")) << "the id the pick gave";
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        EXPECT_EQ(ReadFile(_folder / "root" / "config" / "nodes" / "Pair.xml").find(unnamed->CStr()), String::npos);
        // The other instance follows the file: the resolving pick is there, the other one is not
        SceneNode& second = Node("Second/A");
        EXPECT_EQ(Link(second).link.Get(second), &Link(Node("Second/B")));
        EXPECT_EQ(Link(second).target.Get(second), &Node("Second/B"));
        EXPECT_EQ(Link(Node("First/A")).target.Get(Node("First/A")), &Node("First/C"));
    }

    TEST_F(SceneReferenceInstanceTest, ADuplicateGetsNewIdsAndItsInnerReferencesPointIntoIt) {
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node name="Board" refId="board"><components><component type="SrLinkComponent" target="piece" link="board"/></components><children>
  <node name="Piece" refId="piece"><components><component type="SrLinkComponent" target="hud" link="board"/></components></node>
</children></node><node name="Hud" refId="hud"><components><component type="SrLinkComponent" target="piece"/></components></node>)"));
        LogRecorder log;
        const IntrusivePtr<SceneNode> copy = _scene->DuplicateNode(Node("Board"));
        const IntrusivePtr<SceneNode> again = _scene->DuplicateNode(Node("Board"));
        LogEvent::Flush();
        ASSERT_TRUE(copy);
        ASSERT_TRUE(again);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);

        SceneNode& piece = Require(At(copy->GetChildren(), 0));
        EXPECT_EQ(copy->GetRefId(), "board-2"_intern);
        EXPECT_EQ(piece.GetRefId(), "piece-2"_intern);
        EXPECT_EQ(again->GetRefId(), "board-3"_intern);
        EXPECT_EQ(Link(*copy).target, To("piece-2"));
        EXPECT_EQ(Link(*copy).link.GetText(), "board-2"_intern);
        EXPECT_EQ(Link(piece).target, To("hud"));
        EXPECT_EQ(Link(piece).link.GetText(), "board-2"_intern);
        // The original and what names it from outside are as they were
        EXPECT_EQ(Link(Node("Board")).target, To("piece"));
        EXPECT_EQ(Link(Node("Hud")).target, To("piece"));
    }

    TEST_F(SceneReferenceInstanceTest, ADuplicateOfAnInstanceIsNamedAnewAndKeepsTheIdsInsideIt) {
        // The instance is named by the same text its node file knows its root by
        ASSERT_NO_FATAL_FAILURE(Load(R"(<node name="Group" refId="group"><components><component type="SrLinkComponent" target="pair/b" link="pair"/></components><children>
  <node ref="nodes/Pair" name="One" instanceId="pair"/>
</children></node>)"));
        const IntrusivePtr<SceneNode> copy = _scene->DuplicateNode(Node("Group"));
        ASSERT_TRUE(copy);
        SceneNode& one = Require(At(copy->GetChildren(), 0));
        SceneNode& a = Require(At(one.GetChildren(), 0));
        SceneNode& b = Require(At(one.GetChildren(), 1));

        EXPECT_EQ(one.GetInstanceId(), "pair-2"_intern);
        EXPECT_EQ(one.GetRefId(), "pair"_intern);
        EXPECT_EQ(a.GetRefId(), "a"_intern);
        EXPECT_EQ(Link(*copy).target, To("pair-2/b"));
        EXPECT_EQ(Link(*copy).target.Get(*copy), &b);
        EXPECT_EQ(Link(*copy).link.Get(*copy), &Link(one));
        EXPECT_EQ(Link(a).link.GetText(), "pair"_intern);
        EXPECT_EQ(Link(a).link.Get(a), &Link(one));
        EXPECT_EQ(Link(a).target.Get(a), &b);

        const IntrusivePtr<SceneNode> single = _scene->DuplicateNode(Node("Group/One"));
        ASSERT_TRUE(single);
        EXPECT_EQ(single->GetInstanceId(), "pair-3"_intern);
    }

}  // namespace BECore::Tests
