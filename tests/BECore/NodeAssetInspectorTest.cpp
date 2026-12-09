// The window of a node file: the view of the document and the translation of an edit of the view into writes of the document, with no ImGui.

#include <BECore/ComponentEditStateTest.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/Diff/ReflectedPatch.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/NodeFileEdits.h>
#include <Widgets/AssetInspector/NodeFileView.h>
#include <Widgets/SceneEditor/InspectorNumbers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kNode = R"(<node name="Box" layer="1" contentVersion="{}">
  <components>
    <component type="TransformComponent" x="10" y="20" />
    <component type="EditProbeComponent" number="5" title="hello" set="3" />
    <component type="QuadRendererComponent">
      <color r="1" g="2" b="3" a="4" />
    </component>
  </components>
  <children>
    <node name="Lid" />
    <node name="Tag" layer="2" />
  </children>
</node>
)";

        constexpr const char* kNesting = R"(<node name="Box" contentVersion="{}">
  <children>
    <node ref="nodes/Badge" />
    <node ref="nodes/Twins" />
  </children>
</node>
)";

        constexpr const char* kBadge = R"(<node name="Badge" contentVersion="{}"><components><component type="TransformComponent" x="1" y="2"/></components></node>)";

        constexpr const char* kTwins = R"(<node name="Twins" contentVersion="{}"><children><node name="Dot"/><node name="Dot"/></children></node>)";

        constexpr StringView kProbe = "EditProbeComponent";
        constexpr StringView kTransform = "TransformComponent";

        template <typename T>
        T& Component(SceneNode& node) {
            T* const component = node.GetComponent<T>().Get();
            EXPECT_NE(component, nullptr);
            return *component;
        }

        String Replaced(String text, StringView from, StringView to) {
            const size_t found = text.find(from.data(), 0, from.size());
            if (found == String::npos) {
                ADD_FAILURE() << "no '" << String(from).c_str() << "' in the text";
                return text;
            }
            text.replace(found, from.size(), to.data(), to.size());
            return text;
        }

        /// The paths of the writes, in order
        Vector<String> PathsOf(const Vector<ContentWrite>& writes) {
            Vector<String> paths;
            for (const ContentWrite& write : writes) {
                paths.push_back(write.path);
            }
            return paths;
        }

    }  // namespace

    class NodeAssetInspectorTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _folder = TestTempDirectory("BagiEngineNodeAssetInspectorTest");
            RemoveDirectory(_folder);
            WriteFile(NodePath("Box"), Format(kNode, kContentVersion));
            _fileSystem.AddContentRoot(_folder / "root");
        }

        void TearDown() override {
            RemoveDirectory(_folder);
        }

        Path NodePath(StringView name) const {
            return _folder / "root" / "config" / "nodes" / Path(Format("{}.xml", name));
        }

        /// The document of nodes/Box, read once. Use through ASSERT_NO_FATAL_FAILURE
        void Start() {
            _fileSystem.Initialize();
            _document = MakeUnique<NodeFileDocument>(_fileSystem, "nodes/Box"_intern);
            ASSERT_TRUE(_document->Refresh().has_value());
        }

        /// The box becomes a node that nests the badge and the twins. Use through ASSERT_NO_FATAL_FAILURE
        void StartNesting() {
            WriteFile(NodePath("Box"), Format(kNesting, kContentVersion));
            WriteFile(NodePath("Badge"), Format(kBadge, kContentVersion));
            WriteFile(NodePath("Twins"), Format(kTwins, kContentVersion));
            ASSERT_NO_FATAL_FAILURE(Start());
        }

        /// Makes the view and selects the node at @p path below the root; the root for an empty path
        SceneNode& SelectNode(StringView path) {
            _view.Sync(*_document);
            SceneNode* node = _view.GetRoot();
            if (!path.empty()) {
                const auto found = FindSceneNodeByPath(*_view.GetRoot(), path);
                EXPECT_TRUE(found.has_value() && *found != nullptr) << String(path).c_str();
                node = found ? *found : nullptr;
            }
            _view.Select(node);
            return *_view.GetSelected();
        }

        /// What the document holds, as a view of it: another read, so a saved file shows too
        IntrusivePtr<SceneNode> Held() {
            return _document->MakeView();
        }

        String Save() {
            const auto saved = _document->Save();
            if (!saved) {
                ADD_FAILURE() << saved.error().message.c_str();
            }
            return ReadFile(NodePath("Box"));
        }

        Path _folder;
        FileSystem _fileSystem;
        UniquePtr<NodeFileDocument> _document;
        NodeFileView _view;
    };

    TEST_F(NodeAssetInspectorTest, ViewIsMadeAgainOnlyWhenTheRevisionMoves) {
        ASSERT_NO_FATAL_FAILURE(Start());
        EXPECT_EQ(_view.GetRoot(), nullptr);

        EXPECT_TRUE(_view.Sync(*_document));
        SceneNode* const root = _view.GetRoot();
        ASSERT_NE(root, nullptr);
        ASSERT_NE(_view.GetReferenceRoot(), nullptr);
        EXPECT_NE(root, _view.GetReferenceRoot());
        const uint64_t generation = _view.GetGeneration();

        EXPECT_FALSE(_view.Sync(*_document));
        EXPECT_EQ(_view.GetRoot(), root);
        EXPECT_EQ(_view.GetGeneration(), generation);

        // What the widgets changed stays while the document does not move
        Component<TransformComponent>(*root).SetPosition2D({99.0f, 1.0f});
        EXPECT_FALSE(_view.Sync(*_document));
        EXPECT_EQ(Component<TransformComponent>(*_view.GetRoot()).GetPosition2D().x, 99.0f);
        EXPECT_EQ(Component<TransformComponent>(*_view.GetReferenceRoot()).GetPosition2D().x, 10.0f);

        const ContentAddress address{"x", {}, String(kTransform), 0};
        ASSERT_TRUE(_document->Set(address, PropertyValue(std::in_place_type<int64_t>, 7)).has_value());
        EXPECT_TRUE(_view.Sync(*_document));
        EXPECT_EQ(Component<TransformComponent>(*_view.GetRoot()).GetPosition2D().x, 7.0f);
        EXPECT_EQ(Component<TransformComponent>(*_view.GetReferenceRoot()).GetPosition2D().x, 7.0f);
        EXPECT_GT(_view.GetGeneration(), generation);

        _view.Invalidate();
        EXPECT_EQ(_view.GetRoot(), nullptr);
        EXPECT_TRUE(_view.Sync(*_document));
    }

    TEST_F(NodeAssetInspectorTest, ViewOfAnotherDocumentIsMadeAgain) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ASSERT_TRUE(_view.Sync(*_document));
        NodeFileDocument other(_fileSystem, "nodes/Box"_intern);
        ASSERT_TRUE(other.Refresh().has_value());

        EXPECT_TRUE(_view.Sync(other));
        EXPECT_FALSE(_view.Sync(other));
    }

    TEST_F(NodeAssetInspectorTest, ViewKeepsTheSelectionByPathAndFallsBackToTheRoot) {
        ASSERT_NO_FATAL_FAILURE(Start());
        SceneNode& tag = SelectNode("Tag");
        EXPECT_EQ(tag.GetName(), "Tag"_intern);
        ASSERT_NE(_view.GetSelectedReference(), nullptr);
        EXPECT_EQ(_view.GetSelectedReference()->GetName(), "Tag"_intern);
        EXPECT_EQ(_view.FindReference(tag), _view.GetSelectedReference());

        ASSERT_TRUE(_document->Set({"layer", {SceneNodeRef{"Lid", 0}}, {}, 0}, PropertyValue(std::in_place_type<int64_t>, 4)).has_value());
        EXPECT_TRUE(_view.Sync(*_document));
        EXPECT_EQ(_view.GetSelected()->GetName(), "Tag"_intern);
        EXPECT_EQ(_view.GetSelectedReference()->GetName(), "Tag"_intern);
        EXPECT_NE(_view.GetSelected(), &tag);

        // The file is written by another one without the node
        const String text = Replaced(ReadFile(NodePath("Box")), R"(<node name="Tag" layer="2" />)", "");
        ASSERT_TRUE(_document->Save().has_value());
        WriteFile(NodePath("Box"), text);
        ASSERT_TRUE(_document->Refresh().has_value());
        EXPECT_TRUE(_view.Sync(*_document));
        EXPECT_EQ(_view.GetSelected(), _view.GetRoot());
        EXPECT_EQ(_view.GetSelectedReference(), _view.GetReferenceRoot());

        // A node that is in no tree of the view selects the root
        _view.Select(_view.GetRoot()->GetChildren().front().Get());
        EXPECT_EQ(_view.GetSelected()->GetName(), "Lid"_intern);
        const IntrusivePtr<SceneNode> stranger = Held();
        _view.Select(stranger.Get());
        EXPECT_EQ(_view.GetSelected(), _view.GetRoot());
    }

    TEST_F(NodeAssetInspectorTest, ViewKnowsInstancesAndAddressesComponents) {
        ASSERT_NO_FATAL_FAILURE(StartNesting());
        SceneNode& root = SelectNode({});
        SceneNode& badge = SelectNode("Badge");
        SceneNode& dot = SelectNode("Twins/Dot[1]");

        EXPECT_FALSE(NodeFileView::IsInstance(root));
        EXPECT_TRUE(NodeFileView::IsInstance(badge));
        EXPECT_TRUE(NodeFileView::IsInstance(dot)) << "below an instance";

        const ContentAddress rootAddress = NodeFileView::AddressOf(root);
        EXPECT_FALSE(rootAddress.node.has_value());
        EXPECT_FALSE(rootAddress.component.has_value());
        const ContentAddress component = NodeFileView::AddressOf(badge, badge.GetComponent<TransformComponent>().Get());
        ASSERT_TRUE(component.node.has_value());
        EXPECT_EQ(component.node->path, "Badge");
        EXPECT_EQ(component.component, Optional<String>(String(kTransform)));
        EXPECT_EQ(component.index, 0u);
        EXPECT_EQ(NodeFileView::AddressOf(dot).node->path, "Twins/Dot[1]");
    }

    TEST_F(NodeAssetInspectorTest, EditsAnUnchangedComponentGivesNoWrites) {
        ASSERT_NO_FATAL_FAILURE(Start());
        SceneNode& box = SelectNode({});

        for (size_t i = 0; i < box.GetComponents().size(); ++i) {
            const auto writes = NodeFileEdits::CollectWrites(*_view.GetSelectedReference()->GetComponents()[i], *box.GetComponents()[i]);
            ASSERT_TRUE(writes.has_value());
            EXPECT_TRUE(writes->empty());
        }
        EXPECT_TRUE(NodeFileEdits::Apply(*_document, _view).has_value());
        EXPECT_FALSE(_document->HasUnsavedEdits());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
    }

    TEST_F(NodeAssetInspectorTest, EditsOfEachKindOfLeafBecomeTheWritesTheDocumentTakes) {
        ASSERT_NO_FATAL_FAILURE(Start());
        SceneNode& box = SelectNode({});
        EditProbeComponent& probe = Component<EditProbeComponent>(box);
        probe.speed = 2.5f;
        probe.mode = EditProbeMode::Fast;
        probe.title = "changed";
        probe.inner.count = 9;
        Component<QuadRendererComponent>(box)._color = Color{9, 8, 7, 6};

        const auto writes = NodeFileEdits::CollectWrites(Component<EditProbeComponent>(*_view.GetSelectedReference()), probe);
        ASSERT_TRUE(writes.has_value()) << writes.error().c_str();
        EXPECT_EQ(PathsOf(*writes), (Vector<String>{"speed", "title", "mode", "inner.count"}));

        ASSERT_TRUE(NodeFileEdits::Apply(*_document, _view).has_value());
        EXPECT_EQ(_document->PeekHistory().GetStepCount(), 2u) << "the probe and the quad are two components";
        const String saved = Save();
        EXPECT_NE(saved.find(R"(title="changed")"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("Fast"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(r="9")"), String::npos) << saved.c_str();
        const IntrusivePtr<SceneNode> held = Held();
        EXPECT_EQ(held->GetComponent<EditProbeComponent>()->speed, 2.5f);
        EXPECT_EQ(held->GetComponent<EditProbeComponent>()->inner.count, 9);
    }

    TEST_F(NodeAssetInspectorTest, EditsOfTheLayerAndOfTheEnabledFlagAreWrites) {
        ASSERT_NO_FATAL_FAILURE(Start());
        SceneNode& box = SelectNode({});
        box.SetLayer(5);
        Component<EditProbeComponent>(box).SetEnabled(false);

        const auto written = NodeFileEdits::Apply(*_document, _view);

        ASSERT_TRUE(written.has_value()) << written.error().c_str();
        const IntrusivePtr<SceneNode> held = Held();
        EXPECT_EQ(held->GetLayer(), 5);
        EXPECT_FALSE(held->GetComponent<EditProbeComponent>()->IsEnabled());
        const String saved = Save();
        EXPECT_NE(saved.find(R"(layer="5")"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(enabled="false")"), String::npos) << saved.c_str();
    }

    TEST_F(NodeAssetInspectorTest, EditsOfATransformWriteTheRotationLeavesInOneStepAndReloadAsTheSameAngles) {
        ASSERT_NO_FATAL_FAILURE(Start());
        SceneNode& box = SelectNode({});
        TransformComponent& transform = Component<TransformComponent>(box);
        const Span<const InspectorNumber> numbers = InspectorNumbersOf(transform, /*keepSpatial=*/true);
        ASSERT_EQ(numbers.size(), 9u);
        // Position x, then the three angles, as the inspector writes them
        numbers[0].set(transform, 33.0f);
        numbers[3].set(transform, 20.0f);
        numbers[4].set(transform, 30.0f);
        numbers[5].set(transform, 40.0f);
        const Quat written = transform.GetRotation();

        const auto applied = NodeFileEdits::Apply(*_document, _view);

        ASSERT_TRUE(applied.has_value()) << applied.error().c_str();
        ASSERT_EQ(_document->PeekHistory().GetStepCount(), 1u);
        Save();
        NodeFileDocument reloaded(_fileSystem, "nodes/Box"_intern);
        ASSERT_TRUE(reloaded.Refresh().has_value());
        const IntrusivePtr<SceneNode> held = reloaded.MakeView();
        const TransformComponent& back = *held->GetComponent<TransformComponent>();
        EXPECT_EQ(back.GetPosition2D().x, 33.0f);
        EXPECT_NEAR(back.GetRotation().x, written.x, 1e-5f);
        EXPECT_NEAR(back.GetRotation().y, written.y, 1e-5f);
        EXPECT_NEAR(back.GetRotation().z, written.z, 1e-5f);
        EXPECT_NEAR(back.GetRotation().w, written.w, 1e-5f);
        const Vec3 angles = back.GetRotation().Normalized().ToEuler() * (180.0f / 3.14159265f);
        EXPECT_NEAR(angles.x, 20.0f, 1e-3f);
        EXPECT_NEAR(angles.y, 30.0f, 1e-3f);
        EXPECT_NEAR(angles.z, 40.0f, 1e-3f);

        EXPECT_EQ(_document->Undo().value(), EditResult::Applied);
        EXPECT_EQ(Held()->GetComponent<TransformComponent>()->GetPosition2D().x, 10.0f);
    }

    TEST_F(NodeAssetInspectorTest, EditsThatAreNoLeafAreRefusedWithThePathAndWriteNothing) {
        ASSERT_NO_FATAL_FAILURE(Start());
        SceneNode& box = SelectNode({});
        EditProbeComponent& probe = Component<EditProbeComponent>(box);
        probe.number = 6;  // a leaf that would go

        const auto expectRefused = [&](StringView path, auto&& edit) {
            _view.Invalidate();
            SelectNode({});
            EditProbeComponent& edited = Component<EditProbeComponent>(*_view.GetSelected());
            edit(edited);
            const auto applied = NodeFileEdits::Apply(*_document, _view);
            ASSERT_FALSE(applied.has_value()) << String(path).c_str();
            EXPECT_NE(applied.error().find(path.data()), String::npos) << applied.error().c_str();
            EXPECT_FALSE(_document->HasUnsavedEdits());
            EXPECT_EQ(_document->PeekHistory().GetStepCount(), 0u);
        };

        expectRefused("values[2]", [](EditProbeComponent& edited) {
            edited.number = 6;
            edited.values.push_back(9);
        });
        expectRefused("values[1]", [](EditProbeComponent& edited) { edited.values.pop_back(); });
        expectRefused("unset", [](EditProbeComponent& edited) { edited.unset = 3; });
        expectRefused("set", [](EditProbeComponent& edited) { edited.set.reset(); });
        expectRefused("items[0]", [](EditProbeComponent& edited) { edited.items.push_back(New<EditProbeItem>()); });
    }

    TEST_F(NodeAssetInspectorTest, EditsBelowANestedInstanceAreItsOverrideAndOneNoOverrideCanSayIsRefused) {
        ASSERT_NO_FATAL_FAILURE(StartNesting());
        SceneNode& badge = SelectNode("Badge");
        Component<TransformComponent>(badge).SetPosition2D({5.0f, 2.0f});

        const auto applied = NodeFileEdits::Apply(*_document, _view);

        ASSERT_TRUE(applied.has_value()) << applied.error().c_str();
        const String saved = Save();
        EXPECT_NE(saved.find(R"(<node ref="nodes/Badge")"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(x="5")"), String::npos) << saved.c_str();

        SceneNode& dot = SelectNode("Twins/Dot[1]");
        dot.SetLayer(3);
        const auto refused = NodeFileEdits::Apply(*_document, _view);
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find("Edit its node file instead"), String::npos) << refused.error().c_str();
        EXPECT_FALSE(_document->HasUnsavedEdits());
    }

}  // namespace BECore::Tests
