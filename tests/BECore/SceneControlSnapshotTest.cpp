// The control method `scene_snapshot` and the writer behind it: a node or the whole scene as the JSON a save would keep, over a ConfigManager of its own
// on a temporary folder.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/SceneEditorSaveTypes.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UITextComponent.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Box"><components>
    <component type="TransformComponent" x="10" y="20.5" />
    <component type="RectComponent" width="30" height="40" />
    <component type="QuadRendererComponent" enabled="false"><color r="1" g="2" b="3" a="4" /></component>
    <component type="SpriteRendererComponent" spriteId="SnapshotTestSprite" />
  </components></node>
  <node name="Group"><children>
    <node name="Cell" layer="1" />
    <node name="Cell" layer="2"><children><node name="Deep" /></children></node>
  </children></node>
  <node ref="nodes/Panel" />
</nodes></scene></scenes></SceneManager>
)";

        constexpr const char* kPanelFile = R"(<node name="Panel" contentVersion="{}"><components>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
    <elements>
      <element type="UIElement" name="Title" x="8" y="8" width="184" height="30" color="@primary" cornerRadius="6">
        <components><component type="UITextComponent" text="" textColor="@accent" /></components>
      </element>
    </elements>
  </component>
</components></node>)";

        constexpr StringView kIdMember = R"("id":)";

        /// A component and a node that save a field under a name the entry gives something else. No BE_CLASS: they must not join the factories other tests walk
        class TypeFieldComponent : public IComponent {
        public:
            void Serialize(ISerializer& s) const override {
                IComponent::Serialize(s);
                s.WriteAttribute("type", true);
            }
        };

        class IdFieldNode : public SceneNode {
        public:
            void Serialize(ISerializer& s) const override {
                SceneNode::Serialize(s);
                s.WriteAttribute("id", true);
            }
        };

        /// The keys of an object, in the order of the text
        String KeysOf(JsonView object) {
            String keys;
            for (const JsonMember& member : object.Members()) {
                String key;
                member.key.ReadText(key);
                if (!keys.empty()) {
                    keys.append(" ");
                }
                keys.append(key);
            }
            return keys;
        }

        JsonView ItemOf(JsonView array, size_t index) {
            size_t at = 0;
            for (const JsonView item : array.Items()) {
                if (at++ == index) {
                    return item;
                }
            }
            return {};
        }

        /// @p snapshot with every `id` member of a node entry taken out
        String WithoutIds(StringView snapshot) {
            String out;
            size_t at = 0;
            for (size_t found = snapshot.find(kIdMember); found != StringView::npos; found = snapshot.find(kIdMember, at)) {
                out.append(snapshot.data() + at, found - at);
                at = snapshot.find(',', found) + 1;
            }
            out.append(snapshot.data() + at, snapshot.size() - at);
            return out;
        }

        class SceneControlSnapshotTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                SpriteEntry sprite;
                sprite.name = "SnapshotTestSprite"_intern;
                CoreManager::GetTextureLibrary().AddOrUpdate(eastl::move(sprite));
                _folder = TestTempDirectory("BagiEngineSceneControlSnapshotTest");
                RemoveDirectory(_folder);
                WriteFile(_folder / "root" / "config" / "SceneConfig.xml", kSceneConfig);
                WriteFile(_folder / "root" / "config" / "nodes" / "Panel.xml", Format(kPanelFile, kContentVersion));
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                _configs.Initialize();
                _manager = Load(_configs.GetConfig(ConfigNames::scene));
                _active = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_active, nullptr);
                RegisterSceneControl(_service, [this] { return _active; });
                RegisterSceneSaveControl(_service, [this] { return _active; }, [this] { return &_configs; });
                RegisterSceneSnapshotControl(_service, [this] { return _active; });
                // Takes any params: what is left to refuse a request is its size and its nesting
                _service.RegisterHandler("accept", [](ControlCall& call) { call.Reply([](JsonWriter& writer) { writer.Value(true); }); });
            }

            void TearDown() override {
                CoreManager::GetSceneEditHistory().Clear();
                _manager.Reset();
                CoreManager::GetTextureLibrary().Remove("SnapshotTestSprite"_intern);
                RemoveDirectory(_folder);
            }

            IntrusivePtr<SceneManager> Load(const XmlNode& root) {
                const NodeFileLoader loader = MakeFileSystemNodeLoader(_fileSystem);
                IntrusivePtr<SceneManager> manager = LoadSceneManager(root, loader);
                manager->Initialize();
                return manager;
            }

            ControlReply Call(StringView method, StringView params = {}) {
                return CallControlText(_service, 1, method, params);
            }

            /// The `snapshot` text of a call that succeeds
            String Snapshot(StringView params = {}) {
                const ControlReply reply = Call("scene_snapshot", params);
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return RawOf(reply.Result(), "snapshot");
            }

            SceneNode& Node(StringView name) {
                return Require(FindNodeBelow(_active->GetRootNode(), name));
            }

            /// Authored nodes below the root, each the only child of the one before; the first
            SceneNode& MakeChain(size_t length) {
                SceneNode* top = nullptr;
                SceneNode* last = nullptr;
                for (size_t i = 0; i < length; ++i) {
                    const IntrusivePtr<SceneNode> node = _active->CreateNode("Chain"_intern, last);
                    node->SetGenerated(false);
                    last = node.Get();
                    top = top != nullptr ? top : last;
                }
                return Require(top);
            }

            UIElement& Title() {
                return Require(Require(Node("Panel").GetComponent<UICanvasComponent>()).GetRoot().FindByName("Title"_intern));
            }

            ControlService _service;
            Path _folder;
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
            IntrusivePtr<SceneManager> _manager;
            Scene* _active = nullptr;  // what the providers give
        };

    }  // namespace

    TEST_F(SceneControlSnapshotTest, AnEntryHoldsWhatASaveKeepsWithSortedKeys) {
        SceneNode& box = Node("Box");
        _active->CreateNode("Spawned"_intern, &box);

        const ControlReply reply = Call("scene_snapshot", R"({"node":"Box"})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView result = reply.Result();
        EXPECT_EQ(KeysOf(result), "id node scene snapshot truncated");
        EXPECT_EQ(IntOf(result, "id"), Optional<int64_t>(static_cast<int64_t>(box.GetRuntimeId())));
        EXPECT_EQ(StringOf(result, "node"), "Box");
        EXPECT_EQ(StringOf(result, "scene"), "Main");
        EXPECT_EQ(BoolOf(result, "truncated"), Optional<bool>(false));

        const JsonView entry = MemberOf(result, "snapshot");
        EXPECT_EQ(KeysOf(entry), "children components id layer name");
        EXPECT_EQ(RawOf(entry, "children"), "[]");  // the generated child is not there
        const JsonView components = MemberOf(entry, "components");
        ASSERT_EQ(components.Size(), 4u);
        EXPECT_EQ(KeysOf(ItemOf(components, 0)), "enabled rotation scaleX scaleY scaleZ type x y z");
        EXPECT_EQ(RawOf(ItemOf(components, 0), "y"), "20.5");
        EXPECT_EQ(StringOf(ItemOf(components, 2), "type"), "QuadRendererComponent");
        EXPECT_EQ(BoolOf(ItemOf(components, 2), "enabled"), Optional<bool>(false));
        EXPECT_EQ(RawOf(ItemOf(components, 2), "color"), R"({"a":4,"b":3,"g":2,"r":1})");
        // A sprite with an id does not save what the library gives it
        EXPECT_EQ(KeysOf(ItemOf(components, 3)), "blend enabled fit flipX flipY loadInBackground material spriteId type");
    }

    TEST_F(SceneControlSnapshotTest, AGeneratedNodeIsWrittenWhenItIsTheOneAskedFor) {
        const IntrusivePtr<SceneNode> spawned = _active->CreateNode("Spawned"_intern, &Node("Box"));

        const ControlReply reply = Call("scene_snapshot", Format(R"({{"node":{}}})", spawned->GetRuntimeId()));

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(reply.Result(), "node"), "Box/Spawned");
        EXPECT_EQ(RawOf(reply.Result(), "snapshot"), Format(R"({{"children":[],"components":[],"id":{},"layer":0,"name":"Spawned"}})", spawned->GetRuntimeId()));
    }

    TEST_F(SceneControlSnapshotTest, ACanvasIsWholeInItsComponentEntry) {
        const ControlReply reply = Call("scene_snapshot", R"({"node":"Panel","depth":0})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView entry = MemberOf(reply.Result(), "snapshot");
        EXPECT_EQ(StringOf(entry, "sourceRef"), "nodes/Panel");
        EXPECT_EQ(BoolOf(reply.Result(), "truncated"), Optional<bool>(false));  // the elements are no nodes
        const JsonView title = ItemOf(MemberOf(ItemOf(MemberOf(entry, "components"), 0), "elements"), 0);
        EXPECT_EQ(StringOf(title, "type"), "UIElement");
        EXPECT_EQ(StringOf(title, "color"), "@primary");
        EXPECT_TRUE(MemberOf(title, "cornerRadius").IsValid()) << KeysOf(title).c_str();
        EXPECT_EQ(StringOf(ItemOf(MemberOf(title, "components"), 0), "textColor"), "@accent");
        // The bytes of every object are in the order of its keys, however deep
        String sorted;
        JsonWriter writer(sorted);
        WriteJsonSorted(writer, entry);
        EXPECT_EQ(String(entry.Raw()), sorted);
    }

    TEST_F(SceneControlSnapshotTest, DepthCountsLevelsBelowTheNodeAndSaysWhatItCut) {
        const ControlReply alone = Call("scene_snapshot", R"({"node":"Group","depth":0})");
        EXPECT_EQ(KeysOf(MemberOf(alone.Result(), "snapshot")), "components id layer name");
        EXPECT_EQ(BoolOf(alone.Result(), "truncated"), Optional<bool>(true));

        const ControlReply one = Call("scene_snapshot", R"({"node":"Group","depth":1})");
        const JsonView cells = MemberOf(MemberOf(one.Result(), "snapshot"), "children");
        ASSERT_EQ(cells.Size(), 2u);
        EXPECT_EQ(RawOf(ItemOf(cells, 0), "children"), "[]");  // none to cut
        EXPECT_FALSE(MemberOf(ItemOf(cells, 1), "children").IsValid());
        EXPECT_EQ(BoolOf(one.Result(), "truncated"), Optional<bool>(true));

        const ControlReply two = Call("scene_snapshot", R"({"node":"Group","depth":2})");
        EXPECT_EQ(BoolOf(two.Result(), "truncated"), Optional<bool>(false));
        EXPECT_EQ(RawOf(two.Result(), "snapshot"), Snapshot(R"({"node":"Group"})"));
    }

    TEST_F(SceneControlSnapshotTest, TheRootIsItsChildrenAlone) {
        const ControlReply reply = Call("scene_snapshot");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(reply.Result(), "id"), Optional<int64_t>(0));
        EXPECT_EQ(StringOf(reply.Result(), "node"), "");
        const JsonView entry = MemberOf(reply.Result(), "snapshot");
        EXPECT_EQ(KeysOf(entry), "children");
        EXPECT_EQ(MemberOf(entry, "children").Size(), 3u);
        EXPECT_EQ(Snapshot(R"({"node":null})"), String(entry.Raw()));

        const ControlReply cut = Call("scene_snapshot", R"({"depth":0})");
        EXPECT_EQ(RawOf(cut.Result(), "snapshot"), "{}");
        EXPECT_EQ(BoolOf(cut.Result(), "truncated"), Optional<bool>(true));
    }

    TEST_F(SceneControlSnapshotTest, ANamesakeIsNamedByPathOrById) {
        const ControlReply byPath = Call("scene_snapshot", R"({"node":"Group/Cell[1]"})");
        ASSERT_TRUE(byPath.IsOk()) << byPath.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(MemberOf(byPath.Result(), "snapshot"), "layer"), Optional<int64_t>(2));

        const ControlReply byId = Call("scene_snapshot", Format(R"({{"node":{}}})", *IntOf(byPath.Result(), "id")));

        EXPECT_EQ(RawOf(byId.View(), "result"), RawOf(byPath.View(), "result"));
    }

    TEST_F(SceneControlSnapshotTest, BadParamsAndMissingTargetsAreRefused) {
        for (const StringView params : {R"({"node":true})", R"({"node":"a\\b"})", R"({"depth":-1})", R"({"depth":1.5})", R"({"depth":"2"})", R"({"depth":null})"}) {
            EXPECT_EQ(Call("scene_snapshot", params).ErrorCode(), "invalid_params") << String(params).c_str();
        }
        EXPECT_EQ(Call("scene_snapshot", R"({"node":"Group/Missing"})").ErrorCode(), "node_not_found");

        _active = nullptr;
        EXPECT_EQ(Call("scene_snapshot").ErrorCode(), "no_scene");
    }

    TEST_F(SceneControlSnapshotTest, ASubclassOfANodeAddsItsTypeAndItsOwnFields) {
        const IntrusivePtr<TaggedTestNode> tagged = New<TaggedTestNode>();
        tagged->SetName("Tagged"_intern);
        tagged->tag = 5;
        ASSERT_TRUE(_active->InsertNode(tagged, nullptr, Scene::kAppend));

        const ControlReply reply = Call("scene_snapshot", R"({"node":"Tagged"})");

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        const JsonView entry = MemberOf(reply.Result(), "snapshot");
        EXPECT_EQ(KeysOf(entry), "children components id layer name tag type");
        EXPECT_EQ(StringOf(entry, "type"), "TaggedTestNode");
        EXPECT_EQ(IntOf(entry, "tag"), Optional<int64_t>(5));
    }

    TEST_F(SceneControlSnapshotTest, AFieldUnderANameOfTheEntryFailsTheCall) {
        Node("Group").AddComponent(New<TypeFieldComponent>());
        const ControlReply component = Call("scene_snapshot", R"({"node":"Group"})");
        EXPECT_EQ(component.ErrorCode(), "internal_error");
        EXPECT_NE(component.ErrorMessage().find("'type'"), String::npos) << component.ErrorMessage().c_str();

        const IntrusivePtr<IdFieldNode> node = New<IdFieldNode>();
        node->SetName("Numbered"_intern);
        ASSERT_TRUE(_active->InsertNode(node, nullptr, Scene::kAppend));
        const ControlReply own = Call("scene_snapshot", R"({"node":"Numbered"})");
        EXPECT_EQ(own.ErrorCode(), "internal_error");
        EXPECT_NE(own.ErrorMessage().find("'id'"), String::npos) << own.ErrorMessage().c_str();
    }

    TEST_F(SceneControlSnapshotTest, ASnapshotOverTheByteLimitIsRefusedAndOneAtItCanBeSentBack) {
        UITextComponent& caption = Require(Title().GetComponent<UITextComponent>());
        const size_t bare = Snapshot(R"({"node":"Panel"})").size();
        caption.text.assign(SceneSnapshotLimits::kMaxBytes - bare, 'a');

        const String largest = Snapshot(R"({"node":"Panel"})");

        ASSERT_EQ(largest.size(), SceneSnapshotLimits::kMaxBytes);
        EXPECT_TRUE(Call("accept", Format(R"({{"node": "Panel", "snapshot": {}}})", largest)).IsOk());

        caption.text.push_back('a');
        const ControlReply over = Call("scene_snapshot", R"({"node":"Panel"})");
        EXPECT_EQ(over.ErrorCode(), "snapshot_too_large");
        EXPECT_NE(over.ErrorMessage().find("depth"), String::npos) << over.ErrorMessage().c_str();
    }

    TEST_F(SceneControlSnapshotTest, ASnapshotNestedDeeperThanARequestCanHoldIsRefused) {
        // A node is two levels: its object and the array that holds it or that it holds
        const size_t fitting = SceneSnapshotLimits::kMaxNesting / 2;
        const uint64_t top = MakeChain(fitting).GetRuntimeId();
        const String deepest = Snapshot(Format(R"({{"node":{}}})", top));
        EXPECT_TRUE(Call("accept", Format(R"({{"node":{},"snapshot":{}}})", top, deepest)).IsOk());

        const uint64_t longer = MakeChain(fitting + 1).GetRuntimeId();

        EXPECT_EQ(Call("scene_snapshot", Format(R"({{"node":{}}})", longer)).ErrorCode(), "snapshot_too_large");
        const ControlReply cut = Call("scene_snapshot", Format(R"({{"node":{},"depth":{}}})", longer, fitting - 1));
        ASSERT_TRUE(cut.IsOk()) << cut.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(cut.Result(), "truncated"), Optional<bool>(true));
    }

    TEST_F(SceneControlSnapshotTest, TheWriterHasNoLimitButItsOwnDepthAndCutsNothingSilently) {
        const auto write = [](const SceneNode& node) {
            String text;
            JsonWriter writer(text);
            return WriteSceneNodeSnapshot(writer, node);
        };
        EXPECT_TRUE(write(MakeChain(SceneSnapshotLimits::kMaxNesting)).has_value());

        const auto nodes = write(MakeChain(JsonWriter::kMaxDepth));
        ASSERT_FALSE(nodes.has_value());
        EXPECT_EQ(nodes.error().code, "snapshot_too_large");

        // Inside one component too, where the elements of a canvas nest
        UIElement* element = &Title();
        for (size_t i = 0; i < JsonWriter::kMaxDepth / 2; ++i) {
            element = element->AddChild("Nested"_intern).Get();
        }
        const auto elements = write(Node("Panel"));
        ASSERT_FALSE(elements.has_value());
        EXPECT_EQ(elements.error().code, "snapshot_too_large");
    }

    TEST_F(SceneControlSnapshotTest, TheSnapshotAfterASaveAndAReloadDiffersInTheIdsAlone) {
        ASSERT_TRUE(Call("scene_set", R"({"node":"Box","component":"TransformComponent","path":"x","value":0.1})").IsOk());
        Title().style.rect.x = UILength::Px(0.0f);  // back to a default the flat style leaves out
        _active->CreateNode("Spawned"_intern, &Node("Group"));
        const String before = Snapshot();

        const ControlReply saved = Call("scene_save");
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        XmlDocument document;
        ASSERT_TRUE(document.LoadFromFile(_folder / "root" / "config" / "SceneConfig.xml"));
        const IntrusivePtr<SceneManager> reloaded = Load(document.GetRoot());
        _active = reloaded->GetSceneByName("Main"_intern);
        ASSERT_NE(_active, nullptr);
        const String after = Snapshot();
        _active = nullptr;

        EXPECT_NE(after, before);
        EXPECT_EQ(WithoutIds(after), WithoutIds(before));
    }

}  // namespace BECore::Tests
