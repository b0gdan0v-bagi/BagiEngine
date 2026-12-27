// The window of a node file: the view of the document and the translation of an edit of the view into writes of the document (no ImGui), then the window
// itself over the documents of a temp content root, in an ImGui context with no backend.

#include <BECore/ComponentEditStateTest.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/DockTabsTestSupport.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/Diff/ReflectedPatch.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/NodeFileDocumentSource.h>
#include <BECore/Scene/NodeFileWrites.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorRegistry.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/AssetInspector/NodeAssetInspector.h>
#include <Widgets/AssetInspector/NodeFileEdits.h>
#include <Widgets/AssetInspector/NodeFileView.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/InspectorNumbers.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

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

        constexpr ImVec2 kDisplaySize{1600.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kPauseFrames = 30;  // longer than ImGui's double click time
        constexpr int kSteadyFrames = 8;
        constexpr float kRowTolerance = 4.0f;  // how far the middles of a field and its name may be apart on one row
        constexpr const char* kBoxFile = "config/nodes/Box.xml";
        constexpr const char* kCrateFile = "config/nodes/Crate.xml";
        constexpr StringView kBoxId = "nodeFile:nodes/Box";
        constexpr StringView kDocument = R"({"document":"nodeFile:nodes/Box"})";
        constexpr StringView kSetX = R"({"document":"nodeFile:nodes/Box","component":"TransformComponent","path":"x","value":77})";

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
            _widget.Reset();
            _model.Reset();
            if (_index.IsArmed()) {
                _index.Disarm();
            }
            if (ImGui::GetCurrentContext() != nullptr) {
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
            }
            EditorUndoRegistry::GetInstance().FocusScene();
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

        /// The asset window widget with the editor's own inspector types over the documents of the node files of the test's root, in an ImGui context with
        /// no backend, wired as CoreManager wires the `doc_*` and the undo methods. Use through ASSERT_NO_FATAL_FAILURE
        void StartWindow() {
            _fileSystem.Initialize();
            _manager.Initialize();
            _nodes = MakeUnique<NodeFileDocumentSource>(_fileSystem, [this] { return &_manager; }, []() -> Scene* { return nullptr; });
            _nodesHandle = _documents.Add(*_nodes);
            _rowsHandle = _panels.Add([this](Vector<EditorDocumentState>& out) { _nodes->AppendUnsaved(out); });
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
            RegisterSceneUndoControl(_service, []() -> Scene* { return nullptr; }, _history, {&_documents, &_panels, [] { return true; }});

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetDocuments(_documents);
            _widget->GetHost().SetRegistry(_registry);
            _widget->SetControlService(_service);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        /// A frame of the editor as far as the asset windows see it
        void Frame(FunctionRef<void()> before) {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            before();
            _widget->Update();
            ImGui::Render();
        }

        void Frame() {
            Frame([] {});
        }

        void Settle(int frames = kSettleFrames) {
            for (int i = 0; i < frames; ++i) {
                Frame();
            }
        }

        /// Opens the asset and draws until its window stands
        AssetInspectorWindow& Open(StringView path) {
            const AssetOpenResult result = _widget->Open(path);
            EXPECT_NE(result.window, nullptr) << result.refusal.c_str();
            Settle();
            return Require(_widget->GetHost().Find(path));
        }

        AssetInspectorWindow* Window(StringView path) const {
            return _widget->GetHost().Find(path);
        }

        NodeAssetInspector& Inspector(StringView path) {
            AssetInspectorWindow& window = Require(Window(path));
            EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(NodeAssetInspector::kId).ToStringView());
            return *static_cast<NodeAssetInspector*>(window.inspector.get());
        }

        /// The first visible item of the window of the asset @p path whose label holds @p part
        const ImGuiItemRecord* Find(StringView path, StringView part) {
            const AssetInspectorWindow* const window = Window(path);
            if (window == nullptr) {
                return nullptr;
            }
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.window).starts_with(StringView(window->title)) && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        void ClickItem(const ImGuiItemRecord* item) {
            ASSERT_NE(item, nullptr);
            ClickAt(ImVec2(item->CenterX(), item->CenterY()));
        }

        /// Double-clicks the number field left of the name @p name, which opens it for typing with its number selected
        void EditNumber(StringView path, StringView name) {
            const ImGuiItemRecord* const label = Find(path, name);
            ASSERT_NE(label, nullptr);
            const ImGuiItemRecord* field = nullptr;
            for (const ImGuiItemRecord& item : _index.Items()) {
                const bool unnamed = item.label.empty() || item.label.find("##") == 0;
                if (item.visible && unnamed && item.window == label->window && item.CenterX() < label->CenterX() && item.CenterY() > label->CenterY() - kRowTolerance &&
                    item.CenterY() < label->CenterY() + kRowTolerance) {
                    field = &item;
                }
            }
            ASSERT_NE(field, nullptr);
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(field->CenterX(), field->CenterY());
            Frame();
            for (int click = 0; click < 2; ++click) {
                io.AddMouseButtonEvent(0, true);
                Frame();
                io.AddMouseButtonEvent(0, false);
                Frame();
            }
        }

        void ClickAt(ImVec2 point) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(point.x, point.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle(kPauseFrames);
        }

        void Click(StringView path, StringView part) {
            SCOPED_TRACE(String(part).c_str());
            ClickItem(Find(path, part));
        }

        void Run(PoolString command) {
            EditorCommandEvent::Emit(command);
            Settle();
        }

        /// Makes the window as large as the display, so no item of it is out of view
        void Enlarge(StringView path) {
            const String title = Require(Window(path)).title;
            Frame([&title] {
                ImGui::SetWindowPos(title.c_str(), ImVec2(0.0f, 0.0f));
                ImGui::SetWindowSize(title.c_str(), kDisplaySize);
            });
            Settle();
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallControlText(_service, 1, method, params);
        }

        /// Opens the header of every component of the selected node of the window of @p path
        void OpenHeaders(StringView path, const Vector<StringView>& types) {
            for (const StringView type : types) {
                Click(path, type);
            }
        }

        /// The raw value of @p property of @p component (of @p node below the root, the root for none) of the document @p id as a client reads it
        String ReadValue(StringView component, StringView property, StringView node = {}, StringView id = kBoxId) {
            const String where = node.empty() ? String() : Format(R"(,"node":"{}")", node);
            const ControlReply reply = Call("doc_get", Format(R"({{"document":"{}"{},"component":"{}","path":"{}"}})", id, where, component, property));
            return reply.IsOk() ? RawOf(reply.Result(), "value") : String(reply.ErrorCode());
        }

        /// Presses on @p item, moves @p pixels to the right over a few frames and leaves the button down; Release() lets go
        void Press(const ImGuiItemRecord* item, float pixels) {
            ASSERT_NE(item, nullptr);
            const ImVec2 start(item->CenterX(), item->CenterY());
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(start.x, start.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMousePosEvent(start.x + pixels, start.y);
            Settle();
        }

        void Release() {
            ImGui::GetIO().AddMouseButtonEvent(0, false);
            Settle(kPauseFrames);
        }

        /// Clicks into the text field @p part of the window of @p path, types @p text after what it shows and confirms with Enter
        void Type(StringView path, StringView part, const char* text) {
            Click(path, part);
            ImGuiIO& io = ImGui::GetIO();
            io.AddKeyEvent(ImGuiKey_End, true);
            Frame();
            io.AddKeyEvent(ImGuiKey_End, false);
            io.AddInputCharactersUTF8(text);
            Settle();
            io.AddKeyEvent(ImGuiKey_Enter, true);
            Frame();
            io.AddKeyEvent(ImGuiKey_Enter, false);
            Settle(kPauseFrames);
        }

        /// The ids of the rows of `editor_state` that are unsaved
        Vector<String> DirtyRows() const {
            Vector<String> ids;
            for (const EditorDocumentState& row : _panels.Collect()) {
                if (row.dirty) {
                    ids.push_back(row.id);
                }
            }
            return ids;
        }

        /// The x of the transform of the document @p id as a client reads it
        String ReadX(StringView id = kBoxId) {
            const ControlReply reply = Call("doc_get", Format(R"({{"document":"{}","component":"TransformComponent","path":"x"}})", id));
            return reply.IsOk() ? RawOf(reply.Result(), "value") : String(reply.ErrorCode());
        }

        Path _folder;
        FileSystem _fileSystem;
        UniquePtr<NodeFileDocument> _document;
        NodeFileView _view;
        ConfigManager _manager{_fileSystem};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        AssetInspectorRegistry _registry;
        ContentDocuments _documents;
        UniquePtr<NodeFileDocumentSource> _nodes;
        ContentDocumentsHandle _nodesHandle;
        EditorDocuments _panels;
        EditorDocumentsHandle _rowsHandle;
        SceneEditHistory _history;
        ControlService _service;
        IntrusivePtr<ConfigEditorPanelModel> _model;
        IntrusivePtr<AssetInspectorWidget> _widget;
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
            const auto writes = NodeFileWrites::CollectWrites(*_view.GetSelectedReference()->GetComponents()[i], *box.GetComponents()[i]);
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

        const auto writes = NodeFileWrites::CollectWrites(Component<EditProbeComponent>(*_view.GetSelectedReference()), probe);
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

    TEST_F(NodeAssetInspectorTest, TheFieldFilterWritesOnlyTheNamedFieldsAndIgnoresWhatElseDiffers) {
        ASSERT_NO_FATAL_FAILURE(Start());
        SceneNode& box = SelectNode({});
        EditProbeComponent& probe = Component<EditProbeComponent>(box);
        probe.speed = 2.5f;
        probe.title = "changed";
        probe.inner.count = 9;
        probe.values.push_back(9);  // a difference no leaf write says
        const EditProbeComponent& reference = Component<EditProbeComponent>(*_view.GetSelectedReference());

        const Vector<StringView> speed{"speed"};
        const auto one = NodeFileWrites::CollectWrites(reference, probe, Span<const StringView>(speed.data(), speed.size()));
        ASSERT_TRUE(one.has_value()) << one.error().c_str();
        EXPECT_EQ(PathsOf(*one), (Vector<String>{"speed"}));

        const Vector<StringView> two{"title", "inner"};
        const auto both = NodeFileWrites::CollectWrites(reference, probe, Span<const StringView>(two.data(), two.size()));
        ASSERT_TRUE(both.has_value()) << both.error().c_str();
        EXPECT_EQ(PathsOf(*both), (Vector<String>{"title", "inner.count"}));

        const Vector<StringView> list{"values"};
        const auto refused = NodeFileWrites::CollectWrites(reference, probe, Span<const StringView>(list.data(), list.size()));
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find("values"), String::npos) << refused.error().c_str();

        EXPECT_FALSE(NodeFileWrites::CollectWrites(reference, probe).has_value()) << "with no filter the list is still a refusal";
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

    TEST_F(NodeAssetInspectorTest, ADoubleClickOpensTheNodeWindowOverTheDocumentOfTheControlApi) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());

        const AssetInspectorWindow& window = Open(kBoxFile);

        EXPECT_EQ(window.inspectorId.ToStringView(), "nodeInspector");
        ASSERT_NE(Inspector(kBoxFile).GetDocument(), nullptr);
        EXPECT_NE(Find(kBoxFile, "Save"), nullptr);
        const ControlReply listed = Call("asset_inspectors");
        ASSERT_TRUE(listed.IsOk()) << listed.ErrorMessage().c_str();
        EXPECT_NE(String(listed.Result().Raw()).find(R"("inspector":"nodeInspector")"), String::npos) << listed.Text().data();
        // The same document, not a copy: an edit through the protocol is the window's
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        EXPECT_EQ(Inspector(kBoxFile).GetDocument(), _documents.Find(kBoxId));
    }

    TEST_F(NodeAssetInspectorTest, ADocSetShowsInTheWindowAsUnsavedAndItsSaveWritesTheFile) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        ASSERT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());

        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        Settle();

        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(DirtyRows(), (Vector<String>{String(kBoxId)}));
        EXPECT_NE(String(Call("asset_inspectors").Result().Raw()).find(R"("dirty":true)"), String::npos);
        ASSERT_EQ(ReadFile(NodePath("Box")), Format(kNode, kContentVersion));

        Click(kBoxFile, "Save");

        EXPECT_NE(ReadFile(NodePath("Box")).find(R"(x="77")"), String::npos);
        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_TRUE(DirtyRows().empty());
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 1u) << "a save keeps the steps";
    }

    TEST_F(NodeAssetInspectorTest, TheWindowIsTheUndoTargetAndClaimsTheSaveWhileItHasTheFocusAndShows) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        _manager.Initialize();
        _model = New<ConfigEditorPanelModel>();
        _model->Initialize();
        _model->UseConfigManager(&_manager);
        registry.FocusScene();
        const AssetInspectorWindow& window = Open(kBoxFile);
        const NodeAssetInspector& inspector = Inspector(kBoxFile);
        ASSERT_TRUE(registry.IsTarget(inspector));
        EXPECT_EQ(registry.GetTarget().GetDocumentName(), kBoxId);
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        Settle();

        Run(EditorCommandIds::kEditUndo);
        EXPECT_FALSE(inspector.HasUnsavedEdits());
        EXPECT_EQ(ReadX(), "10.0");
        Run(EditorCommandIds::kEditRedo);
        EXPECT_TRUE(inspector.HasUnsavedEdits());
        // The History panel steps the target by position
        EXPECT_EQ(registry.GetTarget().JumpTo(0), EditResult::Applied);
        EXPECT_EQ(registry.GetTarget().JumpTo(1), EditResult::Applied);
        EXPECT_TRUE(registry.GetTarget().TakesSteps());

        // The control API's undo takes the same step
        const ControlReply undone = Call("undo", kDocument);
        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(undone.Result(), "applied"), Optional<int64_t>(1));
        EXPECT_FALSE(inspector.HasUnsavedEdits());
        EXPECT_EQ(inspector.GetHistory().GetStepCount(), 1u);
        Run(EditorCommandIds::kEditRedo);
        ASSERT_TRUE(inspector.HasUnsavedEdits());

        EXPECT_FALSE(_model->RunCommand(PoolString(EditorCommandIds::kConfigSave).ToStringView(), "")) << "the window claims the chord";
        Run(EditorCommandIds::kConfigSave);
        EXPECT_NE(ReadFile(NodePath("Box")).find(R"(x="77")"), String::npos);

        Frame([&window] { ImGui::SetWindowCollapsed(window.title.c_str(), true); });
        Settle();
        EXPECT_TRUE(registry.IsSceneTarget());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_FALSE(inspector.HasUnsavedEdits()) << "nothing to undo: it was saved, and a hidden window takes no step";
        Frame([&window] { ImGui::SetWindowCollapsed(window.title.c_str(), false); });
        Settle();
        EXPECT_TRUE(registry.IsTarget(inspector));
        EXPECT_EQ(ReadX(), "77.0");
    }

    TEST_F(NodeAssetInspectorTest, AFocusedWindowWhoseFileIsRepairedBecomesTheUndoTarget) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        WriteFile(NodePath("Box"), Format(R"(<node ref="nodes/Crate" contentVersion="{}"/>)", kContentVersion));
        registry.FocusScene();
        Open(kBoxFile);
        ASSERT_EQ(Inspector(kBoxFile).GetDocument(), nullptr);
        ASSERT_TRUE(registry.IsSceneTarget());

        WriteFile(NodePath("Box"), Format(kNode, kContentVersion));
        Run(EditorCommandIds::kAssetBrowserRescan);

        ASSERT_TRUE(registry.IsTarget(Inspector(kBoxFile)));
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        Settle();
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ReadX(), "10.0");
    }

    TEST_F(NodeAssetInspectorTest, AWindowThatLostTheFocusTakesNoTargetWhenItsFileIsRepaired) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        WriteFile(NodePath("Box"), Format(R"(<node ref="nodes/Crate" contentVersion="{}"/>)", kContentVersion));
        registry.FocusScene();
        Open(kBoxFile);
        Frame([] { ImGui::SetWindowFocus(static_cast<const char*>(nullptr)); });
        Settle();

        WriteFile(NodePath("Box"), Format(kNode, kContentVersion));
        Run(EditorCommandIds::kAssetBrowserRescan);

        ASSERT_NE(Inspector(kBoxFile).GetDocument(), nullptr);
        EXPECT_TRUE(registry.IsSceneTarget());
    }

    TEST_F(NodeAssetInspectorTest, AnOpenSectionAsConfigKeepsTheTargetFromAFileThatBecomesEditableAbove) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        // A node file that is a reference is one the node inspector refuses and the config editor edits
        WriteFile(NodePath("Badge"), Format(kBadge, kContentVersion));
        WriteFile(NodePath("Box"), Format(R"(<node ref="nodes/Badge" contentVersion="{}"/>)", kContentVersion));
        _manager.Initialize();
        _model = New<ConfigEditorPanelModel>();
        _model->Initialize();
        _model->UseConfigManager(&_manager);
        const auto frame = [this] {
            Frame([this] {
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kDisplaySize);
                if (ImGui::Begin("files")) {
                    _widget->DrawDetail(PoolString::Intern(kBoxFile), AssetKind::Node);
                }
                ImGui::End();
            });
        };
        const auto settle = [&frame] {
            for (int i = 0; i < kSettleFrames; ++i) {
                frame();
            }
        };
        registry.FocusScene();
        settle();
        const ImGuiItemRecord* header = nullptr;
        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.visible && item.label.find("As config") != String::npos) {
                header = &item;
            }
        }
        ASSERT_NE(header, nullptr);
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(header->CenterX(), header->CenterY());
        frame();
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        settle();
        ASSERT_EQ(registry.GetTarget().GetDocumentName(), "Box");

        WriteFile(NodePath("Box"), Format(kNode, kContentVersion));
        EditorCommandEvent::Emit(EditorCommandIds::kAssetBrowserRescan);
        settle();

        EXPECT_NE(_documents.Open("config/nodes/Box.xml").value_or(nullptr), nullptr) << "the file above takes edits now";
        EXPECT_EQ(registry.GetTarget().GetDocumentName(), "Box");
    }

    TEST_F(NodeAssetInspectorTest, ClosingAWindowDropsNoEditAndAReopenShowsThemWithTheirSteps) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        Settle();
        const ImGuiWindow* const asset = ImGui::FindWindowByName(Require(Window(kBoxFile)).title.c_str());
        ASSERT_NE(asset, nullptr);
        const ImGuiID closeId = ImHashStr("#CLOSE", 0, asset->ID);
        const ImGuiItemRecord* close = nullptr;
        for (const ImGuiItemRecord& item : _index.Items()) {
            if (item.id == closeId) {
                close = &item;
            }
        }

        ClickItem(close);

        ASSERT_EQ(Window(kBoxFile), nullptr);
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget());
        EXPECT_EQ(DirtyRows(), (Vector<String>{String(kBoxId)}));
        Open(kBoxFile);
        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());
    }

    TEST_F(NodeAssetInspectorTest, AChangeOfTheFileOnDiskIsTakenInWithOrWithoutUnsavedEdits) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        WriteFile(NodePath("Box"), Replaced(Format(kNode, kContentVersion), R"(x="10")", R"(x="33")"));
        Run(EditorCommandIds::kAssetBrowserRescan);
        EXPECT_EQ(ReadX(), "33.0");
        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());

        // An edit moves onto the new file, whose steps are not the old ones
        ASSERT_TRUE(Call("doc_set", R"({"document":"nodeFile:nodes/Box","component":"TransformComponent","path":"y","value":5})").IsOk());
        Settle();
        ASSERT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        WriteFile(NodePath("Box"), Replaced(Format(kNode, kContentVersion), R"(<node name="Lid" />)", R"(<node name="Lid" layer="4" />)"));
        Run(EditorCommandIds::kAssetBrowserRescan);

        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 0u);
        EXPECT_EQ(ReadX(), "10.0");
        const ControlReply lid = Call("doc_get", R"({"document":"nodeFile:nodes/Box","node":"Lid","path":"layer"})");
        EXPECT_EQ(RawOf(lid.Result(), "value"), "4");

        // A file that no longer loads leaves the last state read, under the reason
        WriteFile(NodePath("Box"), "<node");
        Run(EditorCommandIds::kAssetBrowserRescan);
        EXPECT_FALSE(Inspector(kBoxFile).GetProblem().empty());
        EXPECT_FALSE(Inspector(kBoxFile).TakesSteps());
        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(ReadX(), "not_editable");
        WriteFile(NodePath("Box"), Format(kNode, kContentVersion));
        Run(EditorCommandIds::kAssetBrowserRescan);
        EXPECT_TRUE(Inspector(kBoxFile).GetProblem().empty());
        EXPECT_TRUE(Inspector(kBoxFile).TakesSteps());
    }

    TEST_F(NodeAssetInspectorTest, ADeletedFileKeepsTheWindowWithUnsavedEditsAndItsSaveSaysWhyItFailsUntilTheFileIsBack) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        Settle();
        RemoveFileIfPresent(NodePath("Box"));

        Run(EditorCommandIds::kAssetBrowserRescan);

        ASSERT_NE(Window(kBoxFile), nullptr);
        EXPECT_TRUE(Window(kBoxFile)->missing);
        EXPECT_EQ(_widget->Open(kBoxFile).outcome, AssetOpenOutcome::Raised);
        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        // The document patches the file that is there: with none it saves nothing, and keeps the edits
        Click(kBoxFile, "Save");
        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_FALSE(_fileSystem.Exists(kBoxFile));

        WriteFile(NodePath("Box"), Format(kNode, kContentVersion));
        Run(EditorCommandIds::kAssetBrowserRescan);
        EXPECT_FALSE(Window(kBoxFile)->missing);
        Click(kBoxFile, "Save");

        EXPECT_NE(ReadFile(NodePath("Box")).find(R"(x="77")"), String::npos);
        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());
    }

    TEST_F(NodeAssetInspectorTest, ADeletedCleanFileClosesItsWindowAndARenameDoesNotMoveAWindowWithUnsavedEdits) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        WriteFile(NodePath("Crate"), Format(kNode, kContentVersion));
        Open(kCrateFile);
        RemoveFileIfPresent(NodePath("Crate"));
        Run(EditorCommandIds::kAssetBrowserRescan);
        EXPECT_EQ(Window(kCrateFile), nullptr);

        Open(kBoxFile);
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        Settle();
        WriteFile(NodePath("Crate"), ReadFile(NodePath("Box")));
        RemoveFileIfPresent(NodePath("Box"));
        _widget->GetHost().Move(kBoxFile, kCrateFile);
        Settle();

        EXPECT_EQ(Window(kCrateFile), nullptr) << "the inspector holds its edits for the old path";
        ASSERT_NE(Window(kBoxFile), nullptr);
        EXPECT_TRUE(Window(kBoxFile)->missing);
        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
    }

    TEST_F(NodeAssetInspectorTest, AFileTheDocumentsRefuseShowsTheReasonTakesNoEditAndIsTriedAgainWhenItChanges) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        EditorUndoRegistry::GetInstance().FocusScene();
        // A node that is a reference has no content of its own to edit, and a file kept in both forms is no one's to edit
        WriteFile(NodePath("Crate"), Format(R"(<node ref="nodes/Box" contentVersion="{}"/>)", kContentVersion));
        WriteFile(NodePath("Twin"), Format(kNode, kContentVersion));
        WriteFile(_folder / "root" / "config" / "nodes" / "Twin.bin", "x");

        Open(kCrateFile);
        Open("config/nodes/Twin.xml");

        EXPECT_NE(Inspector(kCrateFile).GetRefusal().find("itself"), StringView::npos) << Inspector(kCrateFile).GetRefusal().data();
        EXPECT_NE(Inspector("config/nodes/Twin.xml").GetRefusal().find("both"), StringView::npos) << Inspector("config/nodes/Twin.xml").GetRefusal().data();
        for (const char* path : {kCrateFile, "config/nodes/Twin.xml"}) {
            EXPECT_EQ(Find(path, "Save"), nullptr) << path;
            EXPECT_EQ(Inspector(path).GetDocument(), nullptr) << path;
            EXPECT_FALSE(Inspector(path).HasUnsavedEdits()) << path;
            EXPECT_FALSE(Inspector(path).TakesSteps()) << path;
        }
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget()) << "a window with nothing to step leaves the target";

        WriteFile(NodePath("Crate"), Format(kNode, kContentVersion));
        Run(EditorCommandIds::kAssetBrowserRescan);

        EXPECT_TRUE(Inspector(kCrateFile).GetRefusal().empty());
        EXPECT_NE(Inspector(kCrateFile).GetDocument(), nullptr);
        EXPECT_NE(Find(kCrateFile, "Save"), nullptr);
    }

    TEST_F(NodeAssetInspectorTest, TwoNodeFileWindowsEditTheirOwnDocuments) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        WriteFile(NodePath("Crate"), Format(kNode, kContentVersion));
        Open(kCrateFile);
        Open(kBoxFile);  // on top of the other, which its Save would otherwise hide

        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        Settle();

        EXPECT_NE(Inspector(kBoxFile).GetDocument(), Inspector(kCrateFile).GetDocument());
        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_FALSE(Inspector(kCrateFile).HasUnsavedEdits());
        EXPECT_NE(Find(kCrateFile, "Save"), nullptr);
        Click(kBoxFile, "Save");
        EXPECT_NE(ReadFile(NodePath("Box")).find(R"(x="77")"), String::npos);
        EXPECT_EQ(ReadFile(NodePath("Crate")), Format(kNode, kContentVersion));
    }

    TEST_F(NodeAssetInspectorTest, SelectingANodeInTheTreeShowsItsComponentsAndTheRootStartsSelected) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        const NodeAssetInspector& inspector = Inspector(kBoxFile);
        ASSERT_NE(inspector.GetView().GetSelected(), nullptr);
        EXPECT_EQ(inspector.GetView().GetSelected(), inspector.GetView().GetRoot());
        EXPECT_NE(Find(kBoxFile, "TransformComponent"), nullptr);
        EXPECT_NE(Find(kBoxFile, "Lid"), nullptr) << "the root is open, so the nodes of the file show";

        Click(kBoxFile, "Tag");

        ASSERT_NE(inspector.GetView().GetSelected(), nullptr);
        EXPECT_EQ(inspector.GetView().GetSelected()->GetName(), "Tag"_intern);
        EXPECT_EQ(Find(kBoxFile, "TransformComponent"), nullptr) << "Tag has no components";
        EXPECT_FALSE(inspector.HasUnsavedEdits());
    }

    TEST_F(NodeAssetInspectorTest, TypingAValueAndLeavingTheFieldIsOneStepAndTheFileHoldsItAfterSave) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        EditorUndoRegistry::GetInstance().FocusScene();
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe}));
        ASSERT_EQ(ReadValue(kProbe, "title"), "\"hello\"");

        Click(kBoxFile, "title##");
        ImGui::GetIO().AddInputCharactersUTF8("!");
        Settle();
        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits()) << "nothing is written while the field is held";
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 0u);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
        Frame();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
        Settle(kPauseFrames);

        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 1u);
        const String typed = ReadValue(kProbe, "title");
        EXPECT_NE(typed, "\"hello\"");
        EXPECT_NE(typed.find('!'), String::npos) << typed.c_str();

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ReadValue(kProbe, "title"), "\"hello\"");
        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(ReadValue(kProbe, "title"), typed);

        Click(kBoxFile, "Save");
        EXPECT_NE(ReadFile(NodePath("Box")).find("hello!"), String::npos);
    }

    TEST_F(NodeAssetInspectorTest, ANumberTypedAndLeftByAnotherTabOfTheDockNodeIsOneStep) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        WriteFile(NodePath("Crate"), Format(kNode, kContentVersion));
        const String crate = Open(kCrateFile).title;
        const String box = Open(kBoxFile).title;
        DockAsTabs(box.c_str(), crate.c_str(), kDisplaySize);
        Settle();
        ClickAt(DockTabCenter(box.c_str()));
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe}));

        ASSERT_NO_FATAL_FAILURE(EditNumber(kBoxFile, "number##label_"));
        ImGui::GetIO().AddInputCharactersUTF8("42");
        Settle();
        ASSERT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 0u) << "the field still has the keyboard";

        ClickAt(DockTabCenter(crate.c_str()));

        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 1u);
        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(ReadValue(kProbe, "number"), "42");
    }

    TEST_F(NodeAssetInspectorTest, NumbersTypedOneAfterAnotherByTabAreAStepEach) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        EditorUndoRegistry::GetInstance().FocusScene();
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe}));
        const String speed = ReadValue(kProbe, "speed");

        ASSERT_NO_FATAL_FAILURE(EditNumber(kBoxFile, "number##label_"));
        ImGui::GetIO().AddInputCharactersUTF8("42");
        Settle();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Tab, true);
        Frame();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Tab, false);
        Settle(kPauseFrames);
        ImGui::GetIO().AddInputCharactersUTF8("7");
        Settle();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
        Frame();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
        Settle(kPauseFrames);

        ASSERT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 2u);
        EXPECT_EQ(ReadValue(kProbe, "number"), "42");
        ASSERT_NE(ReadValue(kProbe, "speed"), speed) << "the field after it took what was typed";
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ReadValue(kProbe, "speed"), speed);
        EXPECT_EQ(ReadValue(kProbe, "number"), "42");
    }

    TEST_F(NodeAssetInspectorTest, ATypedValueOutlivesAListButtonThatIsRefused) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe, "values"}));
        Click(kBoxFile, "title##");
        ImGui::GetIO().AddInputCharactersUTF8("!");
        Settle();

        Click(kBoxFile, "##add");

        EXPECT_FALSE(Inspector(kBoxFile).GetEditLine().empty()) << "the list takes no element";
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 1u);
        EXPECT_NE(ReadValue(kProbe, "title").find('!'), String::npos);
        EXPECT_EQ(Inspector(kBoxFile).GetView().GetRoot()->GetComponent<EditProbeComponent>()->values.size(), 2u);
    }

    TEST_F(NodeAssetInspectorTest, ATypedValueAndADragOfAnotherFieldAreAStepEach) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        EditorUndoRegistry::GetInstance().FocusScene();
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe}));
        const String before = ReadValue(kProbe, "number");
        Click(kBoxFile, "title##");
        ImGui::GetIO().AddInputCharactersUTF8("!");
        Settle();

        ASSERT_NO_FATAL_FAILURE(Press(Find(kBoxFile, "number##label_"), 40.0f));
        Release();

        ASSERT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 2u);
        ASSERT_NE(ReadValue(kProbe, "number"), before);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ReadValue(kProbe, "number"), before);
        EXPECT_NE(ReadValue(kProbe, "title").find('!'), String::npos);
    }

    TEST_F(NodeAssetInspectorTest, AClickFromATypedFieldIntoANameFieldKeepsTheKeyboardThere) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe}));
        Click(kBoxFile, "title##");
        ImGui::GetIO().AddInputCharactersUTF8("!");
        Settle();

        Click(kBoxFile, "tag##");
        ImGui::GetIO().AddInputCharactersUTF8("named");
        Settle();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
        Frame();
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
        Settle(kPauseFrames);

        EXPECT_EQ(ReadValue(kProbe, "tag"), "\"named\"");
        EXPECT_NE(ReadValue(kProbe, "title").find('!'), String::npos);
    }

    TEST_F(NodeAssetInspectorTest, ATypedValueLeftByAClickInTheTreeIsWrittenAndTheClickedNodeIsSelected) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe}));
        Click(kBoxFile, "title##");
        ImGui::GetIO().AddInputCharactersUTF8("!");
        Settle();

        Click(kBoxFile, "Lid");

        EXPECT_NE(ReadValue(kProbe, "title").find('!'), String::npos);
        ASSERT_NE(Inspector(kBoxFile).GetView().GetSelected(), nullptr);
        EXPECT_EQ(Inspector(kBoxFile).GetView().GetSelected()->GetName(), "Lid"_intern);
    }

    TEST_F(NodeAssetInspectorTest, AWindowHiddenDuringAHeldDragWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        const AssetInspectorWindow& window = Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe}));
        const String before = ReadValue(kProbe, "number");
        ASSERT_NO_FATAL_FAILURE(Press(Find(kBoxFile, "number##label_"), 40.0f));

        Frame([&window] { ImGui::SetWindowCollapsed(window.title.c_str(), true); });
        Settle();
        Release();
        Frame([&window] { ImGui::SetWindowCollapsed(window.title.c_str(), false); });
        Settle();

        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(ReadValue(kProbe, "number"), before);
        EXPECT_EQ(Format("{}", Inspector(kBoxFile).GetView().GetRoot()->GetComponent<EditProbeComponent>()->number), before) << "the view shows the document again";
    }

    TEST_F(NodeAssetInspectorTest, ADragOverSeveralFramesIsOneStepAndNothingIsWrittenBeforeItsRelease) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe}));
        const String before = ReadValue(kProbe, "number");

        ASSERT_NO_FATAL_FAILURE(Press(Find(kBoxFile, "number##label_"), 40.0f));

        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(ReadValue(kProbe, "number"), before) << "the document holds the value from before the drag";
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 0u);

        Release();

        EXPECT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 1u);
        EXPECT_NE(ReadValue(kProbe, "number"), before);
        // What the window shows is what the document holds
        const EditProbeComponent* const shown = Inspector(kBoxFile).GetView().GetRoot()->GetComponent<EditProbeComponent>().Get();
        ASSERT_NE(shown, nullptr);
        EXPECT_GT(shown->number, 5);
    }

    TEST_F(NodeAssetInspectorTest, TheEnabledBoxAndTheLayerWriteTheirLeaves) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe}));

        Click(kBoxFile, "Enabled");
        Click(kBoxFile, "+");

        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 2u);
        Click(kBoxFile, "Save");
        const String saved = ReadFile(NodePath("Box"));
        EXPECT_NE(saved.find(R"(enabled="false")"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(layer="2")"), String::npos) << saved.c_str();
        EXPECT_FALSE(Inspector(kBoxFile).GetView().GetRoot()->GetComponent<EditProbeComponent>()->IsEnabled());
        EXPECT_EQ(Inspector(kBoxFile).GetView().GetRoot()->GetLayer(), 2);
    }

    TEST_F(NodeAssetInspectorTest, TheLayerTakesNoInputWhileTheFileDoesNotLoad) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        WriteFile(NodePath("Box"), "<node");
        Run(EditorCommandIds::kAssetBrowserRescan);
        ASSERT_FALSE(Inspector(kBoxFile).TakesSteps());
        const uint64_t before = Inspector(kBoxFile).GetView().GetGeneration();

        Click(kBoxFile, "+");

        // A field that took the input would have its write refused, and the trees made again to take it off the screen
        EXPECT_EQ(Inspector(kBoxFile).GetView().GetGeneration(), before);
        EXPECT_EQ(Inspector(kBoxFile).GetView().GetRoot()->GetLayer(), 1);
    }

    TEST_F(NodeAssetInspectorTest, ATransformShownInThreeDimensionsIsEditedAsTheSceneEditorEditsItAndSaves) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        WriteFile(NodePath("Crate"), Replaced(Format(kNode, kContentVersion), R"(x="10" y="20")", R"(x="10" y="20" z="5")"));
        Open(kCrateFile);
        Enlarge(kCrateFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kCrateFile, {kTransform}));
        ASSERT_NE(Find(kCrateFile, "z##label_"), nullptr) << "the depth is shown";
        ASSERT_NE(Find(kCrateFile, "rotationX##label_"), nullptr) << "and the three angles";

        ASSERT_NO_FATAL_FAILURE(Press(Find(kCrateFile, "z##label_"), 30.0f));
        Release();
        ASSERT_NO_FATAL_FAILURE(Press(Find(kCrateFile, "rotationX##label_"), 30.0f));
        Release();

        EXPECT_EQ(Inspector(kCrateFile).GetHistory().GetStepCount(), 2u);
        const TransformComponent& shown = *Inspector(kCrateFile).GetView().GetRoot()->GetComponent<TransformComponent>();
        EXPECT_NE(shown.GetPosition().z, 5.0f);
        const Quat turned = shown.GetRotation();
        EXPECT_NE(turned.x, 0.0f);
        Click(kCrateFile, "Save");
        NodeFileDocument reloaded(_fileSystem, "nodes/Crate"_intern);
        ASSERT_TRUE(reloaded.Refresh().has_value());
        const IntrusivePtr<SceneNode> held = reloaded.MakeView();
        const TransformComponent& back = *held->GetComponent<TransformComponent>();
        EXPECT_EQ(back.GetPosition().z, shown.GetPosition().z);
        EXPECT_NEAR(back.GetRotation().x, turned.x, 1e-5f);
        EXPECT_NEAR(back.GetRotation().w, turned.w, 1e-5f);
    }

    TEST_F(NodeAssetInspectorTest, AListButtonIsRefusedWithALineAndTheDocumentIsUnchanged) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kProbe, "values"}));
        ASSERT_EQ(Inspector(kBoxFile).GetView().GetRoot()->GetComponent<EditProbeComponent>()->values.size(), 2u);

        Click(kBoxFile, "##add");

        EXPECT_FALSE(Inspector(kBoxFile).GetEditLine().empty());
        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 0u);
        EXPECT_EQ(Inspector(kBoxFile).GetView().GetRoot()->GetComponent<EditProbeComponent>()->values.size(), 2u) << "the view returned to the document's state";
    }

    TEST_F(NodeAssetInspectorTest, ANodeOfANestedInstanceShowsItsFileAndAnEditBelowItIsAnOverride) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        WriteFile(NodePath("Box"), Format(kNesting, kContentVersion));
        WriteFile(NodePath("Badge"), Format(kBadge, kContentVersion));
        WriteFile(NodePath("Twins"), Format(kTwins, kContentVersion));
        Open(kBoxFile);
        Enlarge(kBoxFile);
        Click(kBoxFile, "Badge");
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kTransform}));
        const SceneNode* const selected = Inspector(kBoxFile).GetView().GetSelected();
        ASSERT_NE(selected, nullptr);
        ASSERT_EQ(selected->GetName(), "Badge"_intern);
        EXPECT_TRUE(NodeFileView::IsInstance(*selected));
        EXPECT_EQ(selected->GetSourceRef(), "nodes/Badge"_intern);

        ASSERT_NO_FATAL_FAILURE(Press(Find(kBoxFile, "x##label_"), 30.0f));
        Release();

        EXPECT_NE(ReadValue(kTransform, "x", "Badge"), "1.0");
        Click(kBoxFile, "Save");
        const String saved = ReadFile(NodePath("Box"));
        EXPECT_NE(saved.find(R"(<node ref="nodes/Badge")"), String::npos) << saved.c_str();
        EXPECT_EQ(ReadFile(NodePath("Badge")), Format(kBadge, kContentVersion)) << "the instance's own file is not touched";
    }

    TEST_F(NodeAssetInspectorTest, ADocSetWhileTheWindowShowsIsSeenAtOnce) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        const NodeAssetInspector& inspector = Inspector(kBoxFile);
        ASSERT_EQ(inspector.GetView().GetRoot()->GetComponent<TransformComponent>()->GetPosition2D().x, 10.0f);

        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        Frame();

        EXPECT_EQ(inspector.GetView().GetRoot()->GetComponent<TransformComponent>()->GetPosition2D().x, 77.0f);
        EXPECT_EQ(inspector.GetView().GetReferenceRoot()->GetComponent<TransformComponent>()->GetPosition2D().x, 77.0f);
    }

    TEST_F(NodeAssetInspectorTest, EveryComponentOfTheFileDrawsAndADrawWithNoEditWritesNothing) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);

        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kTransform, kProbe, "QuadRendererComponent"}));
        Settle(kPauseFrames);

        EXPECT_NE(Find(kBoxFile, "x##label_"), nullptr);
        EXPECT_NE(Find(kBoxFile, "title##"), nullptr);
        size_t enabledBoxes = 0;
        for (const ImGuiItemRecord& item : _index.Items()) {
            enabledBoxes += item.visible && item.label == "Enabled" ? 1u : 0u;
        }
        EXPECT_EQ(enabledBoxes, 2u) << "the probe and the quad can be disabled, the transform cannot";
        EXPECT_FALSE(Inspector(kBoxFile).HasUnsavedEdits());
        EXPECT_EQ(Inspector(kBoxFile).GetHistory().GetStepCount(), 0u);
        EXPECT_TRUE(Inspector(kBoxFile).GetEditLine().empty());
    }

    TEST_F(NodeAssetInspectorTest, SteadyFramesWithTheWindowOpenAllocateNothing) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        Open(kBoxFile);
        Enlarge(kBoxFile);
        ASSERT_NO_FATAL_FAILURE(OpenHeaders(kBoxFile, {kTransform, kProbe, "QuadRendererComponent"}));
        Settle(kSteadyFrames);

        ExpectNoAllocations([this] { Settle(kSteadyFrames); });

        // And with an edit that is not saved
        ASSERT_TRUE(Call("doc_set", kSetX).IsOk());
        Settle(kSteadyFrames);
        ASSERT_TRUE(Inspector(kBoxFile).HasUnsavedEdits());
        ExpectNoAllocations([this] { Settle(kSteadyFrames); });
    }
    TEST_F(NodeAssetInspectorTest, EveryRegisteredComponentDrawsOverANodeThatNoSceneHolds) {
        ASSERT_NO_FATAL_FAILURE(StartWindow());
        const TypeInfo* const base = TypeRegistry::GetInstance().Find("IComponent");
        ASSERT_NE(base, nullptr);
        size_t drawn = 0;
        for (const TypeInfo* const type : TypeRegistry::GetInstance().Derived(*base, true)) {
            const String name(type->meta.typeName.data(), type->meta.typeName.size());
            SCOPED_TRACE(name.c_str());
            WriteFile(NodePath("Tmp"), Format(R"(<node name="N" contentVersion="{}"><components><component type="{}"/></components></node>)", kContentVersion, name));
            NodeFileDocument document(_fileSystem, "nodes/Tmp"_intern);
            ASSERT_TRUE(document.Refresh().has_value());
            // The component of a node file's view has no node and no scene: its inspector must not need them
            const IntrusivePtr<SceneNode> view = document.MakeView();
            ASSERT_TRUE(view && view->GetComponents().size() == 1u);
            Frame([&view] {
                ImGui::SetNextWindowSize(kDisplaySize);
                ImGui::Begin("component");
                EXPECT_FALSE(RenderComponentInspector(view->GetComponents()[0].Get())) << "a draw with no input changes nothing";
                ImGui::End();
            });
            ++drawn;
        }
        EXPECT_GT(drawn, 0u);
    }

}  // namespace BECore::Tests
