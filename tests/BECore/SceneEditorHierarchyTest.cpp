// The rows of the Scene Editor's hierarchy under a pointer: what a press lands on, the eye and the lock, and the clicks that change the selection.

#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/SceneDialogEvents.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kHierarchyScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Board"><components><component type="TransformComponent"/></components></node>
    <node name="Token"><components><component type="TransformComponent"/></components></node>
    <node name="Stone"><components><component type="TransformComponent"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        /// Outside the editor's window, so that no row is hovered
        constexpr ImVec2 kParked{1200.0f, 880.0f};
        /// How far inside a row's edge a press lands
        constexpr float kEdgeInset = 0.5f;
        constexpr StringView kEye = "##hide";
        constexpr StringView kLock = "##lock";

        class AddNodeRequests : public SubscriptionHolder {
        public:
            AddNodeRequests() {
                Subscribe<SceneAddNodeRequestEvent, &AddNodeRequests::OnRequest>(this);
            }

            int count = 0;
            const SceneNode* parent = nullptr;

        private:
            void OnRequest(const SceneAddNodeRequestEvent& event) {
                ++count;
                parent = event.parent;
            }
        };

        /// The node of the last change of the selection the editor announced
        class SelectionProbe : public SubscriptionHolder {
        public:
            SelectionProbe() {
                Subscribe<SceneSelectionChangedEvent, &SelectionProbe::OnChanged>(this);
            }

            const SceneNode* primary = nullptr;

        private:
            void OnChanged(const SceneSelectionChangedEvent& event) {
                primary = event.nodes.empty() ? nullptr : event.nodes.back();
            }
        };

        class AddComponentRequests : public SubscriptionHolder {
        public:
            AddComponentRequests() {
                Subscribe<SceneAddComponentRequestEvent, &AddComponentRequests::OnRequest>(this);
            }

            int count = 0;

        private:
            void OnRequest(const SceneAddComponentRequestEvent& /*event*/) {
                ++count;
            }
        };

        /// The texts of the Warning toasts
        class WarningToasts : public SubscriptionHolder {
        public:
            WarningToasts() {
                Subscribe<EditorToastEvent, &WarningToasts::OnToast>(this);
            }

            Vector<String> texts;

        private:
            void OnToast(const EditorToastEvent& event) {
                if (event.level == ToastLevel::Warning) {
                    texts.push_back(event.text);
                }
            }
        };

        class SceneEditorHierarchyTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                History().Clear();
                CoreManager::GetPlaySession().BeginEditing();
                CoreManager::GetRendererManager().SetRenderer(New<RecordingRenderer>());
                XmlDeserializer scenes;
                ASSERT_TRUE(scenes.LoadFromString(kHierarchyScenesXml));
                _scenes = LoadTestScenes(scenes);
                ASSERT_FALSE(scenes.HasErrors());
                _scenes->Initialize();
                _scenes->SetActiveScene("Main"_intern);
                EngineEnvironment::UseSceneManager(_scenes);

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                io.ConfigMacOSXBehaviors = false;
                io.Fonts->AddFontDefault();
                io.AddMousePosEvent(kParked.x, kParked.y);
                _index.Arm(*ImGui::GetCurrentContext());

                _editor = New<SceneEditorWidget>();
                _editor->SetControlService(_service);
                XmlDeserializer widgetConfig;
                ASSERT_TRUE(_editor->Initialize(widgetConfig));
                Frames(3);
                // Opens the root, so the rows of its children are there
                Select("Token");
            }

            void TearDown() override {
                _editor.Reset();
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiSizeProfile(ImGuiSizeProfile::Pointer);
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                _scenes.Reset();
                CoreManager::GetRendererManager().SetRenderer({});
                History().Clear();
            }

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::SetNextWindowPos({0.0f, 0.0f});
                _editor->Update();
                ImGui::Render();
            }

            void Frames(int count) {
                for (int i = 0; i < count; ++i) {
                    Frame();
                }
            }

            [[nodiscard]] Scene& ActiveScene() {
                return Require(_scenes->GetActiveScene());
            }

            [[nodiscard]] SceneNode& Node(StringView name) {
                return Require(FindNodeBelow(ActiveScene().GetRootNode(), name));
            }

            void Select(StringView name) {
                SelectSceneNodeRequestEvent::Emit(&ActiveScene(), &Node(name));
                Frames(3);
            }

            [[nodiscard]] bool IsSelected(StringView name) {
                const SceneSelectionRead read = _editor->ReadSelection();
                const uint64_t id = Node(name).GetRuntimeId();
                return eastl::any_of(read.nodes.begin(), read.nodes.end(), [id](const auto& node) { return node.id == id; });
            }

            [[nodiscard]] size_t SelectedCount() {
                return _editor->ReadSelection().nodes.size();
            }

            /// The row of the node @p name in the hierarchy
            [[nodiscard]] ImRect Row(StringView name) const {
                const String suffix = " {}"_format(name);
                for (const ImGuiItemRecord& item : _index.Items()) {
                    const StringView label(item.label);
                    const bool inTree = StringView(item.window).find("##hierarchy") != StringView::npos;
                    if (inTree && label.size() > suffix.size() && label.substr(label.size() - suffix.size()) == StringView(suffix)) {
                        return {item.minX, item.minY, item.maxX, item.maxY};
                    }
                }
                ADD_FAILURE() << "no row " << String(name).c_str();
                return {};
            }

            /// The toggle whose label holds @p id on the row of @p name; null when the row does not draw it
            [[nodiscard]] const ImGuiItemRecord* Toggle(StringView name, StringView id) const {
                const ImRect row = Row(name);
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (StringView(item.label).find(id) != StringView::npos && item.CenterY() > row.Min.y && item.CenterY() < row.Max.y) {
                        return &item;
                    }
                }
                return nullptr;
            }

            void MoveTo(ImVec2 at) {
                ImGui::GetIO().AddMousePosEvent(at.x, at.y);
                Frames(2);
            }

            void Button(ImGuiMouseButton button, bool down) {
                ImGui::GetIO().AddMouseButtonEvent(button, down);
                Frame();
            }

            void ClickAt(ImVec2 at, ImGuiMouseButton button = ImGuiMouseButton_Left) {
                MoveTo(at);
                Button(button, true);
                Button(button, false);
                Frames(2);
            }

            /// The pointer is on the row's name and reaches the toggle in the frame of the press, as a quick hand does
            void FlickPress(StringView name, StringView id) {
                const ImRect row = Row(name);
                MoveTo(NamePoint(row));
                const ImGuiItemRecord* const toggle = Toggle(name, id);
                ASSERT_NE(toggle, nullptr);
                ImGui::GetIO().AddMousePosEvent(toggle->CenterX(), toggle->CenterY());
                Button(ImGuiMouseButton_Left, true);
                Button(ImGuiMouseButton_Left, false);
                Frames(2);
            }

            /// The last item of the frame whose label holds @p text
            [[nodiscard]] const ImGuiItemRecord* Item(StringView text) const {
                const ImGuiItemRecord* found = nullptr;
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (StringView(item.label).find(text) != StringView::npos) {
                        found = &item;
                    }
                }
                return found;
            }

            /// Opens the context menu of the row of @p name and presses its item @p text
            void ClickMenuItem(StringView name, StringView text) {
                ClickAt(NamePoint(Row(name)), ImGuiMouseButton_Right);
                const ImGuiItemRecord* const item = Item(text);
                ASSERT_NE(item, nullptr);
                ClickAt({item->CenterX(), item->CenterY()});
            }

            void SelectRoot() {
                SelectSceneNodeRequestEvent::Emit(&ActiveScene(), &ActiveScene().GetRootNode());
                Frames(3);
            }

            void ClickAddNode() {
                const ImGuiItemRecord* button = nullptr;
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (StringView(item.label).find(" Add Node") != StringView::npos) {
                        button = &item;
                    }
                }
                ASSERT_NE(button, nullptr);
                ClickAt({button->CenterX(), button->CenterY()});
            }

            void RestAndPress(StringView name, StringView id) {
                MoveTo(NamePoint(Row(name)));
                const ImGuiItemRecord* const toggle = Toggle(name, id);
                ASSERT_NE(toggle, nullptr);
                ClickAt({toggle->CenterX(), toggle->CenterY()});
            }

            [[nodiscard]] static ImVec2 NamePoint(const ImRect& row) {
                return {row.Min.x + row.GetWidth() * 0.4f, row.GetCenter().y};
            }

            ControlService _service;
            ImGuiItemIndex _index;
            IntrusivePtr<SceneManager> _scenes;
            IntrusivePtr<SceneEditorWidget> _editor;
        };

    }  // namespace

    TEST_F(SceneEditorHierarchyTest, APressAnywhereInTheHeightOfARowSelectsIt) {
        const ImRect board = Row("Board");
        const ImRect token = Row("Token");
        EXPECT_FLOAT_EQ(board.Max.y, token.Min.y) << "rows touch";
        EXPECT_FLOAT_EQ(board.GetHeight(), ImGui::GetFrameHeight());

        ClickAt({NamePoint(board).x, board.Min.y + kEdgeInset});
        EXPECT_TRUE(IsSelected("Board"));

        Select("Stone");
        ClickAt({NamePoint(board).x, board.Max.y - kEdgeInset});
        EXPECT_TRUE(IsSelected("Board"));
        EXPECT_EQ(SelectedCount(), 1u);
    }

    TEST_F(SceneEditorHierarchyTest, ARowKeepsItsBottomForItselfWhereAFingerHasExtraPadding) {
        SetActiveImGuiSizeProfile(ImGuiSizeProfile::Touch);
        ApplyImGuiTheme(ImGui::GetStyle(), 1.0f, ImGuiSizeProfile::Touch);
        Frames(3);
        const ImRect board = Row("Board");
        ClickAt({NamePoint(board).x, board.Max.y - kEdgeInset});
        EXPECT_TRUE(IsSelected("Board"));
    }

    TEST_F(SceneEditorHierarchyTest, APressOnAToggleSetsItsFlagAndKeepsTheSelection) {
        RestAndPress("Board", kEye);
        EXPECT_TRUE(Node("Board").HasEditorFlag(EditorFlags::Hidden));
        EXPECT_TRUE(IsSelected("Token"));
        EXPECT_EQ(SelectedCount(), 1u);

        RestAndPress("Stone", kLock);
        EXPECT_TRUE(Node("Stone").HasEditorFlag(EditorFlags::Locked));
        EXPECT_TRUE(IsSelected("Token"));
        EXPECT_EQ(SelectedCount(), 1u);
    }

    TEST_F(SceneEditorHierarchyTest, APressThatReachesAToggleFromTheNameChoosesNoRow) {
        FlickPress("Board", kEye);
        EXPECT_TRUE(Node("Board").HasEditorFlag(EditorFlags::Hidden));
        EXPECT_TRUE(IsSelected("Token"));
        EXPECT_EQ(SelectedCount(), 1u);

        FlickPress("Stone", kLock);
        EXPECT_TRUE(Node("Stone").HasEditorFlag(EditorFlags::Locked));
        EXPECT_TRUE(IsSelected("Token"));
        EXPECT_EQ(SelectedCount(), 1u);
    }

    TEST_F(SceneEditorHierarchyTest, ARowShowsItsTogglesUnderThePointerAndAFlagAlwaysShows) {
        MoveTo(kParked);
        EXPECT_EQ(Toggle("Board", kEye), nullptr);
        EXPECT_EQ(Toggle("Token", kEye), nullptr) << "a selected row is no hovered one";

        MoveTo(NamePoint(Row("Board")));
        EXPECT_NE(Toggle("Board", kEye), nullptr);
        EXPECT_NE(Toggle("Board", kLock), nullptr);
        EXPECT_EQ(Toggle("Stone", kEye), nullptr);

        Node("Stone").SetEditorFlags(EditorFlags::Hidden);
        MoveTo(kParked);
        EXPECT_NE(Toggle("Stone", kEye), nullptr);
        EXPECT_EQ(Toggle("Stone", kLock), nullptr);
    }

    TEST_F(SceneEditorHierarchyTest, ASelectedRowShowsItsTogglesWhereThereIsNoHover) {
        SetActiveImGuiSizeProfile(ImGuiSizeProfile::Touch);
        Frames(2);
        MoveTo(kParked);
        EXPECT_NE(Toggle("Token", kEye), nullptr);
        EXPECT_NE(Toggle("Token", kLock), nullptr);
        EXPECT_EQ(Toggle("Board", kEye), nullptr);
    }

    TEST_F(SceneEditorHierarchyTest, ShiftClickAddsToTheSelection) {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
        ClickAt(NamePoint(Row("Board")));
        ClickAt(NamePoint(Row("Token")));
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
        Frames(2);

        EXPECT_TRUE(IsSelected("Token")) << "a Shift+click on a selected node leaves it";
        EXPECT_TRUE(IsSelected("Board"));
        EXPECT_EQ(SelectedCount(), 2u);
    }

    TEST_F(SceneEditorHierarchyTest, AddNodeAsksForTheSelectedParentAndTheAddedNodeBecomesTheSelection) {
        AddNodeRequests requests;
        Select("Board");
        ClickAddNode();
        ASSERT_EQ(requests.count, 1);
        EXPECT_EQ(requests.parent, &Node("Board"));

        const IntrusivePtr<SceneNode> added = History().AddNode(ActiveScene(), "Added"_intern, &Node("Board"));
        ASSERT_TRUE(added);
        SceneNodeAddedEvent::Emit(&ActiveScene(), &Node("Board"), added.Get());
        Frames(3);
        EXPECT_EQ(SelectedCount(), 1u);
        EXPECT_TRUE(IsSelected("Added"));
        EXPECT_GT(Row("Added").Min.y, Row("Board").Min.y) << "its parent is open";

        Select("Board");
        Node("Board").SetEditorFlags(EditorFlags::Locked);
        ClickAddNode();
        EXPECT_EQ(requests.count, 1) << "a locked node takes no child";
    }

    TEST_F(SceneEditorHierarchyTest, TheMenusDeleteTakesTheSelectionFromASelectedRowAndOtherwiseTheRowAlone) {
        const auto menuDelete = [this](StringView row) {
            ClickAt(NamePoint(Row(row)), ImGuiMouseButton_Right);
            const ImGuiItemRecord* item = nullptr;
            for (const ImGuiItemRecord& record : _index.Items()) {
                if (StringView(record.label).find(" Delete") != StringView::npos) {
                    item = &record;
                }
            }
            ASSERT_NE(item, nullptr);
            ClickAt({item->CenterX(), item->CenterY()});
        };

        menuDelete("Stone");
        EXPECT_EQ(FindNodeBelow(ActiveScene().GetRootNode(), "Stone"), nullptr);
        EXPECT_NE(FindNodeBelow(ActiveScene().GetRootNode(), "Token"), nullptr) << "the selection stays";

        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
        ClickAt(NamePoint(Row("Board")));
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
        menuDelete("Token");
        EXPECT_EQ(FindNodeBelow(ActiveScene().GetRootNode(), "Token"), nullptr);
        EXPECT_EQ(FindNodeBelow(ActiveScene().GetRootNode(), "Board"), nullptr);
        EXPECT_EQ(History().GetSteps().GetStepCount(), 2u);
    }

    TEST_F(SceneEditorHierarchyTest, TheSceneRootIsOfferedNoComponent) {
        const AddComponentRequests requests;
        const WarningToasts toasts;
        SelectRoot();
        EXPECT_TRUE(_editor->GetInspected().structureReadOnly);

        EditorCommandEvent::Emit(EditorCommandIds::kSceneEditorAddComponent);
        Frames(1);
        EXPECT_EQ(requests.count, 0);
        ASSERT_EQ(toasts.texts.size(), 1u);
        EXPECT_NE(toasts.texts.front().find("not saved"), String::npos);

        const String root = ActiveScene().GetRootNode().GetName().CStr();
        ClickMenuItem(StringView(root.data(), root.size()), " Add Component");
        EXPECT_EQ(Item("TransformComponent"), nullptr) << "the submenu does not open";
        EXPECT_FALSE(History().IsDirty());
    }

    TEST_F(SceneEditorHierarchyTest, TheMenuOfANodeListsTheComponentsToAdd) {
        ClickMenuItem("Board", " Add Component");
        EXPECT_NE(Item("TransformComponent"), nullptr);
    }

    TEST_F(SceneEditorHierarchyTest, ACardOfAComponentCodeAddedToTheRootTakesNoEdit) {
        SceneNode& root = ActiveScene().GetRootNode();
        const IntrusivePtr<QuadRendererComponent> quad = New<QuadRendererComponent>();
        root.AddComponent(quad);
        SelectRoot();
        const ImGuiItemRecord* const enabled = Item("##card_enabled");
        ASSERT_NE(enabled, nullptr);

        ClickAt({enabled->CenterX(), enabled->CenterY()});

        EXPECT_TRUE(quad->IsEnabled());
        EXPECT_FALSE(History().IsDirty());
    }

    TEST_F(SceneEditorHierarchyTest, TheInspectorTakesNoEditOfANodeMadeAtRunTime) {
        const IntrusivePtr<SceneNode> made = Node("Board").AddChild("Made"_intern);
        const IntrusivePtr<QuadRendererComponent> quad = New<QuadRendererComponent>();
        made->AddComponent(quad);
        const AddComponentRequests requests;
        Select("Made");

        const SceneInspectedNode inspected = _editor->GetInspected();
        EXPECT_TRUE(inspected.generated);
        EXPECT_TRUE(inspected.nameReadOnly);
        EXPECT_TRUE(inspected.layerReadOnly);
        EXPECT_TRUE(inspected.structureReadOnly);

        _editor->RenameInspected("Renamed");
        _editor->SetInspectedLayer(7);
        EditorCommandEvent::Emit(EditorCommandIds::kSceneEditorAddComponent);
        const ImGuiItemRecord* const enabled = Item("##card_enabled");
        ASSERT_NE(enabled, nullptr);
        ClickAt({enabled->CenterX(), enabled->CenterY()});
        ViewportDeleteRequestEvent::Emit();
        Frames(2);

        EXPECT_EQ(made->GetName(), "Made"_intern);
        EXPECT_NE(made->GetLayer(), 7);
        EXPECT_EQ(requests.count, 0);
        EXPECT_TRUE(quad->IsEnabled());
        EXPECT_NE(FindNodeBelow(ActiveScene().GetRootNode(), "Made"), nullptr);
        EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(History().IsDirty());
    }

    TEST_F(SceneEditorHierarchyTest, TheMenuTheKeysAndTheButtonOfTheHierarchyLeaveANodeMadeAtRunTime) {
        const IntrusivePtr<SceneNode> made = Node("Board").AddChild("Made"_intern);
        const AddNodeRequests requests;
        Select("Made");

        for (const StringView item : {StringView(" Add Child"), StringView(" Duplicate"), StringView(" Delete"), StringView(" Rename")}) {
            ClickMenuItem("Made", item);
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
            Frames(1);
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
            Frames(2);
        }
        ClickAddNode();
        ClickAt(NamePoint(Row("Made")));
        ImGui::GetIO().AddKeyEvent(ImGuiKey_F2, true);
        Frames(1);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_F2, false);
        Frames(2);

        EXPECT_EQ(Item("##rename"), nullptr);
        EXPECT_EQ(requests.count, 0);
        EXPECT_EQ(Node("Board").GetChildren().size(), 1u);
        EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
    }

    TEST_F(SceneEditorHierarchyTest, ADragFromAnotherPanelOfANodeMadeAtRunTimeIsNoStep) {
        const IntrusivePtr<SceneNode> made = Node("Board").AddChild("Made"_intern);
        const IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
        made->AddComponent(transform);
        const IntrusivePtr<BoxColliderComponent> collider = New<BoxColliderComponent>();
        made->AddComponent(collider);
        const IntrusivePtr<RopeComponent> rope = New<RopeComponent>();
        made->AddComponent(rope);
        const IntrusivePtr<UICanvasComponent> canvas = New<UICanvasComponent>();
        made->AddComponent(canvas);
        // One instance of a node file, so a noted element would be a file the Save writes
        made->SetSourceRef("nodes/Made"_intern);
        const IntrusivePtr<UIElement> element = canvas->GetRoot().AddChild("Panel"_intern);
        Select("Made");
        Scene& scene = ActiveScene();

        NodeTransformEdit edit;
        edit.node = made.Get();
        const Span<const NodeTransformEdit> edits{&edit, 1};
        NodeTransformEditEvent::Emit(NodeTransformEditPhase::Begin, &scene, edits);
        transform->SetRotationDegrees(30.0f);
        NodeTransformEditEvent::Emit(NodeTransformEditPhase::Commit, &scene, edits);

        ColliderEditEvent::Emit(ColliderEditPhase::Begin, &scene, made.Get(), collider.Get(), ColliderDimensions{}, ColliderDimensions{});
        collider->SetEnabled(false);
        ColliderEditEvent::Emit(ColliderEditPhase::Commit, &scene, made.Get(), collider.Get(), ColliderDimensions{}, ColliderDimensions{});

        RopeEditEvent::Emit(RopeEditPhase::Begin, &scene, made.Get(), rope.Get(), RopeEnd::Start, Vec3{}, Vec3{});
        rope->SetEnabled(false);
        RopeEditEvent::Emit(RopeEditPhase::Commit, &scene, made.Get(), rope.Get(), RopeEnd::Start, Vec3{}, Vec3{});

        const UIRectSpec before = element->style.rect;
        UIRectDragEvent::Emit(UIRectDragPhase::Begin, &scene, made.Get(), element.Get(), before, before, true);
        element->style.rect.x = UILength::Px(40.0f);
        UIRectDragEvent::Emit(UIRectDragPhase::Commit, &scene, made.Get(), element.Get(), before, element->style.rect, true);
        Frames(2);

        EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(History().IsDirty());
        Vector<EditorDocumentState> documents;
        _editor->AppendDocuments(documents);
        EXPECT_TRUE(eastl::none_of(documents.begin(), documents.end(), [](const EditorDocumentState& document) { return document.kind == EditorDocumentKind::NodeFile; }));
    }

    TEST_F(SceneEditorHierarchyTest, InAPlayANodeMadeAtRunTimeIsEditedAndTheStopTakesItBack) {
        CoreManager::GetPlaySession().Play(true);
        Frames(2);
        const IntrusivePtr<SceneNode> made = Node("Board").AddChild("Made"_intern);
        const IntrusivePtr<TransformComponent> transform = New<TransformComponent>();
        made->AddComponent(transform);
        Select("Made");

        const SceneInspectedNode inspected = _editor->GetInspected();
        EXPECT_FALSE(inspected.generated);
        EXPECT_FALSE(inspected.nameReadOnly);
        EXPECT_FALSE(inspected.layerReadOnly);
        EXPECT_FALSE(inspected.structureReadOnly);

        NodeTransformEdit edit;
        edit.node = made.Get();
        const Span<const NodeTransformEdit> edits{&edit, 1};
        NodeTransformEditEvent::Emit(NodeTransformEditPhase::Begin, &ActiveScene(), edits);
        transform->SetRotationDegrees(30.0f);
        NodeTransformEditEvent::Emit(NodeTransformEditPhase::Commit, &ActiveScene(), edits);
        _editor->SetInspectedLayer(7);
        EXPECT_EQ(made->GetLayer(), 7);
        EXPECT_EQ(History().GetSteps().GetStepCount(), 2u);

        SelectRoot();
        EXPECT_FALSE(_editor->GetInspected().structureReadOnly);
        EXPECT_TRUE(_editor->GetInspected().nameReadOnly);

        CoreManager::GetPlaySession().Stop();
        Frames(2);
        EXPECT_EQ(FindNodeBelow(ActiveScene().GetRootNode(), "Made"), nullptr);
        EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
        EXPECT_FALSE(History().IsDirty());
    }

    TEST_F(SceneEditorHierarchyTest, ARequestThatShowsNoEditorSelectsAndAnnouncesWithTheWindowClosed) {
        // A widget whose window was never drawn
        _editor.Reset();
        _editor = New<SceneEditorWidget>();
        _editor->SetControlService(_service);
        XmlDeserializer widgetConfig;
        ASSERT_TRUE(_editor->Initialize(widgetConfig));
        _editor->SetOpen(false);
        Frames(1);
        const SelectionProbe probe;

        SelectSceneNodeRequestEvent::Emit(&ActiveScene(), &Node("Stone"), false);

        EXPECT_EQ(probe.primary, &Node("Stone"));
        Frames(3);
        EXPECT_FALSE(_editor->IsOpen());
        EXPECT_TRUE(IsSelected("Stone"));
        EXPECT_EQ(SelectedCount(), 1u);
    }

}  // namespace BECore::Tests
