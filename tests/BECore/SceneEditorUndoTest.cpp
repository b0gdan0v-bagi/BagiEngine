// Undo and redo in the Scene Editor, and what a Play and its Stop do to the editor panels: the widget and its two shipped bars over a scene of this process, drawn
// in an ImGui context with no backend.

#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FakeControlEndpoint.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/SceneCatalog.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIDocumentHotReload.h>
#include <BECore/Utils/ScopeGuard.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/Components/BoxColliderComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/HotkeyDispatch.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/RemoteEditor/RemoteSessionRegistry.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/Viewport/ColliderEditSession.h>
#include <Widgets/Viewport/RopeEditSession.h>
#include <Widgets/Viewport/ViewportEvents.h>
#include <Widgets/Viewport/ViewportGizmos.h>
#include <Widgets/Viewport/ViewportToolbarModel.h>
#include <Widgets/Viewport/ViewportUIGizmos.h>
#include <Widgets/Viewport/ViewportWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr ImVec2 kTitleBarPoint{500.0f, 8.0f};
        /// Room for the whole card of a canvas
        constexpr ImVec2 kTallDisplaySize{1280.0f, 2400.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 10;
        constexpr int kDragFrames = 8;
        constexpr float kDragPixels = 60.0f;
        /// Long enough for a held button to repeat several times
        constexpr int kHeldFrames = 60;
        constexpr StringView kToolbarAsset = "SceneEditorToolbarPanel";
        constexpr StringView kInspectorAsset = "SceneInspectorPanel";
        constexpr StringView kAddress = "ws://127.0.0.1:8765";

        constexpr StringView kNodes =
            R"(<node name="Board" layer="1"><components><component type="TransformComponent" x="10"/><component type="RectComponent" width="80" height="60"/><component type="TextComponent" text="Hi"/></components><children><node name="Cell"><components><component type="ClickableComponent"/></components></node></children></node><node ref="nodes/UndoPanel"/><node name="Token"><components><component type="TransformComponent" x="200"/><component type="RectComponent" width="20" height="20"/></components></node>)";
        constexpr StringView kPanelFile =
            R"(<node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component></components></node>)";

        constexpr StringView kExtraFile = R"(<node name="Extra" contentVersion="{}"><components><component type="TransformComponent" x="5" y="7"/></components></node>)";

        /// A document of another panel
        class OtherUndoTarget final : public IUndoTarget {
        public:
            [[nodiscard]] const CommandHistory& GetHistory() const override {
                return _history;
            }
            [[nodiscard]] bool TakesSteps() const override {
                return true;
            }
            EditResult JumpTo(size_t /*position*/) override {
                return EditResult::NothingToDo;
            }
            [[nodiscard]] StringView GetDocumentName() const override {
                return "Other";
            }

        private:
            CommandHistory _history;
        };

        /// What the panels that follow the selection were told last
        class SelectionRecorder : public SubscriptionHolder {
        public:
            SelectionRecorder() {
                Subscribe<SceneSelectionChangedEvent, &SelectionRecorder::OnSelection>(this);
                Subscribe<UIElementSelectedEvent, &SelectionRecorder::OnElement>(this);
            }

            Vector<const SceneNode*> nodes;
            size_t told = 0;
            const UIElement* element = nullptr;
            /// An empty selection was told while the session still said Play: before a Stop replaced the nodes
            bool toldNoneWhilePlaying = false;

        private:
            void OnSelection(const SceneSelectionChangedEvent& event) {
                nodes.assign(event.nodes.begin(), event.nodes.end());
                ++told;
                toldNoneWhilePlaying |= event.nodes.empty() && !CoreManager::GetPlaySession().IsEditing();
            }
            void OnElement(const UIElementSelectedEvent& event) {
                element = event.element;
            }
        };

        /// The warnings the editor showed
        class WarningRecorder : public SubscriptionHolder {
        public:
            WarningRecorder() {
                Subscribe<EditorToastEvent, &WarningRecorder::OnToast>(this);
            }

            size_t count = 0;

        private:
            void OnToast(const EditorToastEvent& event) {
                count += event.level == ToastLevel::Warning ? 1 : 0;
            }
        };

        /// The dialog requests the editor made
        class NodeFileRequestRecorder : public SubscriptionHolder {
        public:
            NodeFileRequestRecorder() {
                Subscribe<SceneNewNodeFileRequestEvent, &NodeFileRequestRecorder::OnRequest>(this);
            }

            size_t count = 0;
            const SceneNode* node = nullptr;

        private:
            void OnRequest(const SceneNewNodeFileRequestEvent& event) {
                ++count;
                node = event.node;
            }
        };

        /// The commands the hotkeys ran
        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            Vector<PoolString> commands;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                commands.push_back(event.commandId);
            }
        };

    }  // namespace

    class SceneEditorUndoTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            History().Clear();
            CoreManager::GetPlaySession().BeginEditing();
            _dir = TestTempDirectory("scene_editor_undo");
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "nodes");
            WriteFile(_dir / "nodes" / "UndoPanel.xml", kPanelFile);
            WriteFile(_dir / "nodes" / "Extra.xml", Format(kExtraFile, kContentVersion));
            const Path panels = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
            for (const StringView asset : {kToolbarAsset, kInspectorAsset}) {
                WriteFile(_dir / Format("{}.xml", asset), ReadFile(panels / Format("{}.xml", asset)));
            }
            const String sceneText = SceneConfigText(kNodes);
            _sceneFile = _dir / "SceneConfig.xml";
            WriteFile(_sceneFile, sceneText);
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _config.Initialize();
            XmlDocument document;
            ASSERT_TRUE(document.LoadFromString(sceneText.c_str()));
            _manager = LoadSceneManager(document.GetRoot(), MakeDirectoryNodeLoader(_dir));
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            const auto active = [this] { return _manager ? _manager->GetActiveScene() : nullptr; };
            RegisterSceneStructureControl(_service, active, [] { return true; }, History());
            RegisterSceneComponentsControl(_service, active, History());

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            // The chords are pressed as the keys they name, on every platform
            io.ConfigMacOSXBehaviors = false;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _index.Arm(*ImGui::GetCurrentContext());

            ASSERT_NO_FATAL_FAILURE(StartBar(_toolbar, kToolbarAsset));
            ASSERT_NO_FATAL_FAILURE(StartBar(_inspector, kInspectorAsset));
            _editor = New<SceneEditorWidget>();
            _editor->SetConfigManager(_config);
            _editor->SetControlService(_service);
            _editor->SetNodeFileSystem(_fileSystem);
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(_editor->Initialize(widgetConfig));
            Settle();
        }

        void TearDown() override {
            // While the scenes and the editor are there: a Stop puts the scenes back
            CoreManager::GetPlaySession().Stop();
            CoreManager::GetPlaySession().Reset();
            // It reads the record of _service, which goes with this test
            TouchHighlights::GetInstance().Reset();
            _editor.Reset();
            _toolbar.Reset();
            _inspector.Reset();
            _index.Disarm();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            History().Clear();
            RemoveDirectory(_dir);
        }

        static SceneEditHistory& History() {
            return CoreManager::GetSceneEditHistory();
        }

        void StartBar(IntrusivePtr<AssetPanelWidget>& widget, StringView asset) {
            widget = New<AssetPanelWidget>();
            widget->SetConfigManager(_config);
            widget->SetAsset(asset);
            const UniquePtr<IDeserializer> deserializer = _config.CreateDeserializer(PoolString::Intern(asset));
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(widget->Initialize(*deserializer));
        }

        /// A frame of the editor, in the order of WidgetsConfig: the bars update, then the Scene Editor draws
        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _toolbar->Update();
            _inspector->Update();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            _editor->Update();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The inspector stands under the hierarchy, so a window of the usual height shows only the first rows of a card
        void MakeWindowTall() {
            ImGui::GetIO().DisplaySize = kTallDisplaySize;
            ImGui::SetWindowSize("Scene Editor", kTallDisplaySize);
            Settle();
        }

        void Run(PoolString command) {
            EditorCommandEvent::Emit(command);
            Settle();
        }

        /// The visible item whose label, or its part before `##`, is @p label; a field named on the left is `##<label>##<id>`
        const ImGuiItemRecord* Find(StringView label) {
            const String named = Format("##{}##", label);
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && (item.MatchesLabel(label) || StringView(item.label).starts_with(named))) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// The visible item whose label holds @p text
        const ImGuiItemRecord* FindText(StringView text) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).find(text) != StringView::npos) {
                    return &item;
                }
            }
            return nullptr;
        }

        void PressMouse(ImVec2 point) {
            ImGui::GetIO().AddMousePosEvent(point.x, point.y);
            Frame();
            ImGui::GetIO().AddMouseButtonEvent(0, true);
            Frame();
        }

        void ReleaseMouse() {
            ImGui::GetIO().AddMouseButtonEvent(0, false);
            Settle();
        }

        void RightClick(const ImGuiItemRecord* item) {
            ASSERT_NE(item, nullptr);
            ImGui::GetIO().AddMousePosEvent(item->CenterX(), item->CenterY());
            Frame();
            for (const bool down : {true, false}) {
                ImGui::GetIO().AddMouseButtonEvent(1, down);
                Frame();
            }
            Settle();
        }

        void MouseOver(const ImGuiItemRecord* item) {
            ASSERT_NE(item, nullptr);
            ImGui::GetIO().AddMousePosEvent(item->CenterX(), item->CenterY());
            Settle();
        }

        void PressKey(ImGuiKey key, bool ctrl = false) {
            for (const bool down : {true, false}) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, down && ctrl);
                ImGui::GetIO().AddKeyEvent(key, down);
                Settle();
            }
        }

        /// The row of the hierarchy that shows @p name behind the icon of its node
        const ImGuiItemRecord* FindRow(StringView name) {
            const String suffix = Format(" {}", name);
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).ends_with(suffix)) {
                    return &item;
                }
            }
            return nullptr;
        }

        [[nodiscard]] bool Exists(StringView name) {
            return FindNodeBelow(ActiveScene().GetRootNode(), name) != nullptr;
        }

        [[nodiscard]] String SceneText() {
            return AuthoredNodesText(ActiveScene().GetRootNode());
        }

        void Click(const ImGuiItemRecord* item) {
            ASSERT_NE(item, nullptr);
            PressMouse({item->CenterX(), item->CenterY()});
            ReleaseMouse();
        }

        /// A press on @p item, a move to the right over several frames and the release
        void Drag(const ImGuiItemRecord* item) {
            ASSERT_NE(item, nullptr);
            const ImVec2 start{item->CenterX(), item->CenterY()};
            PressMouse(start);
            for (int i = 1; i <= kDragFrames; ++i) {
                ImGui::GetIO().AddMousePosEvent(start.x + kDragPixels * static_cast<float>(i) / kDragFrames, start.y);
                Frame();
            }
            ReleaseMouse();
        }

        /// A character per frame, as a person types
        void Type(StringView text) {
            for (const char character : text) {
                ImGui::GetIO().AddInputCharacter(static_cast<unsigned int>(character));
                Frame();
                Frame();
            }
        }

        void PressEnter() {
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
            Frame();
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
            Settle();
        }

        [[nodiscard]] static size_t StepCount() {
            return History().GetSteps().GetStepCount();
        }

        [[nodiscard]] float BoardX() {
            return Require(Node("Board").GetComponent<TransformComponent>()).GetPosition2D().x;
        }

        [[nodiscard]] Scene& ActiveScene() {
            return Require(_manager->GetActiveScene());
        }

        [[nodiscard]] SceneNode& Node(StringView name) {
            return Require(FindNodeBelow(ActiveScene().GetRootNode(), name));
        }

        /// A call of a control client, answered with no frame of the editor in between
        void ClientCall(StringView method, StringView params) {
            ControlReply reply;
            _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); });
            _service.Drain();
            ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        }

        void Select(SceneNode& node) {
            SelectSceneNodeRequestEvent::Emit(&ActiveScene(), &node);
            Settle();
        }

        [[nodiscard]] bool IsDirty() const {
            return _editor->GetInspected().dirty;
        }

        /// A row with an argument, run as a button or an agent runs it
        void RunWith(PoolString command, StringView argument) {
            EditorCommandEvent::Emit(command, String(argument));
            Settle();
        }

        [[nodiscard]] bool NodeFileExists(StringView name) {
            return PathExists(_dir / "nodes" / StringView(Format("{}.xml", name)));
        }

        /// A Play as the editor's button asks for it, from the scenes as they are edited
        void Play() {
            CoreManager::GetPlaySession().BeginEditing();
            CoreManager::GetPlaySession().Play(true);
            Settle();
        }

        void Stop() {
            CoreManager::GetPlaySession().Stop();
            Settle();
        }

        [[nodiscard]] UIElement& Panel() {
            return Require(Require(Node("Hud").GetComponent<UICanvasComponent>()).GetRoot().FindByName("Panel"_intern));
        }

        /// A move of the element "Panel" as a drag in the viewport tells it, which is a step and waits for its node file
        void MovePanel() {
            SceneNode& hud = Node("Hud");
            UIElement& panel = Panel();
            const UIRectSpec before = panel.style.rect;
            UIRectDragEvent::Emit(UIRectDragPhase::Begin, &ActiveScene(), &hud, &panel, before, before, true);
            panel.style.rect.x.value += kDragPixels;
            UIRectDragEvent::Emit(UIRectDragPhase::Commit, &ActiveScene(), &hud, &panel, before, panel.style.rect, true);
        }

        /// A press of the move gizmo on @p nodes and a drag of it to the right; the caller ends the session
        void MoveWithGizmo(GizmoEditSession& session, Span<SceneNode* const> nodes) {
            Vector<Gizmo::Item> items;
            for (SceneNode* const node : nodes) {
                items.push_back(ItemOf(*node));
            }
            ASSERT_TRUE(session.Begin(ActiveScene(), nodes, items, Gizmo::Tool::Translate, Gizmo::Space::World, Gizmo::Handle::Free, Vec2{}, Gizmo::SnapSettings{}));
            session.Update(ActiveScene(), Vec2{kDragPixels, 0.0f}, false, false);
        }

        /// Gives the element "Panel" a size and a layout, without which no drag takes it
        void SizePanel() {
            UIElement& panel = Panel();
            panel.style.rect.width = UILength::Px(200.0f);
            panel.style.rect.height = UILength::Px(100.0f);
            UICanvasComponent& canvas = Require(Node("Hud").GetComponent<UICanvasComponent>());
            canvas.Invalidate();
            canvas.UpdateLayout(kDisplaySize.x, kDisplaySize.y);
        }

        /// A press on the body of the sized element "Panel" and a drag of it to the right; the caller ends the session
        void MoveElement(UIElementEditSession& session) {
            SceneNode& hud = Node("Hud");
            UICanvasComponent& canvas = Require(hud.GetComponent<UICanvasComponent>());
            ASSERT_TRUE(session.BeginHandle(ActiveScene(), hud, canvas, Panel(), UIDragHandle::Body, Vec2{}));
            session.Update({.pointer = {kDragPixels, 0.0f}, .snap = false});
        }

        /// The ids of the unsaved documents of the editor: the scene and the node files that wait for a Save
        [[nodiscard]] size_t UnsavedNodeFiles() {
            Vector<EditorDocumentState> documents;
            _editor->AppendDocuments(documents);
            return static_cast<size_t>(eastl::count_if(documents.begin(), documents.end(), [](const EditorDocumentState& document) { return document.kind == EditorDocumentKind::NodeFile; }));
        }

        Path _dir;
        Path _sceneFile;
        ControlService _service;
        FileSystem _fileSystem;
        ConfigManager _config{_fileSystem};
        IntrusivePtr<SceneManager> _manager;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<AssetPanelWidget> _toolbar;
        IntrusivePtr<AssetPanelWidget> _inspector;
        IntrusivePtr<SceneEditorWidget> _editor;
    };

    TEST_F(SceneEditorUndoTest, TheCommandsTakeAStepBackAndRepeatItAndTheUnsavedMarkFollowsTheSave) {
        ASSERT_TRUE(History().RenameNode(ActiveScene(), Node("Board"), "Renamed"_intern));
        EXPECT_TRUE(IsDirty());

        Run(EditorCommandIds::kEditUndo);

        EXPECT_EQ(Node("Board").GetName(), "Board"_intern);
        EXPECT_FALSE(IsDirty());
        EXPECT_EQ(_editor->GetInspected().name, StringView("Board")) << "the node of the step is not selected";

        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(_editor->GetInspected().name, StringView("Renamed"));
        ASSERT_TRUE(IsDirty());

        const String loaded = ReadFile(_sceneFile);
        Run(EditorCommandIds::kSceneSave);
        EXPECT_NE(ReadFile(_sceneFile), loaded);
        EXPECT_FALSE(IsDirty());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_TRUE(IsDirty()) << "the file holds the name that was taken back";
        Run(EditorCommandIds::kEditRedo);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, AnUndoneRemovalSelectsTheNodeThatCameBackAndItsRedoLeavesNothingSelected) {
        Select(Node("Cell"));
        ASSERT_TRUE(History().RemoveNode(ActiveScene(), Node("Cell")));
        Settle();
        ASSERT_FALSE(_editor->GetInspected().hasSelection);

        Run(EditorCommandIds::kEditUndo);

        EXPECT_EQ(_editor->GetInspected().name, StringView("Cell"));
        EXPECT_EQ(_editor->GetInspected().selectionCount, 1u);

        Run(EditorCommandIds::kEditRedo);
        EXPECT_FALSE(_editor->GetInspected().hasSelection);
    }

    // No history, so no event tells the editor, and nothing else holds the node: what still points at it would read freed memory
    TEST_F(SceneEditorUndoTest, ASelectedNodeTheAppRemovedIsNotReadByTheNextFrame) {
        Select(Node("Cell"));
        ASSERT_TRUE(_editor->GetInspected().hasSelection);
        Node("Board").RemoveChild(&Node("Cell"));

        Frame();

        EXPECT_FALSE(_editor->GetInspected().hasSelection);

        ASSERT_NO_FATAL_FAILURE(Click(FindRow("Token")));
        ASSERT_TRUE(_editor->GetInspected().hasSelection);
        ActiveScene().GetRootNode().RemoveChild(&Node("Token"));
        ImGui::GetIO().AddKeyEvent(ImGuiKey_F2, true);

        Frame();

        EXPECT_FALSE(_editor->GetInspected().hasSelection);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_F2, false);
        Settle();
        EXPECT_FALSE(ImGui::GetIO().WantTextInput) << "a rename field of no node";
    }

    TEST_F(SceneEditorUndoTest, ARenamedNodeRemovedOutsideThePanelIsNotReadByADeleteOfAnotherRow) {
        Select(Node("Cell"));
        ASSERT_NO_FATAL_FAILURE(Click(FindRow("Cell")));
        PressKey(ImGuiKey_F2);
        ASSERT_TRUE(ImGui::GetIO().WantTextInput) << "no rename field";
        ASSERT_TRUE(History().RemoveNode(ActiveScene(), Node("Cell")));
        Settle();

        ASSERT_NO_FATAL_FAILURE(RightClick(FindRow("Board")));
        ASSERT_NO_FATAL_FAILURE(Click(FindText("Delete")));
        Settle();

        EXPECT_FALSE(Exists("Board"));
        EXPECT_FALSE(_editor->GetInspected().hasSelection);
    }

    TEST_F(SceneEditorUndoTest, ARectTakenBackAfterASaveWaitsForItsNodeFileAgain) {
        UICanvasComponent& canvas = Require(Node("Hud").GetComponent<UICanvasComponent>());
        UIElement& panel = Require(canvas.GetRoot().FindByName("Panel"_intern));
        SceneEditCapture capture;
        IComponent* const edited[] = {&canvas};
        History().BeginEdit(ActiveScene(), capture, edited);
        panel.style.rect.x.value += 25.0f;
        ASSERT_TRUE(History().CommitEdit(ActiveScene(), capture, "Move the panel"));
        History().MarkSaved();
        ASSERT_EQ(UnsavedNodeFiles(), 0u);

        Run(EditorCommandIds::kEditUndo);

        EXPECT_EQ(UnsavedNodeFiles(), 1u);
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(UnsavedNodeFiles(), 0u) << "the files hold this rect already";
    }

    TEST_F(SceneEditorUndoTest, ASaveWarnsWhenANodeFileTakesNoWrite) {
        const WarningRecorder warnings;
        MovePanel();
        Run(EditorCommandIds::kSceneSave);
        ASSERT_EQ(warnings.count, 0u);

        WriteFile(_dir / "nodes" / "UndoPanel.xml", "<node");
        MovePanel();
        Run(EditorCommandIds::kSceneSave);

        EXPECT_EQ(warnings.count, 1u);
        EXPECT_FALSE(IsDirty()) << "the scene itself is saved";
    }

    TEST_F(SceneEditorUndoTest, InRemoteModeUndoLeavesTheLocalSceneAsItIs) {
        ASSERT_TRUE(History().RenameNode(ActiveScene(), Node("Board"), "Renamed"_intern));
        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession session(endpoint.Factory());
        const RemoteSessionHandle handle = RemoteSessionRegistry::GetInstance().Register(session);
        ASSERT_TRUE(session.Attach(kAddress).has_value());

        Run(EditorCommandIds::kEditUndo);

        EXPECT_NE(FindNodeBelow(ActiveScene().GetRootNode(), "Renamed"), nullptr);
        EXPECT_TRUE(History().GetSteps().CanUndo());
        session.Detach();
    }

    TEST_F(SceneEditorUndoTest, WhileAnotherDocumentIsTheUndoTargetTheCommandsLeaveTheSceneAndAClickInTheEditorTakesThemBack) {
        EditorUndoRegistry& registry = EditorUndoRegistry::GetInstance();
        ASSERT_TRUE(History().RenameNode(ActiveScene(), Node("Board"), "Renamed"_intern));
        OtherUndoTarget other;
        // The focus leaves the editor, as for work in another panel
        PressMouse({kDisplaySize.x - 1.0f, kDisplaySize.y - 1.0f});
        ReleaseMouse();
        registry.Focus(other);

        Run(EditorCommandIds::kEditUndo);

        EXPECT_TRUE(Exists("Renamed"));
        EXPECT_TRUE(registry.IsTarget(other));

        PressMouse(kTitleBarPoint);
        ReleaseMouse();
        EXPECT_TRUE(registry.IsSceneTarget());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_TRUE(Exists("Board"));
    }

    TEST_F(SceneEditorUndoTest, AFileDroppedOntoTheViewportMakesTheSceneTheUndoTarget) {
        OtherUndoTarget other;
        EditorUndoRegistry::GetInstance().Focus(other);

        ViewportAssetDropEvent::Emit(AssetKind::Sound, "assets/drop.wav"_intern, 10.0f, 10.0f);

        // Ahead of the next frame, which brings the editor to the front
        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsSceneTarget());
        EXPECT_EQ(StepCount(), 1u);
    }

    TEST_F(SceneEditorUndoTest, TheUndoChordsRunOnlyWhileNoTextFieldHasTheKeyboardAndNoItemIsHeld) {
        const HotkeyMap hotkeys;
        const CommandRecorder recorder;
        char text[32] = "two words";
        bool focusText = false;
        ImVec2 button;
        const auto frame = [&] {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::Begin("Hotkeys");
            DispatchEditorHotkeys(hotkeys);
            if (focusText) {
                ImGui::SetKeyboardFocusHere();
                focusText = false;
            }
            ImGui::InputText("##text", text, sizeof(text));
            ImGui::Button("Held");
            button = ImVec2((ImGui::GetItemRectMin().x + ImGui::GetItemRectMax().x) * 0.5f, (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f);
            ImGui::End();
            ImGui::Render();
        };
        const auto frames = [&] {
            for (int i = 0; i < kSettleFrames; ++i) {
                frame();
            }
        };
        const auto press = [&](ImGuiKey key, bool shift) {
            for (const bool down : {true, false}) {
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, down);
                ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, down && shift);
                ImGui::GetIO().AddKeyEvent(key, down);
                frames();
            }
        };

        focusText = true;
        frames();
        ASSERT_TRUE(ImGui::GetIO().WantTextInput);
        press(ImGuiKey_Z, false);
        press(ImGuiKey_Z, true);
        EXPECT_TRUE(recorder.commands.empty()) << "a text field has the keyboard";

        // A press on the button takes the keyboard from the field and holds an item, as a drag does
        ImGui::GetIO().AddMousePosEvent(button.x, button.y);
        frames();
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        frames();
        ASSERT_FALSE(ImGui::GetIO().WantTextInput);
        press(ImGuiKey_Z, false);
        EXPECT_TRUE(recorder.commands.empty()) << "a drag is in progress";
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        frames();

        press(ImGuiKey_Z, false);
        press(ImGuiKey_Z, true);
        // The chord of mode.toggle is the application's to read
        press(ImGuiKey_E, true);
        EXPECT_EQ(recorder.commands, (Vector<PoolString>{EditorCommandIds::kEditUndo, EditorCommandIds::kEditRedo}));
    }

    TEST_F(SceneEditorUndoTest, ADragOverSeveralFramesIsOneStepAndTwoDragsAreTwo) {
        Select(Node("Board"));
        ASSERT_NO_FATAL_FAILURE(Click(FindText("TransformComponent##card")));

        ASSERT_NO_FATAL_FAILURE(Drag(Find("x")));
        const float first = BoardX();
        ASSERT_NE(first, 10.0f);
        EXPECT_EQ(StepCount(), 1u);
        ASSERT_NO_FATAL_FAILURE(Drag(Find("x")));
        ASSERT_NE(BoardX(), first);
        EXPECT_EQ(StepCount(), 2u);

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(BoardX(), first);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(BoardX(), 10.0f);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, ADragOfTheDegreesOfAPlanarTransformWritesTheQuaternionInOneStep) {
        Select(Node("Board"));
        ASSERT_NO_FATAL_FAILURE(Click(FindText("TransformComponent##card")));
        TransformComponent& transform = Require(Node("Board").FindTransform());
        const Vector<String> loaded = ComponentTexts(Node("Board"));
        ASSERT_EQ(transform.GetWorldPlacement().rotationDegrees, 0.0f);

        ASSERT_NO_FATAL_FAILURE(Drag(Find("rotation")));

        const float degrees = transform.GetRotationDegrees();
        ASSERT_NE(degrees, 0.0f);
        EXPECT_NE(transform.GetRotation().z, 0.0f);
        EXPECT_EQ(transform.GetWorldPlacement().rotationDegrees, degrees);
        EXPECT_EQ(StepCount(), 1u);
        EXPECT_EQ(Find("z"), nullptr);

        Run(EditorCommandIds::kEditUndo);

        EXPECT_EQ(ComponentTexts(Node("Board")), loaded);
        EXPECT_EQ(Require(Node("Board").FindTransform()).GetWorldPlacement().rotationDegrees, 0.0f);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, ATypedNameIsOneStep) {
        Select(Node("Board"));
        ASSERT_NO_FATAL_FAILURE(Click(Find("##node_name")));

        Type("xyz");
        PressEnter();

        ASSERT_NE(_editor->GetInspected().name, StringView("Board"));
        EXPECT_EQ(StepCount(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(_editor->GetInspected().name, StringView("Board"));
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, AHeldLayerButtonIsOneStepAndTheNextClickAnother) {
        Select(Node("Board"));
        const ImGuiItemRecord* const plus = Find("+");
        ASSERT_NE(plus, nullptr);

        PressMouse({plus->CenterX(), plus->CenterY()});
        for (int i = 0; i < kHeldFrames; ++i) {
            Frame();
        }
        ReleaseMouse();
        const int32_t held = Node("Board").GetLayer();
        ASSERT_GT(held, 2) << "the button did not repeat";
        EXPECT_EQ(StepCount(), 1u);
        ASSERT_NO_FATAL_FAILURE(Click(Find("+")));
        EXPECT_EQ(StepCount(), 2u);

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(Node("Board").GetLayer(), held);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(Node("Board").GetLayer(), 1);
    }

    TEST_F(SceneEditorUndoTest, TypingInOneFieldAndThenInAnotherOfTheSameComponentIsTwoSteps) {
        Select(Node("Board"));
        MakeWindowTall();
        ASSERT_NO_FATAL_FAILURE(Click(FindText("TextComponent##card")));
        const Vector<String> loaded = ComponentTexts(Node("Board"));

        ASSERT_NO_FATAL_FAILURE(Click(Find("text")));
        Type("ab");
        const Vector<String> typed = ComponentTexts(Node("Board"));
        // The press that takes up the second field ends the first one's gesture in the same frame
        ASSERT_NO_FATAL_FAILURE(Click(Find("fontFamily")));
        Type("cd");
        PressEnter();

        ASSERT_NE(typed, loaded);
        ASSERT_NE(ComponentTexts(Node("Board")), typed);
        EXPECT_EQ(StepCount(), 2u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Board")), typed);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Board")), loaded);
    }

    TEST_F(SceneEditorUndoTest, ANameTypedInTheInspectorIsAppliedWhenTheFieldIsLeftAndIsOneStep) {
        Select(Node("Board"));
        SceneNode& board = Node("Board");

        ASSERT_NO_FATAL_FAILURE(Click(FindText("##node_name")));
        Type("Zq");
        EXPECT_EQ(board.GetName(), "Board"_intern);
        EXPECT_FALSE(PoolString::Find(StringView("BoardZ"))) << "a key typed reached the pool";
        EXPECT_FALSE(PoolString::Find(StringView("BoardZq")));
        // A press on a row selects at once; a press on the empty part of the window only leaves the field
        PressMouse(kTitleBarPoint);
        ReleaseMouse();

        EXPECT_EQ(board.GetName(), "BoardZq"_intern);
        EXPECT_EQ(StepCount(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(board.GetName(), "Board"_intern);
    }

    TEST_F(SceneEditorUndoTest, ABlankNameChangesNothingAndTheFieldShowsTheNodesNameAgain) {
        Select(Node("Board"));

        ASSERT_NO_FATAL_FAILURE(Click(FindText("##node_name")));
        PressKey(ImGuiKey_A, true);
        Type("  ");
        PressEnter();

        EXPECT_EQ(Node("Board").GetName(), "Board"_intern);
        EXPECT_EQ(StepCount(), 0u);
        // Typed behind what the field shows now
        ASSERT_NO_FATAL_FAILURE(Click(FindText("##node_name")));
        PressKey(ImGuiKey_End);
        Type("2");
        PressEnter();
        EXPECT_TRUE(Exists("Board2"));
    }

    TEST_F(SceneEditorUndoTest, ASelectionChangeWhileANameIsTypedRenamesNothing) {
        Select(Node("Board"));
        ASSERT_NO_FATAL_FAILURE(Click(FindText("##node_name")));
        Type("x");
        Select(Node("Token"));
        PressEnter();
        EXPECT_TRUE(Exists("Board"));
        EXPECT_TRUE(Exists("Token"));

        // The same through a press on another row, which selects while the field is still held
        ASSERT_NO_FATAL_FAILURE(Click(FindText("##node_name")));
        Type("y");
        ASSERT_NO_FATAL_FAILURE(Click(FindRow("Board")));
        PressEnter();
        EXPECT_TRUE(Exists("Board"));
        EXPECT_TRUE(Exists("Token"));
        EXPECT_EQ(StepCount(), 0u);

        // A field taken up and not typed into takes nothing along either
        ASSERT_NO_FATAL_FAILURE(Click(FindText("##node_name")));
        Select(Node("Token"));
        PressEnter();
        EXPECT_TRUE(Exists("Token"));
        EXPECT_EQ(StepCount(), 0u);
    }

    TEST_F(SceneEditorUndoTest, APoolStringFieldTakesItsTextWhenItIsLeftAndTwoFieldsAreTwoSteps) {
        Node("Token").AddComponent(New<AudioSourceComponent>());
        Select(Node("Token"));
        MakeWindowTall();
        ASSERT_NO_FATAL_FAILURE(Click(FindText("AudioSourceComponent##card")));
        const Vector<String> loaded = ComponentTexts(Node("Token"));

        ASSERT_NO_FATAL_FAILURE(Click(Find("playAction")));
        Type("jp");
        EXPECT_EQ(ComponentTexts(Node("Token")), loaded);
        EXPECT_FALSE(PoolString::Find(StringView("jp")));
        // The field above: it takes the keyboard before the one that is left is drawn
        ASSERT_NO_FATAL_FAILURE(Click(Find("clip")));
        const Vector<String> first = ComponentTexts(Node("Token"));
        EXPECT_NE(first, loaded);
        Type("kv");
        EXPECT_EQ(ComponentTexts(Node("Token")), first);
        PressEnter();

        EXPECT_NE(ComponentTexts(Node("Token")), first);
        EXPECT_EQ(StepCount(), 2u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Token")), first);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Token")), loaded);
    }

    TEST_F(SceneEditorUndoTest, ATextLeftByTabAndTheNextFieldsEditAreTwoSteps) {
        Node("Token").AddComponent(New<AudioSourceComponent>());
        Select(Node("Token"));
        ASSERT_NO_FATAL_FAILURE(Click(FindText("AudioSourceComponent##card")));
        const Vector<String> loaded = ComponentTexts(Node("Token"));

        ASSERT_NO_FATAL_FAILURE(Click(Find("clip")));
        Type("kv");
        // To the volume, which is a number field then: its step must not take the committed text along
        PressKey(ImGuiKey_Tab);
        const Vector<String> first = ComponentTexts(Node("Token"));
        ASSERT_NE(first, loaded);
        Type("0");
        PressEnter();

        ASSERT_NE(ComponentTexts(Node("Token")), first);
        EXPECT_EQ(StepCount(), 2u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Token")), first);
    }

    TEST_F(SceneEditorUndoTest, ATextTypedForOneNodeNeverReachesTheSameFieldOfAnother) {
        Node("Token").AddComponent(New<AudioSourceComponent>());
        Node("Board").AddComponent(New<AudioSourceComponent>());
        Select(Node("Token"));
        // The cards stay open from node to node, by their type and their place among it
        MakeWindowTall();
        ASSERT_NO_FATAL_FAILURE(Click(FindText("AudioSourceComponent##card")));
        const Vector<String> token = ComponentTexts(Node("Token"));

        // The field has the same id and the same empty value at both nodes only when the component is at the same place
        Node("Board").RemoveComponent("TextComponent"_intern);
        Settle();
        const Vector<String> board = ComponentTexts(Node("Board"));

        ASSERT_NO_FATAL_FAILURE(Click(Find("playAction")));
        Type("jp");
        Select(Node("Board"));
        PressEnter();

        EXPECT_EQ(ComponentTexts(Node("Token")), token);
        EXPECT_EQ(ComponentTexts(Node("Board")), board);
        EXPECT_EQ(StepCount(), 0u);
    }

    TEST_F(SceneEditorUndoTest, TheResetArrowAndTheResetAndRemoveOfACardAreAStepEach) {
        Select(Node("Board"));
        ASSERT_NO_FATAL_FAILURE(Click(FindText("TransformComponent##card")));
        const Vector<String> loaded = ComponentTexts(Node("Board"));

        ASSERT_NO_FATAL_FAILURE(Click(FindText("##reset_x")));
        ASSERT_EQ(BoardX(), 0.0f);
        EXPECT_EQ(StepCount(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Board")), loaded);

        ASSERT_NO_FATAL_FAILURE(Click(FindText("##card_menu")));
        ASSERT_NO_FATAL_FAILURE(Click(FindText(" Reset")));
        ASSERT_NE(ComponentTexts(Node("Board")), loaded);
        EXPECT_EQ(StepCount(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Board")), loaded);

        ASSERT_NO_FATAL_FAILURE(Click(FindText("##card_menu")));
        ASSERT_NO_FATAL_FAILURE(Click(FindText(" Remove")));
        ASSERT_FALSE(Node("Board").GetComponent<TransformComponent>());
        EXPECT_EQ(StepCount(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Board")), loaded);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, TheCheckboxOfACardAndAnEditOfACustomInspectorAreUndone) {
        Select(Node("Cell"));
        const Vector<String> loaded = ComponentTexts(Node("Cell"));

        ASSERT_NO_FATAL_FAILURE(Click(FindText("##card_enabled")));
        ASSERT_FALSE(Require(Node("Cell").GetComponent<ClickableComponent>()).IsEnabled());
        const Vector<String> disabled = ComponentTexts(Node("Cell"));
        ASSERT_NO_FATAL_FAILURE(Click(FindText("ClickableComponent##card")));
        ASSERT_NO_FATAL_FAILURE(Click(Find("blocksInput")));
        ASSERT_NE(ComponentTexts(Node("Cell")), disabled);
        EXPECT_EQ(StepCount(), 2u);

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Cell")), disabled);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Cell")), loaded);
        EXPECT_TRUE(Require(Node("Cell").GetComponent<ClickableComponent>()).IsEnabled());
    }

    TEST_F(SceneEditorUndoTest, ADragOfAnElementsRectInTheInspectorIsOneStepAndNotesItsNodeFile) {
        UICanvasComponent& canvas = Require(Node("Hud").GetComponent<UICanvasComponent>());
        UIElement& panel = Require(canvas.GetRoot().FindByName("Panel"_intern));
        // The rect section of the inspector is for a canvas that has been laid out
        canvas.UpdateLayout(kDisplaySize.x, kDisplaySize.y);
        SelectUIElementRequestEvent::Emit(&ActiveScene(), &Node("Hud"), &panel);
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(FindText("UICanvasComponent##card")));
        // The numbers of the rect lie below what the window shows at its first size
        MakeWindowTall();
        const UIRectSpec loaded = panel.style.rect;

        // The first number of the rect section is X
        ASSERT_NO_FATAL_FAILURE(Drag(Find("##value")));

        ASSERT_NE(panel.style.rect, loaded);
        EXPECT_EQ(StepCount(), 1u);
        EXPECT_EQ(UnsavedNodeFiles(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(panel.style.rect, loaded);
        EXPECT_EQ(UnsavedNodeFiles(), 0u);
    }

    TEST_F(SceneEditorUndoTest, AnElementOfARebuiltScreenIsLetGoAndAnInlineOneStaysSelected) {
        constexpr StringView kScreen = "assets/scene_editor_screen_test/screen.ui.xml";
        const Path root = AbsoluteNormalPath(_dir / "content");
        const Path screen = root / "assets" / "scene_editor_screen_test" / "screen.ui.xml";
        MakeDirectory(screen.Parent());
        const auto write = [&screen](StringView name) { WriteFile(screen, Format(R"(<ui><elements><element type="UIElement" name="{}"/></elements></ui>)", name)); };
        write("First");
        FileSystem& engine = CoreManager::GetFileSystem();
        const Vector<Path> engineLayers = engine.GetMountLayers(MountPoints::assets);
        ASSERT_TRUE(engine.Mount(MountPoints::assets, root / "assets"));
        FileSystem content;
        content.AddContentRoot(root);
        content.Initialize();
        FileWatcher watcher{content};
        watcher.Start(New<FakeFileWatchBackend>());
        UIDocumentHotReload& hotReload = CoreManager::GetUIDocumentHotReload();
        hotReload.StartWatching(watcher);
        const ScopeGuard restore([&] {
            hotReload.StopWatching();
            CoreManager::GetResourceManager().ClearCache();
            engine.Unmount(MountPoints::assets);
            for (const Path& layer : engineLayers) {
                engine.Mount(MountPoints::assets, layer);
            }
        });
        UICanvasComponent& canvas = Require(Node("Hud").GetComponent<UICanvasComponent>());
        canvas._source = PoolString::Intern(kScreen);
        ASSERT_TRUE(hotReload.Reload(kScreen));
        SelectionRecorder told;
        const auto select = [&](const char* name) {
            SelectUIElementRequestEvent::Emit(&ActiveScene(), &Node("Hud"), &Require(canvas.GetRoot().FindByName(PoolString::Intern(name))));
            Settle();
        };

        select("First");
        ASSERT_NE(told.element, nullptr);
        write("Second");
        ASSERT_TRUE(hotReload.Reload(kScreen));
        Settle();
        EXPECT_EQ(told.element, nullptr);

        select("Panel");
        const UIElement* const panel = told.element;
        ASSERT_NE(panel, nullptr);
        write("Third");
        ASSERT_TRUE(hotReload.Reload(kScreen));
        Settle();
        EXPECT_EQ(told.element, panel);
    }

    TEST_F(SceneEditorUndoTest, ADeleteAndADuplicateFromTheHierarchyKeysAreUndoneAndTheSelectionFollows) {
        Select(Node("Cell"));
        ASSERT_NO_FATAL_FAILURE(Click(FindRow("Cell")));

        PressKey(ImGuiKey_Delete);
        ASSERT_FALSE(Exists("Cell"));
        EXPECT_EQ(StepCount(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(_editor->GetInspected().name, StringView("Cell"));
        EXPECT_FALSE(IsDirty());
        Run(EditorCommandIds::kEditRedo);
        EXPECT_FALSE(Exists("Cell"));
        EXPECT_FALSE(_editor->GetInspected().hasSelection);
        Run(EditorCommandIds::kEditUndo);

        ASSERT_NO_FATAL_FAILURE(Click(FindRow("Cell")));
        PressKey(ImGuiKey_D, true);
        const String copy(_editor->GetInspected().name);
        ASSERT_NE(copy, "Cell");
        EXPECT_EQ(StepCount(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_FALSE(Exists(copy));
        EXPECT_FALSE(_editor->GetInspected().hasSelection);
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(_editor->GetInspected().name, StringView(copy));
    }

    TEST_F(SceneEditorUndoTest, ARenameAndAnAddedComponentFromTheHierarchyAreAStepEach) {
        Select(Node("Cell"));
        ASSERT_NO_FATAL_FAILURE(Click(FindRow("Cell")));
        const String loaded = SceneText();

        PressKey(ImGuiKey_F2);
        // The field starts with the whole name selected
        Type("Tile");
        PressEnter();
        ASSERT_EQ(_editor->GetInspected().name, StringView("Tile"));
        EXPECT_EQ(StepCount(), 1u);
        const String renamed = SceneText();

        // The Add Component menu lists every type of the executable, the test ones too: a window of the usual height shows only a part
        ImGui::GetIO().DisplaySize = kTallDisplaySize;
        Settle();
        ASSERT_NO_FATAL_FAILURE(RightClick(FindRow("Tile")));
        ASSERT_NO_FATAL_FAILURE(MouseOver(FindRow("Add Component")));
        ASSERT_NO_FATAL_FAILURE(Click(FindRow("TextComponent")));
        ASSERT_TRUE(Node("Tile").GetComponent("TextComponent"));
        EXPECT_EQ(StepCount(), 2u);

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), renamed);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), loaded);
        EXPECT_FALSE(IsDirty());
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(SceneText(), renamed);
        EXPECT_EQ(_editor->GetInspected().name, StringView("Tile"));
    }

    TEST_F(SceneEditorUndoTest, ARowDraggedOntoAnotherAndADroppedContentFileAreAStepEach) {
        Select(Node("Cell"));
        const String loaded = SceneText();
        const ImGuiItemRecord* const cell = FindRow("Cell");
        const ImGuiItemRecord* const hud = FindRow("Hud");
        ASSERT_NE(cell, nullptr);
        ASSERT_NE(hud, nullptr);

        const ImVec2 target{hud->CenterX(), hud->CenterY()};
        PressMouse({cell->CenterX(), cell->CenterY()});
        ImGui::GetIO().AddMousePosEvent(target.x, target.y);
        Settle();
        ReleaseMouse();
        ASSERT_EQ(Node("Cell").GetParent(), &Node("Hud"));
        EXPECT_EQ(StepCount(), 1u);
        const String moved = SceneText();

        ViewportAssetDropEvent::Emit(AssetKind::Sound, "assets/undo_probe_click.wav"_intern, 0.0f, 0.0f);
        Settle();
        ASSERT_EQ(_editor->GetInspected().name, StringView("undo_probe_click"));
        EXPECT_EQ(StepCount(), 2u);

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), moved);
        EXPECT_FALSE(_editor->GetInspected().hasSelection);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), loaded);
        EXPECT_EQ(_editor->GetInspected().name, StringView("Cell"));
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, AGizmoDragOfSeveralNodesIsOneStepAndACancelledOneIsNone) {
        const String loaded = SceneText();
        SceneNode* const nodes[] = {&Node("Board"), &Node("Token")};
        GizmoEditSession session;

        ASSERT_NO_FATAL_FAILURE(MoveWithGizmo(session, nodes));
        session.Abort(&ActiveScene());
        EXPECT_EQ(StepCount(), 0u);
        EXPECT_FALSE(IsDirty());

        ASSERT_NO_FATAL_FAILURE(MoveWithGizmo(session, nodes));
        session.Finish(ActiveScene());
        const String moved = SceneText();
        ASSERT_NE(moved, loaded);
        EXPECT_EQ(StepCount(), 1u);
        EXPECT_TRUE(IsDirty());

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), loaded);
        EXPECT_FALSE(IsDirty());
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(SceneText(), moved);
    }

    TEST_F(SceneEditorUndoTest, AScaleDragOfANodeWithARectIsOneStepThatRestoresItsSizeAndDropsTheMarksOfWhatItMoved) {
        SceneNode& token = Node("Token");
        const String loaded = SceneText();
        const uint64_t id = token.GetRuntimeId();
        const StringView rectType = RectComponent::GetStaticTypeName();
        const StringView transformType = TransformComponent::GetStaticTypeName();
        TouchHighlights& highlights = TouchHighlights::GetInstance();
        highlights.Connect(_service.Touches());
        const IntrusivePtr<ControlClient> agent = _service.OpenLocalClient("agent");
        _service.ReportTouch(agent.Get(), id, rectType, "width");
        _service.ReportTouch(agent.Get(), id, rectType, "pivotX");
        _service.ReportTouch(agent.Get(), id, transformType, "x");
        highlights.Update(0.0f);
        SceneNode* const nodes[] = {&token};
        const Vector<Gizmo::Item> items{ItemOf(token)};
        GizmoEditSession session;

        // The top left corner, pulled out: the position and the size change
        ASSERT_TRUE(session.Begin(ActiveScene(), nodes, items, Gizmo::Tool::Scale, Gizmo::Space::Local, Gizmo::Handle::Corner0, Vec2{200.0f, 0.0f}, Gizmo::SnapSettings{}));
        session.Update(ActiveScene(), Vec2{190.0f, -10.0f}, false, false);
        session.Finish(ActiveScene());

        const RectComponent& rect = Require(token.FindRect());
        EXPECT_EQ(rect.GetSize(), (Vec2{30.0f, 30.0f}));
        EXPECT_EQ(StepCount(), 1u);
        EXPECT_EQ(highlights.FindMark(id, rectType, "width"), nullptr);
        EXPECT_EQ(highlights.FindMark(id, transformType, "x"), nullptr);
        EXPECT_EQ(highlights.FindMark(id, rectType, "pivotX"), agent.Get());
        const String scaled = SceneText();

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(rect.GetSize(), (Vec2{20.0f, 20.0f}));
        EXPECT_EQ(SceneText(), loaded);
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(rect.GetSize(), (Vec2{30.0f, 30.0f}));
        EXPECT_EQ(SceneText(), scaled);
    }

    TEST_F(SceneEditorUndoTest, AMoveBelowATurnedNodeDropsTheMarksOfTheLocalValuesItWroteAndUndoRestoresThem) {
        Require(Node("Board").FindTransform()).SetRotationDegrees(30.0f);
        SceneNode& cell = Node("Cell");
        AddNodeBox(cell, {5.0f, 5.0f, 10.0f, 10.0f});
        const uint64_t id = cell.GetRuntimeId();
        const StringView transformType = TransformComponent::GetStaticTypeName();
        const Vector<String> loaded = ComponentTexts(cell);
        TouchHighlights& highlights = TouchHighlights::GetInstance();
        highlights.Connect(_service.Touches());
        const IntrusivePtr<ControlClient> agent = _service.OpenLocalClient("agent");
        _service.ReportTouch(agent.Get(), id, transformType, "x");
        _service.ReportTouch(agent.Get(), id, transformType, "y");
        _service.ReportTouch(agent.Get(), id, transformType, "rotation");
        highlights.Update(0.0f);
        SceneNode* const nodes[] = {&cell};
        GizmoEditSession session;

        // Along the screen's x alone, which below a turn is a move along both axes of the parent
        MoveWithGizmo(session, nodes);
        session.Finish(ActiveScene());

        EXPECT_EQ(StepCount(), 1u);
        EXPECT_EQ(highlights.FindMark(id, transformType, "x"), nullptr);
        EXPECT_EQ(highlights.FindMark(id, transformType, "y"), nullptr);
        EXPECT_EQ(highlights.FindMark(id, transformType, "rotation"), agent.Get());

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(ComponentTexts(Node("Cell")), loaded);
    }

    TEST_F(SceneEditorUndoTest, ADragOfAnElementInTheViewportIsOneStepAndACancelledOneIsNone) {
        SceneNode& hud = Node("Hud");
        UIElement& panel = Require(Require(hud.GetComponent<UICanvasComponent>()).GetRoot().FindByName("Panel"_intern));
        const UIRectSpec loaded = panel.style.rect;
        UIRectSpec moved = loaded;
        moved.x.value += kDragPixels;
        /// The events and the writes of a UIElementEditSession, which needs a laid out canvas
        const auto drag = [&](UIRectDragPhase end) {
            UIRectDragEvent::Emit(UIRectDragPhase::Begin, &ActiveScene(), &hud, &panel, loaded, loaded, true);
            panel.style.rect = moved;
            UIRectDragEvent::Emit(UIRectDragPhase::Change, &ActiveScene(), &hud, &panel, loaded, moved, true);
            if (end == UIRectDragPhase::Cancel) {
                panel.style.rect = loaded;
                UIRectDragEvent::Emit(end, &ActiveScene(), &hud, &panel, moved, loaded, true);
            } else {
                UIRectDragEvent::Emit(end, &ActiveScene(), &hud, &panel, loaded, moved, true);
            }
        };

        drag(UIRectDragPhase::Cancel);
        EXPECT_EQ(StepCount(), 0u);
        EXPECT_FALSE(IsDirty());

        drag(UIRectDragPhase::Commit);
        EXPECT_EQ(StepCount(), 1u);
        EXPECT_EQ(UnsavedNodeFiles(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(panel.style.rect, loaded);
        EXPECT_FALSE(IsDirty());
        EXPECT_EQ(UnsavedNodeFiles(), 0u);
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(panel.style.rect, moved);
        EXPECT_EQ(UnsavedNodeFiles(), 1u);
    }

    TEST_F(SceneEditorUndoTest, ANodeRemovedInTheMiddleOfAnElementDragComesBackWithTheRectOfBeforeTheDrag) {
        SizePanel();
        const UIRectSpec loaded = Panel().style.rect;
        UIElementEditSession session;
        ASSERT_NO_FATAL_FAILURE(MoveElement(session));
        ASSERT_NE(Panel().style.rect, loaded);

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Hud"})"));
        EXPECT_FALSE(session.IsActive());
        Run(EditorCommandIds::kEditUndo);

        EXPECT_EQ(Panel().style.rect, loaded);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, AClientsRemovalOfTheCanvasEndsTheDragOfItsElementAtOnce) {
        SizePanel();
        const UIRectSpec loaded = Panel().style.rect;
        UIElementEditSession session;
        ASSERT_NO_FATAL_FAILURE(MoveElement(session));

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_component", R"({"node":"Hud","component":"UICanvasComponent"})"));

        EXPECT_FALSE(session.IsActive());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(Panel().style.rect, loaded);
    }

    TEST_F(SceneEditorUndoTest, APlayInTheMiddleOfADragIsStoppedToTheSceneOfBeforeTheDragWithNoStep) {
        SizePanel();
        Node("Token").AddComponent(New<BoxColliderComponent>());
        const UIRectSpec rect = Panel().style.rect;
        const String loaded = SceneText();

        UIElementEditSession element;
        ASSERT_NO_FATAL_FAILURE(MoveElement(element));
        Play();
        element.Finish();
        Stop();
        EXPECT_EQ(Panel().style.rect, rect);
        EXPECT_EQ(SceneText(), loaded);

        GizmoEditSession gizmo;
        SceneNode* const nodes[] = {&Node("Board")};
        ASSERT_NO_FATAL_FAILURE(MoveWithGizmo(gizmo, nodes));
        ASSERT_NE(SceneText(), loaded);
        Play();
        gizmo.Finish(ActiveScene());
        Stop();
        EXPECT_EQ(SceneText(), loaded);

        BoxColliderComponent& box = Require(Node("Token").GetComponent<BoxColliderComponent>());
        const Optional<ColliderOutline> outline = OutlineCollider(box);
        ASSERT_TRUE(outline.has_value());
        const ColliderHandle& corner = outline->handles.front();
        ColliderEditSession collider;
        ASSERT_TRUE(collider.Begin(ActiveScene(), box, corner.id, corner.position, 0.0f));
        collider.Update(ActiveScene(), corner.position + Vec2{kDragPixels, kDragPixels}, false);
        ASSERT_NE(SceneText(), loaded);
        Play();
        collider.Finish(ActiveScene());
        Stop();
        EXPECT_EQ(SceneText(), loaded);

        EXPECT_EQ(StepCount(), 0u);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, ASettledFrameWithASelectionAllocatesNothing) {
        SceneNode& hud = Node("Hud");
        // The status line of an instance counts the file's instances and the rects that wait for it
        ASSERT_FALSE(hud.GetSourceRef().Empty());
        UIElement& panel = Require(Require(hud.GetComponent<UICanvasComponent>()).GetRoot().FindByName("Panel"_intern));
        const UIRectSpec loaded = panel.style.rect;
        UIRectSpec moved = loaded;
        moved.x.value += kDragPixels;
        UIRectDragEvent::Emit(UIRectDragPhase::Begin, &ActiveScene(), &hud, &panel, loaded, loaded, true);
        panel.style.rect = moved;
        UIRectDragEvent::Emit(UIRectDragPhase::Commit, &ActiveScene(), &hud, &panel, loaded, moved, true);
        ASSERT_EQ(UnsavedNodeFiles(), 1u);
        Select(hud);
        ASSERT_NO_FATAL_FAILURE(Click(FindText("UICanvasComponent##card")));
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

    TEST_F(SceneEditorUndoTest, ASelectedNodeStaysSelectedThroughAClientsRemovalOfASiblingAndItsRename) {
        Select(Node("Token"));
        const SceneNode* const token = &Node("Token");
        const SelectionRecorder told;

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Hud"})"));
        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_rename_node", R"({"node":"Token","name":"Coin"})"));
        EXPECT_EQ(told.nodes, Vector<const SceneNode*>{token});
        Settle();

        EXPECT_EQ(_editor->GetInspected().name, StringView("Coin"));
        EXPECT_EQ(_editor->GetInspected().selectionCount, 1u);
    }

    TEST_F(SceneEditorUndoTest, AClientsRemovalOfTheSelectedNodeIsToldAtOnceAndUndoTakesItBack) {
        const String loaded = SceneText();
        Select(Node("Cell"));
        const SelectionRecorder told;
        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_add_node", R"({"name":"Extra"})"));
        ASSERT_EQ(told.nodes.size(), 1u);

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Board/Cell"})"));
        EXPECT_TRUE(told.nodes.empty()) << "a subscriber still points at the removed node";
        Settle();
        EXPECT_FALSE(_editor->GetInspected().hasSelection);
        EXPECT_TRUE(IsDirty());

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(_editor->GetInspected().name, StringView("Cell"));
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), loaded);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, ANodeAClientMakesAtTheAddressOfARemovedSelectedOneIsNotSelected) {
        Select(Node("Cell"));
        const SceneNode* const removed = &Node("Cell");

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Board/Cell"})"));
        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_add_node", R"({"name":"Cell","parent":"Board"})"));
        ASSERT_EQ(&Node("Cell"), removed) << "the pool no longer reuses the address, so this case shows nothing";
        Settle();

        EXPECT_FALSE(_editor->GetInspected().hasSelection);
    }

    TEST_F(SceneEditorUndoTest, AClientsRemovalOfTheCanvasDropsTheSelectedElementAtOnce) {
        UIElement& panel = Require(Require(Node("Hud").GetComponent<UICanvasComponent>()).GetRoot().FindByName("Panel"_intern));
        const SelectionRecorder told;
        SelectUIElementRequestEvent::Emit(&ActiveScene(), &Node("Hud"), &panel);
        Settle();
        ASSERT_EQ(told.element, &panel);

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_component", R"({"node":"Hud","component":"UICanvasComponent"})"));

        EXPECT_EQ(told.element, nullptr);
        EXPECT_EQ(told.nodes, Vector<const SceneNode*>{&Node("Hud")});
        Settle();
        EXPECT_TRUE(IsDirty());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_TRUE(Node("Hud").GetComponent<UICanvasComponent>());
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, AGizmoDragEndsAtOnceWhenAClientRemovesItsNodeAndGoesOnThroughOtherEdits) {
        SceneNode* const nodes[] = {&Node("Token")};
        GizmoEditSession session;
        ASSERT_NO_FATAL_FAILURE(MoveWithGizmo(session, nodes));

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Hud"})"));
        ASSERT_TRUE(session.IsActive());
        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Token"})"));

        EXPECT_FALSE(session.IsActive());
    }

    TEST_F(SceneEditorUndoTest, ANodeRemovedInTheMiddleOfADragBelowItComesBackAsItStoodBeforeTheDrag) {
        SceneNode& cell = Node("Cell");
        cell.AddComponent(New<TransformComponent>());
        cell.AddComponent(New<RectComponent>());
        cell.AddComponent(New<BoxColliderComponent>());
        const String loaded = SceneText();
        SceneNode* const nodes[] = {&cell};
        GizmoEditSession gizmo;
        ASSERT_NO_FATAL_FAILURE(MoveWithGizmo(gizmo, nodes));
        ASSERT_NE(SceneText(), loaded);

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Board"})"));
        EXPECT_FALSE(gizmo.IsActive());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), loaded);
        EXPECT_FALSE(IsDirty());

        BoxColliderComponent& box = Require(Node("Cell").GetComponent<BoxColliderComponent>());
        const Optional<ColliderOutline> outline = OutlineCollider(box);
        ASSERT_TRUE(outline.has_value());
        const ColliderHandle& corner = outline->handles.front();
        ColliderEditSession collider;
        ASSERT_TRUE(collider.Begin(ActiveScene(), box, corner.id, corner.position, 0.0f));
        collider.Update(ActiveScene(), corner.position + Vec2{kDragPixels, kDragPixels}, false);
        ASSERT_NE(SceneText(), loaded);

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Board"})"));
        EXPECT_FALSE(collider.IsActive());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), loaded);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, ARowDragOfARemovedNodeDoesNotMoveTheNodeMadeAtItsAddress) {
        Select(Node("Cell"));
        const ImGuiItemRecord* const cell = FindRow("Cell");
        const ImGuiItemRecord* const hud = FindRow("Hud");
        ASSERT_NE(cell, nullptr);
        ASSERT_NE(hud, nullptr);
        const ImVec2 target{hud->CenterX(), hud->CenterY()};
        const SceneNode* const removed = &Node("Cell");
        PressMouse({cell->CenterX(), cell->CenterY()});
        ImGui::GetIO().AddMousePosEvent(target.x, target.y);
        Settle();

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Board/Cell"})"));
        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_add_node", R"({"name":"Cell","parent":"Board"})"));
        ASSERT_EQ(&Node("Cell"), removed) << "the pool no longer reuses the address, so this case shows nothing";
        Settle();
        ReleaseMouse();

        EXPECT_EQ(Node("Cell").GetParent(), &Node("Board"));
        EXPECT_EQ(StepCount(), 2u) << "the client's two edits and no move";
    }

    TEST_F(SceneEditorUndoTest, TheRowMenuOfARemovedNodeClosesAndIsNotThatOfTheNodeMadeAtItsAddress) {
        Select(Node("Cell"));
        const SceneNode* const removed = &Node("Cell");
        ASSERT_NO_FATAL_FAILURE(RightClick(FindRow("Cell")));
        ASSERT_NE(FindRow("Add Child"), nullptr);

        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Board/Cell"})"));
        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_add_node", R"({"name":"Cell","parent":"Board"})"));
        ASSERT_EQ(&Node("Cell"), removed) << "the pool no longer reuses the address, so this case shows nothing";
        Settle();

        EXPECT_EQ(FindRow("Add Child"), nullptr);
        EXPECT_FALSE(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel));
    }

    TEST_F(SceneEditorUndoTest, AStopBringsBackTheSelectionOfThePlayAndTheStepsBeforeIt) {
        const String authored = SceneText();
        ASSERT_TRUE(History().RenameNode(ActiveScene(), Node("Token"), "Renamed"_intern));
        const String edited = SceneText();
        Select(Node("Board"));
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        Frame();
        ASSERT_NO_FATAL_FAILURE(Click(FindRow("Renamed")));
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        Settle();
        ASSERT_EQ(_editor->GetInspected().selectionCount, 2u);
        const SelectionRecorder selection;

        Play();
        ASSERT_TRUE(History().RenameNode(ActiveScene(), Node("Board"), "Played"_intern));
        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_add_node", R"({"name":"Spawned"})"));
        Select(Node("Spawned"));
        Stop();

        EXPECT_TRUE(selection.toldNoneWhilePlaying);
        EXPECT_EQ(SceneText(), edited);
        EXPECT_EQ(selection.nodes, (Vector<const SceneNode*>{&Node("Board"), &Node("Renamed")})) << "the nodes that were made again, the primary last";
        EXPECT_EQ(_editor->GetInspected().name, StringView("Renamed"));
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), authored);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, NothingOfThePlayedSceneIsHeldAfterAStop) {
        Play();
        IntrusivePtr<SceneNode> board(&Node("Board"));
        const IntrusivePtr<TransformComponent> transform = board->GetComponent<TransformComponent>();
        Select(*board);
        // An open card holds a capture of its component
        ASSERT_NO_FATAL_FAILURE(Click(FindText("TransformComponent##card")));
        const IntrusivePtr<UICanvasComponent> canvas = Node("Hud").GetComponent<UICanvasComponent>();
        const IntrusivePtr<UIElement> element(&Panel());
        const auto elementHolders = element->GetRefCount();
        MovePanel();
        SelectUIElementRequestEvent::Emit(&ActiveScene(), &Node("Hud"), element.Get());
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click(FindText("UICanvasComponent##card")));
        ASSERT_GT(element->GetRefCount(), elementHolders);

        CoreManager::GetPlaySession().Stop();

        // Ahead of the next frame, which would drop much of it anyway
        EXPECT_EQ(board->GetRefCount(), 1);
        // The node holds its components
        board.Reset();
        EXPECT_EQ(transform->GetRefCount(), 1);
        EXPECT_EQ(canvas->GetRefCount(), 1);
        EXPECT_LE(element->GetRefCount(), elementHolders);
        EXPECT_FALSE(_editor->GetInspected().hasSelection) << "nothing was selected at the Play";
        EXPECT_FALSE(IsDirty());
        EXPECT_EQ(UnsavedNodeFiles(), 0u) << "the rect of the Play waits for no file";
    }

    TEST_F(SceneEditorUndoTest, TheViewportLetsGoOfTheCanvasesOfItsOverlaysAtAStop) {
        const IntrusivePtr<RecordingRenderer> renderer = New<RecordingRenderer>();
        renderer->makesRenderTargets = true;
        CoreManager::GetRendererManager().SetRenderer(renderer);
        {
            const IntrusivePtr<ViewportToolbarModel> toolbar = New<ViewportToolbarModel>();
            toolbar->Initialize();
            PreviewSettings preview;
            preview.overlays.elementRects = true;
            EditorPreferencesChangedEvent::Emit(false, 0, preview, ViewportInputMode::Edit, String(), Vector<String>());
            const IntrusivePtr<ViewportWidget> viewport = New<ViewportWidget>();
            XmlDeserializer widgetConfig;
            ASSERT_TRUE(viewport->Initialize(widgetConfig));
            Play();
            const IntrusivePtr<UICanvasComponent> canvas = Node("Hud").GetComponent<UICanvasComponent>();
            const auto holders = canvas->GetRefCount();
            for (int i = 0; i < kSettleFrames; ++i) {
                ImGui::NewFrame();
                viewport->Update();
                ImGui::Render();
            }
            ASSERT_GT(canvas->GetRefCount(), holders) << "the overlays hold the canvases they show";

            CoreManager::GetPlaySession().Stop();

            EXPECT_EQ(canvas->GetRefCount(), 1);
        }
        CoreManager::GetRendererManager().SetRenderer({});
    }

    TEST_F(SceneEditorUndoTest, TheRectsThatWaitForTheirNodeFileWaitAgainAfterAStop) {
        MovePanel();
        const UIRectSpec moved = Panel().style.rect;
        ASSERT_EQ(UnsavedNodeFiles(), 1u);

        Play();
        MovePanel();
        Stop();

        EXPECT_EQ(Panel().style.rect, moved);
        EXPECT_TRUE(IsDirty());
        EXPECT_EQ(UnsavedNodeFiles(), 1u);
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(UnsavedNodeFiles(), 0u);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, TheRectsThatWaitForTheirNodeFileWaitOnWhenAChangedFileMakesTheirNodeAnew) {
        const auto writePanel = [this](StringView more) {
            WriteFile(
                _dir / "nodes" / "UndoPanel.xml",
                Format(
                    R"(<node name="Hud" contentVersion="{}"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component>{}</components></node>)",
                    kContentVersion, more));
        };
        writePanel("");
        NodeFileImages images(_fileSystem);
        pugi::xml_document read;
        String error;
        ASSERT_TRUE(images.Load("nodes/UndoPanel", read, error)) << error.c_str();
        NodeFileSync sync(images);
        CoreManager::GetPlaySession().BeginEditing();
        MovePanel();
        const UIRectSpec moved = Panel().style.rect;
        ASSERT_EQ(UnsavedNodeFiles(), 1u);

        writePanel(R"(<component type="ClickableComponent"/>)");
        ASSERT_EQ(sync.Apply(), 1u);
        Settle();

        ASSERT_TRUE(Node("Hud").GetComponent<ClickableComponent>());
        EXPECT_EQ(Panel().style.rect, moved);
        EXPECT_TRUE(IsDirty());
        EXPECT_EQ(UnsavedNodeFiles(), 1u);
    }

    TEST_F(SceneEditorUndoTest, ANodeMadeAnewDuringAPlayStaysSelectedAndTheStopSelectsWhatThePlayHad) {
        const auto writePanel = [this](StringView more) {
            WriteFile(
                _dir / "nodes" / "UndoPanel.xml",
                Format(
                    R"(<node name="Hud" contentVersion="{}"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component>{}</components></node>)",
                    kContentVersion, more));
        };
        writePanel("");
        NodeFileImages images(_fileSystem);
        pugi::xml_document read;
        String error;
        ASSERT_TRUE(images.Load("nodes/UndoPanel", read, error)) << error.c_str();
        NodeFileSync sync(images);
        Select(Node("Token"));
        const SelectionRecorder selection;
        Play();
        Select(Node("Hud"));
        writePanel(R"(<component type="ClickableComponent"/>)");

        ASSERT_EQ(sync.Apply(), 1u);
        Settle();
        EXPECT_EQ(selection.nodes, (Vector<const SceneNode*>{&Node("Hud")}));
        EXPECT_EQ(_editor->GetInspected().name, StringView("Hud"));

        Stop();
        EXPECT_EQ(selection.nodes, (Vector<const SceneNode*>{&Node("Token")}));
        EXPECT_EQ(_editor->GetInspected().name, StringView("Token"));
    }

    TEST_F(SceneEditorUndoTest, SaveIsRefusedAndDisabledWhileTheGamePlays) {
        MovePanel();
        const String loaded = ReadFile(_sceneFile);
        const CommandRecorder commands;
        const WarningRecorder warnings;
        Play();

        ASSERT_NO_FATAL_FAILURE(Click(FindText("Save")));
        EXPECT_TRUE(commands.commands.empty()) << "a disabled button gives no click";
        Run(EditorCommandIds::kSceneSave);

        EXPECT_EQ(warnings.count, 1u);
        EXPECT_EQ(ReadFile(_sceneFile), loaded);
        EXPECT_EQ(UnsavedNodeFiles(), 1u) << "the node files were not written either";

        Stop();
        ASSERT_NO_FATAL_FAILURE(Click(FindText("Save")));
        EXPECT_EQ(warnings.count, 1u);
        EXPECT_NE(ReadFile(_sceneFile), loaded);
        EXPECT_FALSE(IsDirty());
    }

    TEST_F(SceneEditorUndoTest, ADragOfAColliderHandleIsOneStepThatRestoresItsSizesAndAnUnchangedOneIsNone) {
        SceneNode& token = Node("Token");
        const IntrusivePtr<BoxColliderComponent> box = New<BoxColliderComponent>();
        token.AddComponent(box);
        const uint64_t id = token.GetRuntimeId();
        const StringView boxType = BoxColliderComponent::GetStaticTypeName();
        TouchHighlights& highlights = TouchHighlights::GetInstance();
        highlights.Connect(_service.Touches());
        const IntrusivePtr<ControlClient> agent = _service.OpenLocalClient("agent");
        _service.ReportTouch(agent.Get(), id, boxType, "size");
        _service.ReportTouch(agent.Get(), id, boxType, "density");
        highlights.Update(0.0f);
        const Optional<ColliderOutline> outline = OutlineCollider(*box);
        ASSERT_TRUE(outline.has_value());
        const ColliderHandleId corner{1, 1};
        const Vec2 press = eastl::find_if(outline->handles.begin(), outline->handles.end(), [corner](const ColliderHandle& handle) { return handle.id == corner; })->position;
        ColliderEditSession session;

        ASSERT_TRUE(session.Begin(ActiveScene(), *box, corner, press, 0.0f));
        session.Finish(ActiveScene());
        EXPECT_EQ(StepCount(), 0u);
        EXPECT_FALSE(IsDirty());

        ASSERT_TRUE(session.Begin(ActiveScene(), *box, corner, press, 0.0f));
        session.Update(ActiveScene(), press + Vec2{kDragPixels, kDragPixels}, false);
        session.Update(ActiveScene(), press + Vec2{2.0f * kDragPixels, kDragPixels}, false);
        session.Finish(ActiveScene());
        const Vec3 resized = box->GetSize();
        EXPECT_GT(resized.x, 0.0f);
        EXPECT_EQ(StepCount(), 1u);
        EXPECT_TRUE(IsDirty());
        EXPECT_EQ(highlights.FindMark(id, boxType, "size"), nullptr);
        EXPECT_NE(highlights.FindMark(id, boxType, "density"), nullptr);

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(box->GetSize(), Vec3{});
        EXPECT_FALSE(IsDirty());
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(box->GetSize(), resized);
    }

    TEST_F(SceneEditorUndoTest, ADragOfARopeHandleIsOneStepThatRestoresTheOffsetOfItsPin) {
        SceneNode& token = Node("Token");
        // The camera sits on the node, so the pin ten units ahead of it is in the middle of the output
        token.AddComponent(New<Camera3DComponent>());
        const IntrusivePtr<RopeComponent> rope = New<RopeComponent>();
        token.AddComponent(rope);
        RopePin pin;
        pin.node = "Token";
        pin.offset = {0.0f, 0.0f, -10.0f};
        rope->SetEnd(pin);
        CoreManager::GetRendererManager().SetRenderer(New<RecordingRenderer>());
        ActiveScene().Draw();
        CoreManager::GetRendererManager().SetRenderer({});
        String pathBuffer;
        const auto handles = FindRopeHandles(*rope, pathBuffer);
        ASSERT_EQ(handles.size(), 1u);
        const Vec2 press = handles.front().position;
        const uint64_t id = token.GetRuntimeId();
        const StringView ropeType = RopeComponent::GetStaticTypeName();
        TouchHighlights& highlights = TouchHighlights::GetInstance();
        highlights.Connect(_service.Touches());
        const IntrusivePtr<ControlClient> agent = _service.OpenLocalClient("agent");
        _service.ReportTouch(agent.Get(), id, ropeType, "end");
        _service.ReportTouch(agent.Get(), id, ropeType, "radius");
        highlights.Update(0.0f);
        RopeEditSession session;

        ASSERT_TRUE(session.Begin(ActiveScene(), *rope, RopeEnd::End, press));
        session.Update(ActiveScene(), press + Vec2{kDragPixels, 0.0f});
        session.Finish(ActiveScene());

        const Vec3 moved = rope->GetEnd().offset;
        EXPECT_GT(moved.x, 0.0f);
        EXPECT_EQ(StepCount(), 1u);
        EXPECT_TRUE(IsDirty());
        EXPECT_EQ(highlights.FindMark(id, ropeType, "end"), nullptr);
        EXPECT_NE(highlights.FindMark(id, ropeType, "radius"), nullptr);

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(Vec3{rope->GetEnd().offset}, (Vec3{0.0f, 0.0f, -10.0f}));
        EXPECT_FALSE(IsDirty());
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(Vec3{rope->GetEnd().offset}, moved);
    }

    TEST_F(SceneEditorUndoTest, TheSelectionIsReadAsCopiesCheckedAgainstTheSceneAtTheCall) {
        Select(Node("Cell"));

        SceneSelectionRead read = _editor->ReadSelection();

        EXPECT_EQ(read.scene, "Main");
        EXPECT_EQ(read.count, 1u);
        ASSERT_EQ(read.nodes.size(), 1u);
        EXPECT_EQ(read.nodes[0].path, "Board/Cell");
        EXPECT_EQ(read.nodes[0].id, Node("Cell").GetRuntimeId());
        EXPECT_EQ(read.nodes[0].components, Vector<String>{"ClickableComponent"});
        EXPECT_FALSE(read.hasUIElement);

        // The tree changed with no frame of the editor in between: the node is gone from the answer
        ASSERT_NO_FATAL_FAILURE(ClientCall("scene_remove_node", R"({"node":"Board/Cell"})"));
        read = _editor->ReadSelection();
        EXPECT_EQ(read.count, 0u);
        EXPECT_TRUE(read.nodes.empty());
        EXPECT_EQ(read.scene, "Main");
    }

    TEST_F(SceneEditorUndoTest, ASelectedCanvasElementIsReadWithTheNodeOfItsCanvas) {
        UICanvasComponent& canvas = Require(Node("Hud").GetComponent<UICanvasComponent>());
        UIElement& panel = Require(canvas.GetRoot().FindByName("Panel"_intern));
        SelectUIElementRequestEvent::Emit(&ActiveScene(), &Node("Hud"), &panel);
        Settle();

        const SceneSelectionRead read = _editor->ReadSelection();

        EXPECT_TRUE(read.hasUIElement);
        EXPECT_EQ(read.uiNode, "Hud");
        EXPECT_EQ(read.uiName, "Panel");
    }

    TEST_F(SceneEditorUndoTest, EditorSelectionIsAMethodOfTheWidgetsControlServiceAndAnswersWhatTheWidgetReads) {
        Select(Node("Board"));

        ControlReply reply;
        _service.Post(MakeRequestText(1, "editor_selection"), [&reply](const String& text) { reply = ControlReply(StringView(text)); });
        _service.Drain();

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(reply.Result(), "primary"), "Board");
        EXPECT_EQ(IntOf(reply.Result(), "count"), 1);
        _editor.Reset();
        _service.Post(MakeRequestText(2, "editor_selection"), [&reply](const String& text) { reply = ControlReply(StringView(text)); });
        _service.Drain();
        EXPECT_EQ(reply.ErrorCode(), "unknown_method");
    }

    TEST_F(SceneEditorUndoTest, InRemoteModeTheLocalSelectionIsNotRead) {
        Select(Node("Board"));
        FakeControlEndpoint endpoint(R"(<node name="Board"/>)");
        RemoteSession session(endpoint.Factory());
        const RemoteSessionHandle handle = RemoteSessionRegistry::GetInstance().Register(session);
        ASSERT_TRUE(session.Attach(kAddress).has_value());

        const SceneSelectionRead read = _editor->ReadSelection();

        EXPECT_EQ(read.count, 0u);
        EXPECT_TRUE(read.nodes.empty());
        session.Detach();
    }

    TEST_F(SceneEditorUndoTest, ASwitchOfTheActiveSceneDropsTheSelectionAndTheStepsOfTheSceneLeftEvenWithTheWindowClosed) {
        Select(Node("Board"));
        ASSERT_TRUE(History().RenameNode(ActiveScene(), Node("Board"), "Renamed"_intern));
        History().MarkSaved();                    // what the Scenes panel's question leaves behind: a switch never carries unsaved edits over
        Run(EditorCommandIds::kViewSceneEditor);  // closes the window: the switch must not wait for it to draw
        const SelectionRecorder told;
        ASSERT_TRUE(_manager->AddScene(MakeNewScene("Second"_intern, &ActiveScene())));

        _manager->SetActiveScene("Second"_intern);
        Settle();

        EXPECT_GE(told.told, 1u) << "the panels that follow the selection must let go of the old scene's nodes";
        EXPECT_TRUE(told.nodes.empty());
        EXPECT_FALSE(_editor->GetInspected().hasSelection);
        EXPECT_FALSE(IsDirty());
        EXPECT_EQ(StepCount(), 0u);
    }

    TEST_F(SceneEditorUndoTest, ASwitchOfTheActiveSceneInTheMiddleOfAGizmoDragLeavesTheSceneLeftAsItWas) {
        Scene& left = ActiveScene();
        const String before = SceneText();
        SceneNode* const nodes[] = {&Node("Board")};
        GizmoEditSession session;
        MoveWithGizmo(session, nodes);
        ASSERT_NE(SceneText(), before);
        ASSERT_TRUE(_manager->AddScene(MakeNewScene("Second"_intern, &left)));
        _manager->SetActiveScene("Second"_intern);
        Settle();
        EXPECT_FALSE(session.CanContinue(&ActiveScene()));

        session.Abort(&ActiveScene());

        EXPECT_EQ(AuthoredNodesText(left.GetRootNode()), before);
        EXPECT_EQ(StepCount(), 0u);
    }

    TEST_F(SceneEditorUndoTest, AddNodeFilePlacesTheFileAtTheTopWhereItPutsItAsOneStepAndSelectsIt) {
        RunWith(EditorCommandIds::kSceneEditorAddNodeFile, "nodes/Extra");

        SceneNode& extra = Node("Extra");
        EXPECT_EQ(extra.GetParent(), &ActiveScene().GetRootNode());
        EXPECT_EQ(extra.GetSourceRef(), "nodes/Extra"_intern);
        EXPECT_EQ(Require(extra.GetComponent<TransformComponent>()).GetPosition2D(), (Vec2{5.0f, 7.0f})) << "centred on nothing: the file's own place";
        EXPECT_EQ(_editor->GetInspected().name, StringView("Extra"));
        EXPECT_EQ(StepCount(), 1u);
        EXPECT_TRUE(IsDirty());

        Run(EditorCommandIds::kEditUndo);
        EXPECT_FALSE(Exists("Extra"));
    }

    TEST_F(SceneEditorUndoTest, AddNodeFileRefusesWhatCannotBePlacedWithOneToastAndNoChange) {
        const WarningRecorder warnings;
        const String before = SceneText();

        RunWith(EditorCommandIds::kSceneEditorAddNodeFile, "nodes/NoSuchFile");
        RunWith(EditorCommandIds::kSceneEditorAddNodeFile, "../outside");
        RunWith(EditorCommandIds::kSceneEditorAddNodeFile, "");
        EXPECT_EQ(warnings.count, 3u);

        Play();
        RunWith(EditorCommandIds::kSceneEditorAddNodeFile, "nodes/Extra");
        EXPECT_EQ(warnings.count, 4u) << "a node file is not placed while the game plays";
        Stop();

        EXPECT_EQ(SceneText(), before);
        EXPECT_EQ(StepCount(), 0u);
    }

    TEST_F(SceneEditorUndoTest, NewNodeFileWithARefMakesTheSelectedNodeAnInstanceOfItsFileAsOneStep) {
        Select(Node("Board"));
        const String before = SceneText();

        RunWith(EditorCommandIds::kSceneEditorNewNodeFile, "nodes/BoardFile");

        EXPECT_TRUE(NodeFileExists("BoardFile"));
        SceneNode& board = Node("Board");
        EXPECT_EQ(board.GetSourceRef(), "nodes/BoardFile"_intern);
        EXPECT_NE(FindNodeBelow(board, "Cell"), nullptr);
        EXPECT_EQ(_editor->GetInspected().name, StringView("Board")) << "the instance is the selection";
        EXPECT_EQ(_editor->GetInspected().sourceRef, "nodes/BoardFile"_intern);
        EXPECT_EQ(StepCount(), 1u);

        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), before);
        EXPECT_TRUE(NodeFileExists("BoardFile")) << "the file stays";
        Run(EditorCommandIds::kEditRedo);
        EXPECT_EQ(Node("Board").GetSourceRef(), "nodes/BoardFile"_intern);
    }

    TEST_F(SceneEditorUndoTest, NewNodeFileWithNoRefAsksForTheDialogAndChangesNothing) {
        const NodeFileRequestRecorder requests;
        Select(Node("Board"));

        Run(EditorCommandIds::kSceneEditorNewNodeFile);

        EXPECT_EQ(requests.count, 1u);
        EXPECT_EQ(requests.node, &Node("Board"));
        EXPECT_EQ(StepCount(), 0u);
    }

    TEST_F(SceneEditorUndoTest, NewNodeFileRefusesWhatCannotBecomeAFileWithOneToastAndLeavesTheSceneAndTheHistoryAsTheyWere) {
        const WarningRecorder warnings;
        const NodeFileRequestRecorder requests;
        const String before = SceneText();

        RunWith(EditorCommandIds::kSceneEditorNewNodeFile, "nodes/NoSelection");
        EXPECT_EQ(warnings.count, 1u) << "nothing is selected";

        Select(Node("Hud"));
        RunWith(EditorCommandIds::kSceneEditorNewNodeFile, "nodes/OfAnInstance");
        EXPECT_EQ(warnings.count, 2u) << "an instance has its file";
        Run(EditorCommandIds::kSceneEditorNewNodeFile);
        EXPECT_EQ(warnings.count, 3u) << "the dialog is not opened for it either";

        Select(Node("Board"));
        RunWith(EditorCommandIds::kSceneEditorNewNodeFile, "nodes/UndoPanel");
        RunWith(EditorCommandIds::kSceneEditorNewNodeFile, "not a ref");
        EXPECT_EQ(warnings.count, 5u) << "a name that is taken, a name that is none";

        Node("Board").SetEditorFlags(EditorFlags::Locked);
        RunWith(EditorCommandIds::kSceneEditorNewNodeFile, "nodes/OfALockedNode");
        EXPECT_EQ(warnings.count, 6u);
        Node("Board").SetEditorFlags(EditorFlags::None);

        Play();
        RunWith(EditorCommandIds::kSceneEditorNewNodeFile, "nodes/WhilePlaying");
        EXPECT_EQ(warnings.count, 7u);
        Stop();

        EXPECT_EQ(SceneText(), before);
        EXPECT_EQ(StepCount(), 0u);
        EXPECT_EQ(requests.count, 0u);
        for (const StringView name : {"NoSelection", "OfAnInstance", "OfALockedNode", "WhilePlaying"}) {
            EXPECT_FALSE(NodeFileExists(name)) << String(name).c_str();
        }
    }

    TEST_F(SceneEditorUndoTest, AComponentTheEditorTakesAwayInTheMiddleOfItsDragComesBackAsItStoodBeforeTheDrag) {
        SizePanel();
        const UIRectSpec rect = Panel().style.rect;
        SceneNode& cell = Node("Cell");
        cell.AddComponent(New<TransformComponent>());
        cell.AddComponent(New<RectComponent>());
        cell.AddComponent(New<BoxColliderComponent>());

        UIElementEditSession element;
        ASSERT_NO_FATAL_FAILURE(MoveElement(element));
        ASSERT_TRUE(History().RemoveComponent(ActiveScene(), Node("Hud"), UICanvasComponent::GetStaticTypeName()));
        EXPECT_FALSE(element.IsActive());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(Panel().style.rect, rect);

        const String loaded = SceneText();
        SceneNode* const nodes[] = {&Node("Cell")};
        GizmoEditSession gizmo;
        ASSERT_NO_FATAL_FAILURE(MoveWithGizmo(gizmo, nodes));
        ASSERT_TRUE(History().RemoveComponent(ActiveScene(), Node("Cell"), TransformComponent::GetStaticTypeName()));
        EXPECT_FALSE(gizmo.IsActive());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), loaded);

        // Of a class that a node holds one of, adding is a removal too
        ASSERT_NO_FATAL_FAILURE(MoveWithGizmo(gizmo, nodes));
        ASSERT_TRUE(History().AddComponent(ActiveScene(), Node("Cell"), New<TransformComponent>()));
        EXPECT_FALSE(gizmo.IsActive());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), loaded);

        BoxColliderComponent& box = Require(Node("Cell").GetComponent<BoxColliderComponent>());
        const Optional<ColliderOutline> outline = OutlineCollider(box);
        ASSERT_TRUE(outline.has_value());
        const ColliderHandle& corner = outline->handles.front();
        ColliderEditSession collider;
        ASSERT_TRUE(collider.Begin(ActiveScene(), box, corner.id, corner.position, 0.0f));
        collider.Update(ActiveScene(), corner.position + Vec2{kDragPixels, kDragPixels}, false);
        ASSERT_NE(SceneText(), loaded);
        ASSERT_TRUE(History().RemoveComponent(ActiveScene(), Node("Cell"), BoxColliderComponent::GetStaticTypeName()));
        EXPECT_FALSE(collider.IsActive());
        Run(EditorCommandIds::kEditUndo);
        EXPECT_EQ(SceneText(), loaded);
    }

}  // namespace BECore::Tests
