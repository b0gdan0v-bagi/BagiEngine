// Apply to prefab of the items that are no field: a component, a child, an element or a UI component of a canvas that a person added, removed or moved goes into
// the node file of its instance, and every instance follows (Edit/InstanceOverrides, "What an instance overrides").

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SceneReferenceCheckTest.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIImageComponent.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>
#include <EASTL/sort.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node ref="nodes/Badge" name="One"/>
  <node ref="nodes/Badge" name="Two"/>
  <node ref="nodes/Badge" name="Mine"><components><component type="TransformComponent" x="77"/><component type="QuadRendererComponent"><color r="9" g="2" b="3" a="255"/></component></components></node>
  <node ref="nodes/Screen" name="Hud"/>
  <node ref="nodes/Screen" name="HudTwo"/>
  <node ref="nodes/Twins" name="Twins"/>
  <node ref="nodes/Twins" name="TwinsTwo"/>
  <node ref="nodes/Panel" name="Panel"/>
  <node ref="nodes/Sourced" name="Sourced"/>
  <node ref="nodes/Rank" name="Rank"/>
  <node ref="nodes/Pair" name="Pair"/>
  <node ref="nodes/Row" name="Row"/>
  <node ref="nodes/Pair" name="Short"><patch-remove at-path="children[K]"/></node>
  <node ref="nodes/Leaf" name="Host"><patch-add at-path="children[Group]"><node name="Group"><children><node ref="nodes/Rank" name="X"/><node ref="nodes/Rank" name="Y"/></children></node></patch-add></node>
</nodes></scene></scenes></SceneManager>)";

        // By hand: comments and an attribute order of its own, in the form the document's writer lays a file out in
        constexpr const char* kBadge = R"(<!-- the badge -->
<node name="Badge" contentVersion="{}">
  <components>
    <!-- where it stands -->
    <component type="TransformComponent" y="0" x="10" />
    <!-- the tint -->
    <component type="QuadRendererComponent">
      <color r="1" g="2" b="3" a="255" />
    </component>
    <component type="ClipRectComponent" />
  </components>
  <children>
    <!-- a dot -->
    <node name="Dot" />
    <node name="Pin" />
  </children>
</node>
)";

        constexpr const char* kLeafBody = R"(<components><component type="TransformComponent" x="7"/></components>)";
        constexpr const char* kPanelBody = R"(<children><node ref="nodes/Leaf" name="Inner"/></children>)";
        constexpr const char* kScreenBody = R"(<components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
  <element type="UIElement" name="Plate" width="200" height="100"><children>
    <element type="UIElement" name="Seat" width="10" height="10"/>
    <element type="UIElement" name="Picture" width="10" height="10"><components><component type="UIImageComponent" sprite="ApplyProbe"/></components></element>
  </children></element>
</elements></component></components>)";
        // Two elements of one name: the list cannot be read item by item, so a change of it is one item of the whole canvas
        constexpr const char* kTwinsBody = R"(<components>
  <component type="TransformComponent" x="3"/>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"><elements>
    <element type="UIElement" name="Same" width="10" height="10"/>
    <element type="UIElement" name="Same" width="20" height="20"/>
  </elements></component>
  <component type="ClipRectComponent"/>
</components>)";
        constexpr const char* kSourcedBody = R"(<components><component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" source="ui/none.ui.xml"/></components>)";

        // Children of one name, which pair by their order alone
        constexpr const char* kRankBody = R"(<children><node ref="nodes/Leaf" name="K"/><node name="K" layer="2"/><node name="K" layer="3"/><node name="L"/></children>)";
        constexpr const char* kPairBody = R"(<children><node name="K" layer="1"/><node name="K" layer="2"/></children>)";
        constexpr const char* kRowBody = R"(<children><node name="K" layer="1"/><node name="K" layer="2"/><node name="K" layer="3"/></children>)";

        constexpr float kNewX = 50.0f;
        constexpr float kMineX = 77.0f;

        class PrefabApplyStructureTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEnginePrefabApplyStructureTest");
                RemoveDirectory(_folder);
                WriteFile(NodeFile("Badge"), Format(kBadge, kContentVersion));
                WriteNodeFile("Leaf", kLeafBody);
                WriteNodeFile("Panel", kPanelBody);
                WriteNodeFile("Screen", kScreenBody);
                WriteNodeFile("Twins", kTwinsBody);
                WriteNodeFile("Sourced", kSourcedBody);
                WriteNodeFile("Rank", kRankBody);
                WriteNodeFile("Pair", kPairBody);
                WriteNodeFile("Row", kRowBody);
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                ASSERT_TRUE(_config.LoadFromString(kSceneConfig));
                const NodeFileLoader loader = _images.MakeLoader();
                _manager = LoadSceneManager(_config.GetRoot(), loader);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                EngineEnvironment::UseSceneManager(_manager);
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPlaySession().BeginEditing();
                _nodes = MakeUnique<NodeFileDocumentSource>(_fileSystem, []() -> ConfigManager* { return nullptr; }, [this]() -> Scene* { return _scene; });
                _handle = _documents.Add(*_nodes);
            }

            void TearDown() override {
                _handle.Reset();
                _nodes.reset();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                RemoveDirectory(_folder);
            }

            Path NodeFile(StringView name) const {
                return _folder / "root" / "config" / "nodes" / Format("{}.xml", name);
            }

            void WriteNodeFile(StringView name, StringView body) const {
                WriteFile(NodeFile(name), Format(R"(<node name="{}" contentVersion="{}">{}</node>)", name, kContentVersion, body));
            }

            String Text(StringView name) const {
                return ReadFile(NodeFile(name));
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            static SceneNode& Below(SceneNode& node, StringView name) {
                return Require(FindNodeBelow(node, name));
            }

            static UICanvasComponent& CanvasOf(const SceneNode& node) {
                return Require(node.GetComponent<UICanvasComponent>());
            }

            static Vector<String> ChildNames(const SceneNode& node) {
                Vector<String> names;
                for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                    names.push_back(String(child->GetName().ToStringView()));
                }
                return names;
            }

            void RemoveChildAt(SceneNode& node, size_t at) {
                ASSERT_TRUE(CoreManager::GetSceneEditHistory().RemoveNode(*_scene, *At(node.GetChildren(), at)));
            }

            /// An apply of @p request that writes nothing into the file @p file and says @p reason
            void ExpectRefused(const PrefabApplyRequest& request, StringView file, StringView reason = "which of the file's is which cannot be told") {
                const String before = Text(file);
                const PrefabApplyResult result = Apply(request);
                EXPECT_EQ(result.applied, 0u) << DescribeResult(result).c_str();
                EXPECT_TRUE(Mentions(result.skipped, reason)) << DescribeResult(result).c_str();
                EXPECT_EQ(Text(file), before);
            }

            /// An apply of @p node that writes nothing into the file @p file, since which of its children were changed cannot be told
            void ExpectNotTold(SceneNode& node, StringView file) {
                ExpectRefused(PrefabApplyRequest::OfNode(node), file);
            }

            static Vector<String> ComponentTypes(const SceneNode& node) {
                Vector<String> types;
                for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                    types.push_back(String(component->GetTypeMeta().typeName));
                }
                return types;
            }

            static Vector<String> ElementNames(const Vector<IntrusivePtr<UIElement>>& elements) {
                Vector<String> names;
                for (const IntrusivePtr<UIElement>& element : elements) {
                    names.push_back(String(element->name.ToStringView()));
                }
                return names;
            }

            /// The elements of the first element of the canvas of @p node
            static const Vector<IntrusivePtr<UIElement>>& PlateChildren(const SceneNode& node) {
                return Require(At(CanvasOf(node)._elements, 0)).children;
            }

            void AddElement(const SceneNode& node, StringView path, Optional<size_t> at, StringView name) const {
                XmlDocument data;
                ASSERT_TRUE(data.LoadFromString(Format(R"(<element type="UIElement" name="{}" width="5" height="5"/>)", name)));
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromXmlNode(data.GetRoot()));
                ASSERT_TRUE(CoreManager::GetSceneEditHistory().InsertLoadedListElement(*_scene, CanvasOf(node), path, at, reader).has_value());
            }

            /// An authored child of @p parent made of a reference to @p ref, recorded as a person's addition
            SceneNode& AddInstance(SceneNode& parent, StringView ref, StringView name) {
                pugi::xml_document reference;
                const String text = Format(R"(<node ref="{}" name="{}"/>)", ref, name);
                EXPECT_TRUE(reference.load_buffer(text.data(), text.size()));
                const NodeFileLoader loader = _images.MakeLoader();
                SceneNode& made = Require(_scene->InstantiateNode(reference.document_element(), loader, &parent));
                made.SetGenerated(false);
                EXPECT_TRUE(CoreManager::GetSceneEditHistory().RecordAddedNode(*_scene, made));
                return made;
            }

            /// A child of @p parent added by a person, with a probe component when @p probed
            SceneNode& AddChild(SceneNode& parent, PoolString name, bool probed) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                SceneNode& made = Require(history.AddNode(*_scene, name, &parent));
                if (probed) {
                    EXPECT_TRUE(history.AddComponent(*_scene, made, New<SrProbeComponent>()));
                }
                return made;
            }

            /// Points `target` of the probe of @p from at @p target as a person's pick in an editor does
            void Pick(SceneNode& from, SceneNode& target) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                SceneEditCapture capture;
                SrProbeComponent& probe = Require(from.GetComponent<SrProbeComponent>());
                IComponent* const components[] = {&probe};
                history.BeginEdit(*_scene, capture, components);
                probe.target.SetText(Require(history.MakeReference(*_scene, capture, from, target)));
                EXPECT_TRUE(history.CommitEdit(*_scene, capture, "Pick"));
            }

            void EditX(SceneNode& node, float x) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                SceneEditCapture capture;
                TransformComponent& transform = Require(node.GetComponent<TransformComponent>());
                IComponent* const components[] = {&transform};
                history.BeginEdit(*_scene, capture, components);
                transform.SetPosition2D({x, 0.0f});
                EXPECT_TRUE(history.CommitEdit(*_scene, capture, "Edit"));
            }

            static float XOf(const SceneNode& node) {
                return Require(node.GetComponent<TransformComponent>()).GetPosition2D().x;
            }

            /// What @p node and below still override but its own name
            Vector<String> Labels(SceneNode& node) {
                Vector<String> labels;
                for (const InstanceOverride& item : _overrides.Of(node)) {
                    if (item.label != "name") {
                        labels.push_back(item.label);
                    }
                }
                return labels;
            }

            InstanceOverride ItemOf(SceneNode& node, StringView label) {
                for (const InstanceOverride& item : _overrides.Of(node)) {
                    if (StringView(item.label.data(), item.label.size()) == label) {
                        return item;
                    }
                }
                ADD_FAILURE() << "no item " << String(label).c_str();
                return {};
            }

            PrefabApplyResult Apply(const PrefabApplyRequest& request) {
                return _overrides.ApplyToPrefab(*_scene, request, CoreManager::GetSceneEditHistory().GetJournal(), _documents, _sync);
            }

            NodeFileDocument* DocumentOf(StringView name) {
                const std::expected<ContentDocument*, ControlError> opened = _documents.Open(Format("config/nodes/{}.xml", name));
                EXPECT_TRUE(opened.has_value());
                return opened ? static_cast<NodeFileDocument*>(*opened) : nullptr;
            }

            /// Fills the history of @p document to its cap with writes that leave it as it was
            static void FillHistory(NodeFileDocument& document) {
                for (size_t i = 0; i < CommandHistory::kMaxSteps; ++i) {
                    const auto toggle = [i](NodeFormEdit& edit) -> StructureEdit {
                        edit.node.remove_attribute("layer");
                        if (i % 2 == 0) {
                            edit.node.append_attribute("layer").set_value(1);
                        }
                        return {};
                    };
                    ASSERT_TRUE(document.ChangeForm({}, toggle, "Fill").has_value());
                }
                ASSERT_EQ(document.PeekHistory().GetPosition(), CommandHistory::kMaxSteps);
                ASSERT_FALSE(document.HasUnsavedEdits());
            }

            static bool Mentions(const Vector<String>& lines, StringView text) {
                for (const String& line : lines) {
                    if (Contains(line, text)) {
                        return true;
                    }
                }
                return false;
            }

            static String DescribeResult(const PrefabApplyResult& result) {
                String text = result.error;
                for (const String& line : result.skipped) {
                    text += "; " + line;
                }
                return text;
            }

            PrefabUndoResult Undo(PrefabApplyResult& applied) {
                return InstanceOverrides::UndoApplyToPrefab(*_scene, applied.undo, CoreManager::GetSceneEditHistory().GetJournal(), _documents, _sync);
            }

            static void Describe(const SceneNode& node, String& out, const SceneNode* skipped = nullptr) {
                if (&node == skipped) {
                    return;
                }
                out += Format("{} [", node.GetName().ToStringView());
                for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                    out += Format("{} ", component->GetTypeMeta().typeName);
                }
                if (const auto transform = node.GetComponent<TransformComponent>()) {
                    out += Format("x={} ", transform->GetPosition2D().x);
                }
                if (const auto canvas = node.GetComponent<UICanvasComponent>()) {
                    for (const IntrusivePtr<UIElement>& element : canvas->_elements) {
                        DescribeElement(*element, out);
                    }
                }
                out += "] {";
                for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                    Describe(*child, out, skipped);
                }
                out += "} ";
            }

            static void DescribeElement(const UIElement& element, String& out) {
                out += Format("<{} parts={} ", element.name.ToStringView(), element.components.size());
                for (const IntrusivePtr<UIElement>& child : element.children) {
                    DescribeElement(*child, out);
                }
                out += ">";
            }

            /// Whether an item of a node above the child @p name is about that child or what is below it
            static bool IsAbout(const String& label, StringView name) {
                const auto starts = [&label](const String& with) { return label.find(with) == 0; };
                return starts(Format("{}: ", name)) || starts(Format("child {}/", name)) || label == Format("child {} added", name);
            }

            /// Every node of the scene with its components, values of the transform, children and canvas elements, and the items of the nodes that can have some.
            /// Without @p skipped and below, and without the items of another node that are about it
            String Fingerprint(const SceneNode* skipped = nullptr) {
                String text;
                Describe(_scene->GetRootNode(), text, skipped);
                for (const IntrusivePtr<SceneNode>& node : _scene->GetRootNode().GetChildren()) {
                    if (node.Get() == skipped) {
                        continue;
                    }
                    for (const String& label : Labels(*node)) {
                        if (skipped == nullptr || !IsAbout(label, skipped->GetName().ToStringView())) {
                            text += Format("{}: {}; ", node->GetName().ToStringView(), label);
                        }
                    }
                }
                return text;
            }

            Path _folder;
            FileSystem _fileSystem;
            NodeFileImages _images{_fileSystem};
            NodeFileSync _sync{_images};
            XmlDocument _config;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            InstanceOverrides _overrides{_images};
            ContentDocuments _documents;
            UniquePtr<NodeFileDocumentSource> _nodes;
            ContentDocumentsHandle _handle;
        };

        /// What happens between an apply and its undo; Move and ChildAdded are of the instance applied from
        CORE_ENUM(Between, uint8_t, Nothing, Save, Move, ChildAdded)
        constexpr Between kBetween[] = {Between::Nothing, Between::Save, Between::Move, Between::ChildAdded};

        class PrefabApplyUndoBetweenTest : public PrefabApplyStructureTest, public ::testing::WithParamInterface<Between> {
        protected:
            /// Whether nothing between keeps the instance as the apply left it, where it was
            static bool IsUntouched() {
                return GetParam() == Between::Nothing || GetParam() == Between::Save;
            }

            static String Content(const SceneNode& node) {
                String text;
                Describe(node, text);
                return text;
            }

            static size_t IndexOf(const SceneNode& node) {
                const auto& siblings = node.GetParent()->GetChildren();
                size_t index = 0;
                while (siblings[index].Get() != &node) {
                    ++index;
                }
                return index;
            }

            /// Applies the node @p name, does what the parameter says, takes the apply back and finds the file and the other instances as they were. The
            /// instance is as before the apply, or, with a child added to it, as it was just ahead of the undo; with nothing but a save in between the apply
            /// then goes through again
            void ExpectApplyAndUndoRestore(StringView name, StringView file) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                const PrefabApplyRequest request = PrefabApplyRequest::OfNode(Node(name));
                const String text = Text(file);
                const String others = Fingerprint(&Node(name));
                const String content = Content(Node(name));
                Vector<String> labels = Labels(Node(name));
                PrefabApplyResult applied = Apply(request);
                ASSERT_GT(applied.applied, 0u) << DescribeResult(applied).c_str();
                ASSERT_NE(Text(file), text);
                ASSERT_FALSE(applied.undo.Empty());
                const size_t count = applied.applied;

                switch (GetParam()) {
                    case Between::Nothing:
                        break;
                    case Between::Save:
                        ASSERT_TRUE(history.IsDirty(*_scene));
                        history.MarkSaved(*_scene);
                        ASSERT_FALSE(history.IsDirty(*_scene));
                        break;
                    case Between::Move: {
                        const SceneNode* const parent = Node(name).GetParent();
                        const size_t index = IndexOf(Node(name));
                        ASSERT_TRUE(history.MoveNode(*_scene, Node(name), nullptr));
                        ASSERT_TRUE(Node(name).GetParent() != parent || IndexOf(Node(name)) != index);
                        break;
                    }
                    case Between::ChildAdded:
                        ASSERT_NE(history.AddNode(*_scene, "Visitor"_intern, &Node(name)), nullptr);
                        break;
                }
                const String left = Content(Node(name));
                // By its id: the instance above may be made again, which keeps it
                const uint64_t parent = Node(name).GetParent()->GetRuntimeId();
                const size_t index = IndexOf(Node(name));

                const PrefabUndoResult undone = Undo(applied);

                EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
                EXPECT_EQ(Text(file), text) << "byte for byte";
                EXPECT_TRUE(applied.undo.Empty()) << "single use";
                EXPECT_EQ(Fingerprint(&Node(name)), others);
                EXPECT_EQ(Node(name).GetParent()->GetRuntimeId(), parent);
                EXPECT_EQ(IndexOf(Node(name)), index);
                EXPECT_EQ(Mentions(undone.notes, "was changed after the apply"), GetParam() == Between::ChildAdded);
                Vector<String> after = Labels(Node(name));
                if (GetParam() == Between::ChildAdded) {
                    EXPECT_NE(left, content);
                    EXPECT_EQ(Content(Node(name)), left);
                    labels.push_back("child Visitor added");
                    eastl::sort(labels.begin(), labels.end());
                    eastl::sort(after.begin(), after.end());
                } else {
                    EXPECT_EQ(Content(Node(name)), content);
                }
                EXPECT_EQ(after, labels);
                if (GetParam() == Between::Save) {
                    EXPECT_TRUE(history.IsDirty(*_scene));
                }
                if (IsUntouched()) {
                    PrefabApplyResult again = Apply(request);
                    EXPECT_EQ(again.applied, count) << "the keys are back: " << DescribeResult(again).c_str();
                }
            }
        };

        TEST_F(PrefabApplyStructureTest, AComponentAPersonAddedIsInTheFileAndEveryInstanceHasIt) {
            SceneNode& one = Node("One");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().AddComponent(*_scene, one, New<ClickableComponent>()));

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(one));

            EXPECT_TRUE(result.error.empty()) << result.error.c_str();
            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            EXPECT_EQ(result.files, Vector<String>{"nodes/Badge"});
            EXPECT_TRUE(Contains(Text("Badge"), "ClickableComponent"));
            EXPECT_NE(Node("Two").GetComponent<ClickableComponent>(), nullptr);
            EXPECT_NE(Node("Mine").GetComponent<ClickableComponent>(), nullptr);
            EXPECT_TRUE(Labels(one).empty());
        }

        TEST_F(PrefabApplyStructureTest, AComponentCodeAddedIsSkippedAtEveryScopeAndByTheRow) {
            SceneNode& mine = Node("Mine");
            mine.AddComponent(New<ClickableComponent>());
            const String before = Text("Badge");

            const PrefabApplyResult node = Apply(PrefabApplyRequest::OfNode(mine));
            const PrefabApplyResult component = Apply(PrefabApplyRequest::OfComponent(mine, Require(mine.GetComponent<ClickableComponent>())));
            const PrefabApplyResult row = Apply(PrefabApplyRequest::OfItem(ItemOf(mine, "ClickableComponent added")));

            for (const PrefabApplyResult* result : {&node, &component, &row}) {
                EXPECT_EQ(result->applied, 0u);
                EXPECT_TRUE(Mentions(result->skipped, "written by code, not edited")) << DescribeResult(*result).c_str();
            }
            EXPECT_EQ(Text("Badge"), before);
            EXPECT_EQ(Node("One").GetComponent<ClickableComponent>(), nullptr);
        }

        TEST_F(PrefabApplyStructureTest, AComponentAPersonRemovedLeavesTheFileAndEveryInstanceButOneThatOverrodeItAndTheCommentGoesWithIt) {
            SceneNode& one = Node("One");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().RemoveComponent(*_scene, one, "QuadRendererComponent"));

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(one));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            // A rewrite of the file would add a note of its own
            ASSERT_EQ(result.notes.size(), 1u) << "the file is patched, not rewritten";
            EXPECT_TRUE(Contains(result.notes.front(), "instance 'Mine' of 'nodes/Badge' keeps its values: ")) << result.notes.front().c_str();
            const String text = Text("Badge");
            EXPECT_FALSE(Contains(text, "QuadRendererComponent"));
            EXPECT_FALSE(Contains(text, "the tint")) << "the comment above it goes with it";
            EXPECT_TRUE(Contains(text, "where it stands"));
            EXPECT_TRUE(Contains(text, "a dot"));
            EXPECT_EQ(ComponentTypes(Node("Two")), (Vector<String>{"TransformComponent", "ClipRectComponent"}));
            EXPECT_EQ(XOf(Node("Mine")), kMineX) << "what an instance overrides besides stays";
            SceneNode& mine = Node("Mine");
            // The node file sync keeps all values of an instance that overrode what the file lost: the component stays on it, now as one it added
            EXPECT_NE(mine.GetComponent<QuadRendererComponent>(), nullptr);
            EXPECT_EQ(Labels(mine), (Vector<String>{"TransformComponent.x", "QuadRendererComponent added"}));
        }

        TEST_F(PrefabApplyStructureTest, ACanvasAPersonChangedAsAWholeReplacesTheComponentOfTheFileInItsPlace) {
            SceneNode& twins = Node("Twins");
            AddElement(twins, "elements", {}, "Extra");
            ASSERT_EQ(Labels(twins), Vector<String>{"UICanvasComponent as a whole"});

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(twins));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            EXPECT_TRUE(Contains(Text("Twins"), "Extra"));
            EXPECT_EQ(ComponentTypes(Node("TwinsTwo")), (Vector<String>{"TransformComponent", "UICanvasComponent", "ClipRectComponent"}));
            EXPECT_EQ(ElementNames(CanvasOf(Node("TwinsTwo"))._elements), (Vector<String>{"Same", "Same", "Extra"}));
            EXPECT_TRUE(Labels(twins).empty());
        }

        TEST_F(PrefabApplyStructureTest, AChildWithItsOwnComponentAndChildIsInTheFileAtItsPlaceAndEveryInstanceHasIt) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& one = Node("One");
            const IntrusivePtr<SceneNode> star = history.AddNode(*_scene, "Star"_intern, &one, 1);
            ASSERT_NE(star, nullptr);
            ASSERT_TRUE(history.AddComponent(*_scene, *star, New<ClickableComponent>()));
            ASSERT_NE(history.AddNode(*_scene, "Spark"_intern, star.Get()), nullptr);

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(one));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            EXPECT_EQ(ChildNames(Node("Two")), (Vector<String>{"Dot", "Star", "Pin"}));
            SceneNode& other = Below(Node("Two"), "Star");
            EXPECT_NE(other.GetComponent<ClickableComponent>(), nullptr);
            EXPECT_EQ(ChildNames(other), Vector<String>{"Spark"});
            EXPECT_TRUE(Labels(one).empty());
        }

        TEST_F(PrefabApplyStructureTest, AChildThatIsAnInstanceOfAnotherNodeFileStaysAReferenceInTheFile) {
            SceneNode& one = Node("One");
            AddInstance(one, "nodes/Leaf", "Tag");

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(one));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            EXPECT_TRUE(Contains(Text("Badge"), R"(<node ref="nodes/Leaf" name="Tag")"));
            EXPECT_EQ(XOf(Below(Node("Two"), "Tag")), 7.0f);
        }

        TEST_F(PrefabApplyStructureTest, AChildAPersonRemovedLeavesTheFileAndEveryInstance) {
            SceneNode& one = Node("One");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().RemoveNode(*_scene, Below(one, "Dot")));

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(one));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            EXPECT_FALSE(Contains(Text("Badge"), R"(name="Dot")"));
            EXPECT_FALSE(Contains(Text("Badge"), "a dot")) << "the comment above it goes with it";
            EXPECT_EQ(ChildNames(Node("Two")), Vector<String>{"Pin"});
        }

        TEST_F(PrefabApplyStructureTest, AChildThatMovedIsAddedOnlyOnceItsOldPlaceIsRemovedAndTheFileEndsInTheLiveOrder) {
            SceneNode& one = Node("One");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().MoveNode(*_scene, Below(one, "Dot"), &one));
            ASSERT_EQ(ChildNames(one), (Vector<String>{"Pin", "Dot"}));
            const String before = Text("Badge");

            const PrefabApplyResult addedOnly = Apply(PrefabApplyRequest::OfItem(ItemOf(one, "child Dot added")));
            EXPECT_EQ(addedOnly.applied, 0u);
            EXPECT_TRUE(Mentions(addedOnly.skipped, "apply its removal first")) << DescribeResult(addedOnly).c_str();
            EXPECT_EQ(Text("Badge"), before);

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(one));

            EXPECT_EQ(result.applied, 2u) << DescribeResult(result).c_str();
            EXPECT_EQ(ChildNames(Node("Two")), (Vector<String>{"Pin", "Dot"}));
            EXPECT_TRUE(Labels(one).empty());
        }

        TEST_F(PrefabApplyStructureTest, AnAddedChildThatNamesALaterOneIsWrittenOnceThatOneIsAndOneThatNamesOutsideIsNot) {
            SceneNode& one = Node("One");
            SceneNode& arm = AddChild(one, "Arm"_intern, true);
            SceneNode& elbow = AddChild(one, "Elbow"_intern, true);
            SceneNode& hand = AddChild(one, "Hand"_intern, false);
            SceneNode& stray = AddChild(one, "Stray"_intern, true);
            Pick(arm, elbow);
            Pick(elbow, hand);
            Pick(stray, Node("Hud"));

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(one));

            EXPECT_EQ(result.applied, 3u) << DescribeResult(result).c_str();
            EXPECT_EQ(result.skipped.size(), 1u) << DescribeResult(result).c_str();
            EXPECT_TRUE(Mentions(result.skipped, "names nothing inside the node file")) << DescribeResult(result).c_str();
            SceneNode& two = Node("Two");
            EXPECT_EQ(ChildNames(two), (Vector<String>{"Dot", "Pin", "Arm", "Elbow", "Hand"}));
            SceneNode& copy = Below(two, "Arm");
            EXPECT_EQ(Require(copy.GetComponent<SrProbeComponent>()).target.Get(copy), &Below(two, "Elbow"));
        }

        TEST_F(PrefabApplyStructureTest, TheSecondOfTwoChildrenOfOneNameIsAddedAndRemovedByItsNumber) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& one = Node("One");
            ASSERT_NE(history.AddNode(*_scene, "Dot"_intern, &one), nullptr);
            ASSERT_EQ(Apply(PrefabApplyRequest::OfNode(one)).applied, 1u);
            ASSERT_EQ(ChildNames(Node("Two")), (Vector<String>{"Dot", "Pin", "Dot"}));

            ASSERT_TRUE(history.RemoveNode(*_scene, *one.GetChildren()[2]));
            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(one));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            EXPECT_EQ(ChildNames(Node("Two")), (Vector<String>{"Dot", "Pin"}));
            EXPECT_TRUE(Contains(Text("Badge"), "a dot")) << "the first one, and its comment, stay";
        }

        TEST_F(PrefabApplyStructureTest, ARemovedChildIsKeptInTheFileWhenItsNamesakesMakeAnotherLookRemoved) {
            SceneNode& rank = Node("Rank");
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(rank, 0));

            ExpectNotTold(rank, "Rank");
        }

        TEST_F(PrefabApplyStructureTest, TwoInstancesThatRemoveOneOfTheNamesakesWriteNothing) {
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(Node("X"), 0));
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(Node("Y"), 0));

            ExpectNotTold(Node("Group"), "Rank");
        }

        TEST_F(PrefabApplyStructureTest, OfTwoNamesakeChildrenThatDifferTheLastOneIsRemovedFromTheFileAndTheFirstIsNot) {
            SceneNode& pair = Node("Pair");
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(pair, 0));
            ExpectNotTold(pair, "Pair");
            ASSERT_EQ(CoreManager::GetSceneEditHistory().Undo(*_scene), EditResult::Applied);
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(pair, 1));

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(pair));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            EXPECT_TRUE(Contains(Text("Pair"), R"(layer="1")"));
            EXPECT_FALSE(Contains(Text("Pair"), R"(layer="2")"));
        }

        TEST_F(PrefabApplyStructureTest, BothNamesakeChildrenRemovedLeaveTheFileAndNoRecord) {
            SceneNode& pair = Node("Pair");
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(pair, 0));
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(pair, 0));

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(pair));

            EXPECT_EQ(result.applied, 2u) << DescribeResult(result).c_str();
            EXPECT_FALSE(Contains(Text("Pair"), R"(name="K")"));
            EXPECT_EQ(CoreManager::GetSceneEditHistory().GetJournal().Count(), 0u);
        }

        TEST_F(PrefabApplyStructureTest, AnEditOfANamesakeChildBesideARemovedOneIsNotWritten) {
            SceneNode& row = Node("Row");
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(row, 0));
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().SetNodeLayer(*_scene, *At(row.GetChildren(), 1), 4));

            ExpectNotTold(row, "Row");
        }

        TEST_F(PrefabApplyStructureTest, NothingIsWrittenIntoOrBelowANamesakeChildWhenTheSceneFileLacksOneOfThem) {
            SceneNode& child = *At(Node("Short").GetChildren(), 0);
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().SetNodeLayer(*_scene, child, 4));
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().AddComponent(*_scene, child, New<ClickableComponent>()));
            const String before = Text("Pair");

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(Node("Short")));

            EXPECT_EQ(result.applied, 0u) << DescribeResult(result).c_str();
            EXPECT_TRUE(Mentions(result.skipped, "already lacks one of these")) << DescribeResult(result).c_str();
            EXPECT_EQ(Text("Pair"), before);
        }

        TEST_F(PrefabApplyStructureTest, ANamesakeChildAComponentOfItOrANodeBelowItAskedForItselfIsNotWritten) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& row = Node("Row");
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(row, 0));
            SceneNode& child = *At(row.GetChildren(), 1);
            ASSERT_TRUE(history.SetNodeLayer(*_scene, child, 4));
            ASSERT_TRUE(history.AddComponent(*_scene, child, New<ClickableComponent>()));
            SceneNode& spark = AddChild(child, "Spark"_intern, false);

            ExpectNotTold(child, "Row");
            ExpectRefused(PrefabApplyRequest::OfComponent(child, Require(child.GetComponent<ClickableComponent>())), "Row");
            ExpectNotTold(spark, "Row");
        }

        TEST_F(PrefabApplyStructureTest, TheRowOfANamesakeChildFromTheListOfItsParentIsNotWritten) {
            SceneNode& pair = Node("Pair");
            ASSERT_NO_FATAL_FAILURE(RemoveChildAt(pair, 0));
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().SetNodeLayer(*_scene, *At(pair.GetChildren(), 0), 4));

            ExpectRefused(PrefabApplyRequest::OfItem(ItemOf(pair, "K: layer")), "Pair");
        }

        TEST_F(PrefabApplyStructureTest, ANamesakeChildAskedForItselfIsNotWrittenWhenTheSceneFileLacksOneOfThem) {
            SceneNode& child = *At(Node("Short").GetChildren(), 0);
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().SetNodeLayer(*_scene, child, 4));

            ExpectRefused(PrefabApplyRequest::OfNode(child), "Pair", "already lacks one of these");
        }

        TEST_F(PrefabApplyStructureTest, ANamesakeChildThatAloneDiffersAskedForItselfIsWrittenIntoItsTwin) {
            SceneNode& child = *At(Node("Row").GetChildren(), 1);
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().SetNodeLayer(*_scene, child, 4));

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(child));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            EXPECT_TRUE(Contains(Text("Row"), R"(layer="4")"));
            EXPECT_FALSE(Contains(Text("Row"), R"(layer="2")"));
        }

        TEST_F(PrefabApplyStructureTest, ElementsAddedAtTheFrontInTheMiddleAndBelowAnElementAreWrittenWhereverTheFileHasTheOthers) {
            SceneNode& hud = Node("Hud");
            AddElement(hud, "elements[0].children", 0, "Front");
            AddElement(hud, "elements[0].children", 1, "Mid");
            AddElement(hud, "elements[0].children[3].children", {}, "Below");
            ASSERT_EQ(ElementNames(PlateChildren(hud)), (Vector<String>{"Front", "Mid", "Seat", "Picture"}));

            // One by one and the middle one first: the file holds an order that the live list never had
            ASSERT_EQ(Apply(PrefabApplyRequest::OfItem(ItemOf(hud, "UICanvasComponent Plate/Mid element added"))).applied, 1u);
            ASSERT_EQ(ElementNames(PlateChildren(Node("HudTwo"))), (Vector<String>{"Mid", "Seat", "Picture"}));
            const PrefabApplyResult rest = Apply(PrefabApplyRequest::OfNode(hud));

            EXPECT_TRUE(rest.error.empty()) << rest.error.c_str();
            EXPECT_EQ(rest.applied, 2u) << DescribeResult(rest).c_str();
            EXPECT_EQ(ElementNames(PlateChildren(Node("HudTwo"))), (Vector<String>{"Front", "Mid", "Seat", "Picture"}));
            EXPECT_EQ(ElementNames(PlateChildren(Node("HudTwo"))[3]->children), Vector<String>{"Below"});
            EXPECT_TRUE(Labels(hud).empty());
        }

        TEST_F(PrefabApplyStructureTest, AnElementAndAUiComponentAPersonRemovedAreGoneFromTheFileAndAPartAddedIsIn) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& hud = Node("Hud");
            ASSERT_TRUE(history.InsertListElement(*_scene, CanvasOf(hud), "elements[0].components", {}, "UIImageComponent").has_value());
            ASSERT_TRUE(history.RemoveListElement(*_scene, CanvasOf(hud), "elements[0].children[1].components", 0).has_value());
            ASSERT_TRUE(history.RemoveListElement(*_scene, CanvasOf(hud), "elements[0].children", 0).has_value());

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(hud));

            EXPECT_EQ(result.applied, 3u) << DescribeResult(result).c_str();
            const Vector<IntrusivePtr<UIElement>>& children = PlateChildren(Node("HudTwo"));
            EXPECT_EQ(ElementNames(children), Vector<String>{"Picture"});
            EXPECT_TRUE(Require(At(children, 0)).components.empty());
            EXPECT_EQ(Require(At(CanvasOf(Node("HudTwo"))._elements, 0)).components.size(), 1u);
            EXPECT_TRUE(Labels(hud).empty());
        }

        TEST_F(PrefabApplyStructureTest, APartAddedToAnElementOfTheFileIsWrittenIntoIt) {
            SceneNode& hud = Node("Hud");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().InsertListElement(*_scene, CanvasOf(hud), "elements[0].children[0].components", {}, "UIImageComponent").has_value());

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(hud));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            EXPECT_EQ(Require(At(PlateChildren(Node("HudTwo")), 0)).components.size(), 1u);
        }

        TEST_F(PrefabApplyStructureTest, ACanvasWithASourceTakesNoElementIntoTheNodeFile) {
            SceneNode& sourced = Node("Sourced");
            AddElement(sourced, "elements", {}, "Extra");
            const String before = Text("Sourced");

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(sourced));

            EXPECT_EQ(result.applied, 0u);
            EXPECT_TRUE(Mentions(result.skipped, "belong to its screen file")) << DescribeResult(result).c_str();
            EXPECT_EQ(Text("Sourced"), before);
        }

        TEST_F(PrefabApplyStructureTest, AMixOfEveryKindAndAFieldIsOneSaveOfTheFileAndLeavesNoItemOfTheInstance) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& one = Node("One");
            ASSERT_TRUE(history.AddComponent(*_scene, one, New<ClickableComponent>()));
            ASSERT_TRUE(history.RemoveComponent(*_scene, one, "ClipRectComponent"));
            ASSERT_NE(history.AddNode(*_scene, "Star"_intern, &one), nullptr);
            ASSERT_TRUE(history.RemoveNode(*_scene, Below(one, "Dot")));
            EditX(one, kNewX);

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(one));

            EXPECT_TRUE(result.error.empty()) << result.error.c_str();
            EXPECT_EQ(result.applied, 5u) << DescribeResult(result).c_str();
            EXPECT_EQ(result.files, Vector<String>{"nodes/Badge"}) << "one save of the file";
            const NodeFileDocument* const document = DocumentOf("Badge");
            ASSERT_NE(document, nullptr);
            EXPECT_EQ(document->PeekHistory().GetStepCount(), 5u);
            EXPECT_FALSE(document->HasUnsavedEdits());
            EXPECT_TRUE(Contains(Text("Badge"), R"(<component type="TransformComponent" y="0" x="50" />)"));
            EXPECT_TRUE(Contains(Text("Badge"), "where it stands"));
            EXPECT_TRUE(Contains(Text("Badge"), "the tint"));
            EXPECT_TRUE(Labels(one).empty());
            EXPECT_EQ(XOf(Node("Two")), kNewX);
            EXPECT_EQ(ChildNames(Node("Two")), (Vector<String>{"Pin", "Star"}));
        }

        TEST_F(PrefabApplyStructureTest, AnItemBelowANestedInstanceIsSkippedWithTheTextAndTheOthersAreWritten) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& panel = Node("Panel");
            ASSERT_TRUE(history.AddComponent(*_scene, panel, New<ClickableComponent>()));
            ASSERT_TRUE(history.AddComponent(*_scene, Below(panel, "Inner"), New<ClickableComponent>()));

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(panel));

            EXPECT_EQ(result.applied, 1u) << DescribeResult(result).c_str();
            ASSERT_EQ(result.skipped.size(), 1u);
            EXPECT_TRUE(Mentions(result.skipped, "another node file")) << DescribeResult(result).c_str();
            EXPECT_TRUE(Contains(Text("Panel"), "ClickableComponent"));
            EXPECT_FALSE(Contains(Text("Leaf"), "ClickableComponent"));
        }

        TEST_F(PrefabApplyStructureTest, AnInstanceAddedInTheSceneIsTheBaseOfItsOwnItemsAndTheyGoIntoItsOwnFile) {
            SceneNode& one = Node("One");
            SceneNode& tag = AddInstance(one, "nodes/Leaf", "Tag");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().AddComponent(*_scene, tag, New<ClickableComponent>()));
            EditX(tag, kNewX);
            const String badge = Text("Badge");

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfNode(tag));

            EXPECT_EQ(result.applied, 2u) << DescribeResult(result).c_str();
            EXPECT_EQ(result.files, Vector<String>{"nodes/Leaf"});
            EXPECT_TRUE(Contains(Text("Leaf"), "ClickableComponent"));
            EXPECT_TRUE(Contains(Text("Leaf"), R"(x="50")"));
            EXPECT_EQ(Text("Badge"), badge);
        }

        TEST_F(PrefabApplyStructureTest, DuringAPlayNothingIsWritten) {
            SceneNode& one = Node("One");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().AddComponent(*_scene, one, New<ClickableComponent>()));
            const InstanceOverride item = ItemOf(one, "ClickableComponent added");
            const String before = Text("Badge");
            CoreManager::GetPlaySession().Reset();

            const PrefabApplyResult result = Apply(PrefabApplyRequest::OfItem(item));

            EXPECT_FALSE(result.error.empty());
            EXPECT_EQ(result.applied, 0u);
            EXPECT_EQ(Text("Badge"), before);
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackAnApplyOfAFieldGivesBackTheFileTheInstancesAndTheOverrideWithItsKey) {
            SceneNode& one = Node("One");
            const uint64_t id = one.GetRuntimeId();
            EditX(one, kNewX);

            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("One", "Badge"));

            EXPECT_EQ(Node("One").GetRuntimeId(), id) << "a selection by runtime id survives";
            EXPECT_EQ(XOf(Node("One")), kNewX);
            EXPECT_EQ(XOf(Node("Two")), IsUntouched() ? kNewX : 10.0f) << "only a second apply of the helper writes it again";
        }

        TEST_F(PrefabApplyStructureTest, TheInstancesFollowTheOldFileAgainAndTheEditedOneHasItsOverrideBack) {
            SceneNode& one = Node("One");
            EditX(one, kNewX);
            PrefabApplyResult applied = Apply(PrefabApplyRequest::OfNode(one));
            ASSERT_EQ(XOf(Node("Two")), kNewX);
            ASSERT_TRUE(Labels(Node("One")).empty());

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
            EXPECT_EQ(XOf(Node("Two")), 10.0f);
            EXPECT_EQ(XOf(Node("Mine")), kMineX);
            EXPECT_EQ(XOf(Node("One")), kNewX);
            EXPECT_EQ(Labels(Node("One")), Vector<String>{"TransformComponent.x"});
            EXPECT_EQ(undone.files, Vector<String>{"nodes/Badge"});
            EXPECT_GT(undone.replaced, 0u);
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackTheApplyOfAComponentAddedGivesBackTheFile) {
            SceneNode& one = Node("One");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().AddComponent(*_scene, one, New<ClickableComponent>()));

            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("One", "Badge"));
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackTheApplyOfAComponentRemovedGivesBackTheFileAndTheComponent) {
            SceneNode& two = Node("Two");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().RemoveComponent(*_scene, two, "ClipRectComponent"));

            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("Two", "Badge"));
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackTheApplyOfAChildAddedGivesBackTheFile) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& one = Node("One");
            const IntrusivePtr<SceneNode> star = history.AddNode(*_scene, "Star"_intern, &one, 1);
            ASSERT_NE(star, nullptr);
            ASSERT_TRUE(history.AddComponent(*_scene, *star, New<ClickableComponent>()));

            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("One", "Badge"));
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackTheApplyOfAChildRemovedGivesBackTheFileAndTheChild) {
            SceneNode& two = Node("Two");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().RemoveNode(*_scene, Below(two, "Dot")));

            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("Two", "Badge"));
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackTheApplyOfAChildMovedGivesBackTheFileAndTheOrder) {
            SceneNode& one = Node("One");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().MoveNode(*_scene, Below(one, "Dot"), &one));

            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("One", "Badge"));
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackTheApplyOfElementsAndPartsGivesBackTheFile) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& hud = Node("Hud");
            AddElement(hud, "elements[0].children", 0, "Front");
            ASSERT_TRUE(history.InsertListElement(*_scene, CanvasOf(hud), "elements[0].children[1].components", {}, "UIImageComponent").has_value());
            ASSERT_TRUE(history.RemoveListElement(*_scene, CanvasOf(hud), "elements[0].children[2].components", 0).has_value());
            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("Hud", "Screen"));
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackTheApplyOfAWholeCanvasGivesBackTheFile) {
            SceneNode& twins = Node("Twins");
            AddElement(twins, "elements", {}, "Extra");
            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("Twins", "Twins"));
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackAMixOfEveryKindOfOneFileIsOneJump) {
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            SceneNode& one = Node("One");
            ASSERT_TRUE(history.AddComponent(*_scene, one, New<ClickableComponent>()));
            ASSERT_TRUE(history.RemoveComponent(*_scene, one, "ClipRectComponent"));
            ASSERT_NE(history.AddNode(*_scene, "Star"_intern, &one), nullptr);
            ASSERT_TRUE(history.RemoveNode(*_scene, Below(one, "Dot")));
            EditX(one, kNewX);

            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("One", "Badge"));
        }

        TEST_P(PrefabApplyUndoBetweenTest, TakingBackTheApplyOfAnInstanceAddedInTheSceneGivesItsOwnFileAndItsItemsBack) {
            SceneNode& one = Node("One");
            SceneNode& tag = AddInstance(one, "nodes/Leaf", "Tag");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().AddComponent(*_scene, tag, New<ClickableComponent>()));
            EditX(tag, kNewX);

            ASSERT_NO_FATAL_FAILURE(ExpectApplyAndUndoRestore("Tag", "Leaf"));
        }

        TEST_F(PrefabApplyStructureTest, TwoAppliesAreTakenBackInTheReverseOrderAndTheFirstOneRefusesToGoFirst) {
            SceneNode& one = Node("One");
            EditX(one, kNewX);
            PrefabApplyResult first = Apply(PrefabApplyRequest::OfNode(one));
            const String afterFirst = Text("Badge");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().AddComponent(*_scene, Node("One"), New<ClickableComponent>()));
            PrefabApplyResult second = Apply(PrefabApplyRequest::OfNode(Node("One")));
            ASSERT_EQ(second.applied, 1u) << DescribeResult(second).c_str();
            const String afterSecond = Text("Badge");

            const PrefabUndoResult early = Undo(first);

            EXPECT_TRUE(Contains(early.error, "changed since"));
            EXPECT_EQ(Text("Badge"), afterSecond) << "nothing changed";
            ASSERT_FALSE(first.undo.Empty());
            EXPECT_TRUE(Undo(second).error.empty());
            EXPECT_EQ(Text("Badge"), afterFirst);
            EXPECT_TRUE(Undo(first).error.empty());
            EXPECT_EQ(XOf(Node("Two")), 10.0f);
        }

        TEST_F(PrefabApplyStructureTest, AnUndoAfterTheDocumentWasEditedIsRefusedWithNothingChanged) {
            SceneNode& one = Node("One");
            EditX(one, kNewX);
            PrefabApplyResult applied = Apply(PrefabApplyRequest::OfNode(one));
            NodeFileDocument* const document = DocumentOf("Badge");
            ASSERT_NE(document, nullptr);
            ASSERT_TRUE(document->Undo().has_value());
            const String fingerprint = Fingerprint();

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(Contains(undone.error, "changed since")) << undone.error.c_str();
            EXPECT_EQ(Fingerprint(), fingerprint);
            EXPECT_FALSE(applied.undo.Empty()) << "the record stays for the caller to drop";
        }

        TEST_F(PrefabApplyStructureTest, AnApplyIntoAFullHistoryIsTakenBackAndALaterWriteRefusesThat) {
            NodeFileDocument* const document = DocumentOf("Badge");
            ASSERT_NE(document, nullptr);
            ASSERT_NO_FATAL_FAILURE(FillHistory(*document));
            const String before = Text("Badge");
            SceneNode& one = Node("One");
            ASSERT_TRUE(CoreManager::GetSceneEditHistory().AddComponent(*_scene, one, New<ClickableComponent>()));
            EditX(one, kNewX);
            PrefabApplyResult applied = Apply(PrefabApplyRequest::OfNode(one));
            ASSERT_EQ(applied.applied, 2u) << DescribeResult(applied).c_str();
            ASSERT_NE(Text("Badge"), before);

            // The position of a full history does not move with a write
            const auto setLayer = [](NodeFormEdit& edit) -> StructureEdit {
                edit.node.append_attribute("layer").set_value(1);
                return {};
            };
            ASSERT_TRUE(document->ChangeForm({}, setLayer, "Layer").has_value());
            const PrefabUndoResult refused = Undo(applied);
            EXPECT_TRUE(Contains(refused.error, "changed since")) << refused.error.c_str();
            ASSERT_FALSE(applied.undo.Empty());
            ASSERT_TRUE(document->Undo().has_value());

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_TRUE(undone.error.empty()) << undone.error.c_str();
            EXPECT_EQ(Text("Badge"), before);
            EXPECT_EQ(XOf(Node("Two")), 10.0f);
        }

        TEST_F(PrefabApplyStructureTest, NothingAppliedLeavesNoRecordAndAnUndoOfNoneSaysSo) {
            SceneNode& mine = Node("Mine");
            mine.AddComponent(New<ClickableComponent>());

            PrefabApplyResult none = Apply(PrefabApplyRequest::OfNode(mine));

            EXPECT_EQ(none.applied, 0u);
            EXPECT_TRUE(none.undo.Empty());
            EXPECT_FALSE(Undo(none).error.empty());
        }

        TEST_F(PrefabApplyStructureTest, AnUndoDuringAPlayIsRefused) {
            SceneNode& one = Node("One");
            EditX(one, kNewX);
            PrefabApplyResult applied = Apply(PrefabApplyRequest::OfNode(one));
            const String before = Text("Badge");
            CoreManager::GetPlaySession().Reset();

            const PrefabUndoResult undone = Undo(applied);

            EXPECT_FALSE(undone.error.empty());
            EXPECT_EQ(Text("Badge"), before);
            EXPECT_FALSE(applied.undo.Empty());
        }

        INSTANTIATE_TEST_SUITE_P(Cells, PrefabApplyUndoBetweenTest, ::testing::ValuesIn(kBetween), [](const ::testing::TestParamInfo<Between>& info) {
            const StringView name = EnumUtils<Between>::ToString(info.param);
            return std::string(name.data(), name.size());  //-NoStd: gtest takes the name of a case as a std::string
        });

    }  // namespace

}  // namespace BECore::Tests
