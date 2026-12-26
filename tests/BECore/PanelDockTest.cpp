#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/WorkspaceEntries.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/EditorLayout/PanelShell/PanelDock.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        using namespace EditorPanelIds;

        constexpr auto kLab = "Lab"_intern;
        constexpr auto kExperiment = "Experiment"_intern;
        constexpr auto kHistory = "History"_intern;
        constexpr auto kPreferences = "Preferences"_intern;

        constexpr ImVec2 kDisplaySize{1600.0f, 900.0f};
        constexpr ImVec2 kFloatingSize{480.0f, 360.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        // A width a person could drag the left column to, and what rounding and the splitter may take from it
        constexpr float kDraggedWidth = 420.0f;
        constexpr float kWidthSlack = 6.0f;
        // What the Lab workspace says, far enough from the defaults to tell
        constexpr float kLabLeftShare = 0.18f;
        constexpr float kLabBottomShare = 0.45f;
        constexpr ImVec2 kExperimentSize{520.0f, 380.0f};

        /// A panel as the editor has it: listed in the catalogue, its window submitted while it is open
        class DockedPanel : public IEditorPanel {
        public:
            DockedPanel(PoolString panelId, const String& windowName, PanelPlace place, bool isOpen, ImVec2 askedSize)
                : id(panelId), window(windowName), place(place), open(isOpen), handle(EditorPanelRegistry::GetInstance().Register(panelId, *this)),
                  listed(PanelCatalog::GetInstance().Register({panelId, windowName, windowName, {}, {}, place, 0, this, {}, {}, askedSize.x, askedSize.y})) {}

            [[nodiscard]] bool IsOpen() const override {
                return open;
            }
            void SetOpen(bool value) override {
                open = value;
            }

            void Draw() {
                if (!open) {
                    return;
                }
                if (place == PanelPlace::Window) {
                    SetNextPanelWindowPos(window.c_str(), kFloatingSize);
                    ImGui::SetNextWindowSize(kFloatingSize, ImGuiCond_FirstUseEver);
                }
                ImGui::Begin(window.c_str(), &open);
                ImGui::End();
            }

            PoolString id;
            String window;
            PanelPlace place;
            bool open = false;
            EditorPanelHandle handle;
            PanelCatalogHandle listed;
        };

        /// The viewport is the middle of the editor and no panel of the catalogue
        class ViewportPanel : public IEditorPanel {
        public:
            ViewportPanel() : handle(EditorPanelRegistry::GetInstance().Register(kViewport, *this)) {}

            [[nodiscard]] bool IsOpen() const override {
                return open;
            }
            void SetOpen(bool value) override {
                open = value;
            }

            bool open = true;
            EditorPanelHandle handle;
        };

        /// A chat window as the terminal makes it: registered under `###chat<n>`, drawn as `Claude <n>###chat<n>` for as long as it lives
        struct FakeChat {
            explicit FakeChat(int number) : name(Format("Claude {}###chat{}", number, number)), handle(EditorChatWindows::GetInstance().Register(Format("###chat{}", number))) {}

            String name;
            EditorChatWindowHandle handle;
        };

        /// A change pending in AgentChanges for as long as it lives: a file a client made, which no history holds
        struct PendingChange {
            PendingChange() {
                EngineEnvironment::EnsureCoreServices();
                AgentChanges::GetInstance().Connect({&history, {}, nullptr, &service.FileTouches()});
                service.RegisterHandler("make", [this](ControlCall& call) {
                    service.ReportFileTouch("assets/made.png", ControlFileChange::PastUndo);
                    call.ReplyEmpty();
                });
                service.Post(MakeRequestText(1, "make", "{}"), [](const String&) {}, service.OpenLocalClient("tool"));
                service.Drain();
                AgentChanges::GetInstance().Update();
            }

            ~PendingChange() {
                AgentChanges::GetInstance().Reset();
            }

            void Keep() {
                EXPECT_TRUE(AgentChanges::GetInstance().KeepFile(AgentChanges::GetInstance().GetFiles()[0].id));
                AgentChanges::GetInstance().Update();
            }

            SceneEditHistory history;
            ControlService service;
        };

        struct ToastRecorder : public SubscriptionHolder {
            ToastRecorder() {
                Subscribe<EditorToastEvent, &ToastRecorder::OnToast>(this);
            }

            void OnToast(const EditorToastEvent& event) {
                texts.push_back(event.text);
            }

            Vector<String> texts;
        };

    }  // namespace

    /// The dock over a real ImGui docking context with no backend and no ini, driven as EditorLayoutWidget drives it: what a restart restores comes from panels.json
    class PanelDockTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _directory = TestTempDirectory("PanelDock");
            MakeEmptyDirectory(_directory);
            StartRun();
        }

        void TearDown() override {
            EndRun();
            RemoveDirectory(_directory);
        }

        /// A new editor: a context, new panels as their assets open them, a dock that reads the folder
        void StartRun() {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _viewport.emplace();
            AddPanel(kSceneEditor, "Scene Editor", PanelPlace::Left, true);
            AddPanel(kTodo, "Todo###Todo", PanelPlace::Left, false);
            AddPanel(kAssetBrowser, "Files###AssetBrowser", PanelPlace::Bottom, true);
            AddPanel(kConsole, "Console###Console", PanelPlace::Bottom, false);
            AddPanel(kHistory, "History###History", PanelPlace::Window, false);
            AddPanel(kPreferences, "Preferences###Preferences", PanelPlace::Window, false);
            _dock.emplace(_directory, _catalog, _firstStart);
        }

        /// The editor's end: the panels die first, then the dock stores, then the context
        void EndRun() {
            _chats.clear();
            _panels.clear();
            _viewport.reset();
            if (_dock) {
                _dock->Shutdown();
                _dock.reset();
            }
            ImGui::DestroyContext();
        }

        void Restart() {
            EndRun();
            StartRun();
            Settle();
        }

        void AddPanel(PoolString id, const char* window, PanelPlace place, bool open, ImVec2 askedSize = {}) {
            _panels.push_back(MakeUnique<DockedPanel>(id, String(window), place, open, askedSize));
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            _dock->ApplyPending();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kDisplaySize);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::Begin("##Host", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus);
            _dockspace = ImGui::GetID("PanelDock");
            if (!_paged) {
                _dock->Draw(_dockspace, kDisplaySize);
            }
            ImGui::End();
            ImGui::PopStyleVar();
            if (_viewport->open) {
                ImGui::Begin("Viewport");
                ImGui::End();
            }
            for (const UniquePtr<DockedPanel>& panel : _panels) {
                // The pages of a paged layout take their windows out of the dock
                if (_paged && panel->open) {
                    ImGui::SetNextWindowDockID(0, ImGuiCond_Always);
                }
                panel->Draw();
            }
            for (const UniquePtr<FakeChat>& chat : _chats) {
                // As the terminal's widget does in a hidden column
                if (_dock->GetModel().IsChatShown()) {
                    ImGui::Begin(chat->name.c_str());
                    ImGui::End();
                }
            }
            ImGui::EndFrame();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        [[nodiscard]] DockedPanel& Panel(PoolString id) {
            return *static_cast<DockedPanel*>(EditorPanelRegistry::GetInstance().Find(id));
        }

        void Open(PoolString id) {
            Panel(id).open = true;
            Settle();
        }

        /// The dock node the window @p name is in, null when it floats or was never made
        [[nodiscard]] ImGuiDockNode* NodeNamed(const char* name) const {
            const ImGuiWindow* const window = ImGui::FindWindowByName(name);
            ImGuiDockNode* const node = window != nullptr ? window->DockNode : nullptr;
            return node != nullptr && ImGui::DockNodeGetRootNode(node)->ID == _dockspace ? node : nullptr;
        }

        [[nodiscard]] ImGuiDockNode* NodeOf(PoolString id) {
            return NodeNamed(Panel(id).window.c_str());
        }

        [[nodiscard]] bool IsOnTheLeft(PoolString id) {
            return NodeOf(id) != nullptr && NodeOf(id)->ID == _dock->GetNodeId(PanelPlace::Left);
        }

        [[nodiscard]] bool IsUnderTheViewport(PoolString id) {
            return NodeOf(id) != nullptr && NodeOf(id)->ID == _dock->GetNodeId(PanelPlace::Bottom);
        }

        [[nodiscard]] bool IsInTheChatColumn(int number) const {
            const ImGuiDockNode* const node = NodeNamed(Format("Claude {}###chat{}", number, number).c_str());
            return node != nullptr && node->ID == _dock->GetChatNodeId();
        }

        /// The user's drag of the window of @p id into the node @p node, or out of every node for 0
        void Move(PoolString id, ImGuiID node) {
            ImGui::DockBuilderDockWindow(Panel(id).window.c_str(), node);
            Settle();
        }

        /// The user's drag of the splitter beside the left column
        void DragLeftWidth(float width) {
            ImGuiDockNode* const left = ImGui::DockBuilderGetNode(_dock->GetNodeId(PanelPlace::Left));
            ASSERT_NE(left, nullptr);
            left->SizeRef.x = width;
            Settle();
        }

        /// Whether the placeholder of the chat column was drawn in the last frame, and in that column
        [[nodiscard]] bool HasPlaceholder() const {
            const ImGuiWindow* const window = ImGui::FindWindowByName("Agent###AgentColumn");
            return window != nullptr && window->Active && window->DockId == _dock->GetChatNodeId();
        }

        [[nodiscard]] float MiddleWidth() const {
            const ImGuiDockNode* const node = NodeNamed("Viewport");
            return node != nullptr ? node->Size.x : 0.0f;
        }

        [[nodiscard]] float LeftWidth(PoolString id) {
            const ImGuiDockNode* const node = NodeOf(id);
            return node != nullptr ? node->Size.x : 0.0f;
        }

        void SetPaged(bool paged) {
            _dock->SetPaged(paged);
            _paged = paged;
            Settle();
        }

        /// A new folder whose first start is the workspace Lab of an app: two panels in turn on the left, two tabs under the viewport with the one that ImGui would cover in
        /// front, three windows of their own, no chat
        void StartInLab() {
            EndRun();
            RemoveDirectory(_directory);
            MakeEmptyDirectory(_directory);
            EditorWorkspaceEntry lab = MakeWorkspaceEntry("Lab", {{"Viewport", "Center"},
                                                                  {"SceneEditor", "Left"},
                                                                  {"Todo", "Left", false},
                                                                  {"Console", "CenterBottom", {}, true},
                                                                  {"AssetBrowser", "CenterBottom"},
                                                                  {"History", "Window"},
                                                                  {"Preferences", "Window", false},
                                                                  {"Experiment", "Window"}});
            lab.chat = false;
            lab.leftWidth = kLabLeftShare;
            lab.centerBottomHeight = kLabBottomShare;
            _catalog = WorkspaceCatalog();
            _catalog.Add(lab);
            _firstStart = WorkspaceId(kLab);
            StartRun();
        }

        /// A panel the catalogue lists after the dock's first frame, as a document's is
        void AddExperiment() {
            AddPanel(kExperiment, "The Experiment###Experiment", PanelPlace::Bottom, false, kExperimentSize);
            Settle();
        }

        [[nodiscard]] const ImGuiWindow* WindowOf(PoolString id) {
            return ImGui::FindWindowByName(Panel(id).window.c_str());
        }

        [[nodiscard]] bool IsAWindowInTheWorkArea(PoolString id) {
            const ImGuiWindow* const window = WindowOf(id);
            return window != nullptr && window->DockNode == nullptr && window->Pos.x >= 0.0f && window->Pos.y >= 0.0f && window->Pos.x + window->Size.x <= kDisplaySize.x &&
                   window->Pos.y + window->Size.y <= kDisplaySize.y;
        }

        void ExpectTheLabScreen() {
            ASSERT_TRUE(IsOnTheLeft(kSceneEditor));
            EXPECT_FALSE(Panel(kTodo).open);
            ASSERT_TRUE(IsUnderTheViewport(kConsole));
            EXPECT_TRUE(IsUnderTheViewport(kAssetBrowser));
            EXPECT_EQ(NodeOf(kConsole)->VisibleWindow, WindowOf(kConsole)) << "the workspace asks for this tab";
            EXPECT_TRUE(_viewport->open);
            EXPECT_FALSE(_dock->GetModel().IsChatShown());
            EXPECT_NEAR(LeftWidth(kSceneEditor), kLabLeftShare * kDisplaySize.x, kWidthSlack);
            EXPECT_NEAR(NodeOf(kConsole)->Size.y, kLabBottomShare * kDisplaySize.y, kWidthSlack);
            EXPECT_TRUE(Panel(kHistory).open);
            EXPECT_TRUE(IsAWindowInTheWorkArea(kHistory));
            EXPECT_TRUE(Panel(kExperiment).open);
            ASSERT_TRUE(IsAWindowInTheWorkArea(kExperiment));
            EXPECT_EQ(WindowOf(kExperiment)->Size.x, kExperimentSize.x);
            EXPECT_EQ(WindowOf(kExperiment)->Size.y, kExperimentSize.y);
            EXPECT_FALSE(Panel(kPreferences).open);
        }

        bool _paged = false;
        Path _directory;
        WorkspaceCatalog _catalog;
        WorkspaceId _firstStart = EditorWorkspace::Scene;
        Optional<ViewportPanel> _viewport;
        Vector<UniquePtr<DockedPanel>> _panels;
        Vector<UniquePtr<FakeChat>> _chats;
        Optional<PanelDock> _dock;
        ImGuiID _dockspace = 0;
    };

    TEST_F(PanelDockTest, AFirstStartShowsTheViewportAloneBesideTheChatColumn) {
        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();

        for (const UniquePtr<DockedPanel>& panel : _panels) {
            EXPECT_FALSE(panel->open) << panel->id.ToStringView().data();
        }
        const ImGuiDockNode* const middle = NodeNamed("Viewport");
        ASSERT_NE(middle, nullptr);
        EXPECT_TRUE(middle->IsCentralNode());
        ASSERT_TRUE(IsInTheChatColumn(1));
        const ImGuiDockNode* const chat = NodeNamed("Claude 1###chat1");
        const ImGuiDockNode* const dockspace = ImGui::DockBuilderGetNode(_dockspace);
        EXPECT_GE(chat->Pos.x, middle->Pos.x + middle->Size.x);
        EXPECT_EQ(chat->Size.y, dockspace->Size.y) << "the column takes the whole height";
        EXPECT_EQ(middle->Pos.x, dockspace->Pos.x) << "no empty column takes room";
    }

    TEST_F(PanelDockTest, APanelOpensAtItsPlaceAndTheOneUnderTheViewportLiesUnderTheMiddleOnly) {
        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();

        Open(kSceneEditor);
        Open(kConsole);

        ASSERT_TRUE(IsOnTheLeft(kSceneEditor));
        ASSERT_TRUE(IsUnderTheViewport(kConsole));
        const ImGuiDockNode* const left = NodeOf(kSceneEditor);
        const ImGuiDockNode* const bottom = NodeOf(kConsole);
        const ImGuiDockNode* const middle = NodeNamed("Viewport");
        ASSERT_NE(middle, nullptr);
        EXPECT_GE(middle->Pos.x, left->Pos.x + left->Size.x);
        EXPECT_GE(bottom->Pos.y, middle->Pos.y + middle->Size.y);
        EXPECT_EQ(bottom->Pos.x, middle->Pos.x);
        EXPECT_EQ(bottom->Size.x, middle->Size.x);
    }

    TEST_F(PanelDockTest, OnlyOnePanelStandsOnTheLeft) {
        Settle();
        Open(kSceneEditor);

        Open(kTodo);

        EXPECT_FALSE(Panel(kSceneEditor).open);
        EXPECT_TRUE(IsOnTheLeft(kTodo));
    }

    TEST_F(PanelDockTest, PlacesOpenFlagsAndTheLeftWidthComeBackAfterARestart) {
        Settle();
        Open(kSceneEditor);
        Open(kConsole);
        ASSERT_NO_FATAL_FAILURE(DragLeftWidth(kDraggedWidth));
        // The last window of the left column moves under the viewport, which takes the column away
        Move(kSceneEditor, _dock->GetNodeId(PanelPlace::Bottom));
        ASSERT_TRUE(IsUnderTheViewport(kSceneEditor));
        Open(kTodo);
        ASSERT_TRUE(IsOnTheLeft(kTodo));
        EXPECT_NEAR(LeftWidth(kTodo), kDraggedWidth, kWidthSlack);

        Restart();

        EXPECT_TRUE(IsUnderTheViewport(kSceneEditor));
        EXPECT_TRUE(IsUnderTheViewport(kConsole));
        ASSERT_TRUE(IsOnTheLeft(kTodo));
        EXPECT_NEAR(LeftWidth(kTodo), kDraggedWidth, kWidthSlack);
        EXPECT_FALSE(Panel(kAssetBrowser).open) << "its asset opens it, the stored flag does not";
    }

    TEST_F(PanelDockTest, AWindowPulledOutStaysAWindowAndTheSkeletonIsMadeAgainForTheOthers) {
        Settle();
        Open(kSceneEditor);
        ASSERT_NO_FATAL_FAILURE(DragLeftWidth(kDraggedWidth));

        Move(kSceneEditor, 0);

        EXPECT_EQ(NodeOf(kSceneEditor), nullptr);
        EXPECT_TRUE(Panel(kSceneEditor).open);
        Open(kTodo);
        ASSERT_TRUE(IsOnTheLeft(kTodo));
        EXPECT_NEAR(LeftWidth(kTodo), kDraggedWidth, kWidthSlack);
        EXPECT_TRUE(Panel(kSceneEditor).open) << "it is a window of its own, so the column is free";

        Restart();
        EXPECT_TRUE(Panel(kSceneEditor).open);
        EXPECT_EQ(NodeOf(kSceneEditor), nullptr);
    }

    TEST_F(PanelDockTest, APresetPutsItsPanelsAtItsPlacesAndAResetGivesTheStartLayoutBack) {
        Settle();
        Open(kSceneEditor);
        ASSERT_NO_FATAL_FAILURE(DragLeftWidth(kDraggedWidth));
        Move(kSceneEditor, _dock->GetNodeId(PanelPlace::Bottom));
        Open(kConsole);

        _dock->ApplyPreset(EditorWorkspace::UI);
        Settle();

        EXPECT_EQ(_dock->GetShownWorkspace(), WorkspaceId(EditorWorkspace::UI));
        EXPECT_TRUE(IsOnTheLeft(kSceneEditor));
        EXPECT_TRUE(IsUnderTheViewport(kAssetBrowser));
        EXPECT_FALSE(Panel(kConsole).open);
        EXPECT_NEAR(LeftWidth(kSceneEditor), kDraggedWidth, kWidthSlack) << "a preset keeps the sizes of the person";

        _viewport->open = false;
        _dock->Reset();
        Settle();

        EXPECT_FALSE(Panel(kSceneEditor).open);
        EXPECT_FALSE(Panel(kAssetBrowser).open);
        EXPECT_TRUE(_viewport->open);
        Open(kSceneEditor);
        EXPECT_LT(LeftWidth(kSceneEditor), kDraggedWidth - kWidthSlack) << "the default width";
    }

    TEST_F(PanelDockTest, AnAppsWorkspaceDocksItsPanelInItsSlotAndAFirstStartInItShowsIt) {
        EndRun();
        RemoveDirectory(_directory);
        MakeEmptyDirectory(_directory);
        _catalog.Add(MakeWorkspaceEntry("Lab", {{"Experiment", "Left"}, {"Ghost", "Right"}}));
        _firstStart = WorkspaceId(kLab);
        StartRun();
        AddPanel(kExperiment, "The Experiment###Experiment", PanelPlace::Bottom, false);

        Settle();

        EXPECT_EQ(_dock->GetShownWorkspace(), WorkspaceId(kLab));
        EXPECT_TRUE(Panel(kExperiment).open);
        EXPECT_TRUE(IsOnTheLeft(kExperiment));
        EXPECT_FALSE(Panel(kAssetBrowser).open);
    }

    TEST_F(PanelDockTest, AChatMadeLaterDocksIntoTheColumnAndAFloatedOneStaysOutUntilAReset) {
        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();
        ASSERT_TRUE(IsInTheChatColumn(1));
        ImGui::DockBuilderDockWindow("Claude 1###chat1", 0);
        Settle();

        _chats.push_back(MakeUnique<FakeChat>(2));
        Settle();

        EXPECT_TRUE(IsInTheChatColumn(2));
        EXPECT_EQ(NodeNamed("Claude 1###chat1"), nullptr) << "a repair of the skeleton leaves a window of the person alone";

        _dock->Reset();
        Settle();
        EXPECT_TRUE(IsInTheChatColumn(1));
        EXPECT_TRUE(IsInTheChatColumn(2));
    }

    TEST_F(PanelDockTest, AHiddenColumnGivesItsRoomAwayAndItsChatsComeBackIntoItAtTheSameWidth) {
        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();
        const float narrow = MiddleWidth();
        ASSERT_TRUE(IsInTheChatColumn(1));
        const float column = NodeNamed("Claude 1###chat1")->Size.x;

        _dock->SetChatShown(false);
        Settle();
        EXPECT_GT(MiddleWidth(), narrow);

        // The last window of the left column moves away, which has the skeleton made anew with the chats in no node
        Open(kSceneEditor);
        Move(kSceneEditor, _dock->GetNodeId(PanelPlace::Bottom));

        _dock->SetChatShown(true);
        Settle();
        ASSERT_TRUE(IsInTheChatColumn(1));
        EXPECT_NEAR(NodeNamed("Claude 1###chat1")->Size.x, column, kWidthSlack);
    }

    TEST_F(PanelDockTest, AHiddenColumnIsStillHiddenAfterARestartAndAResetShowsIt) {
        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();
        _dock->SetChatShown(false);
        Settle();

        Restart();
        EXPECT_FALSE(_dock->GetModel().IsChatShown());

        _chats.push_back(MakeUnique<FakeChat>(1));
        _dock->Reset();
        Settle();
        EXPECT_TRUE(IsInTheChatColumn(1));
    }

    TEST_F(PanelDockTest, AColumnWithNoChatHoldsAWindowThatOffersOne) {
        const EditorChatWindowHandle source = EditorChatWindows::GetInstance().RegisterSource();
        Settle();
        ASSERT_TRUE(HasPlaceholder());

        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();
        EXPECT_FALSE(HasPlaceholder());
        EXPECT_TRUE(IsInTheChatColumn(1));

        _chats.clear();
        Settle();
        EXPECT_TRUE(HasPlaceholder());

        _dock->SetChatShown(false);
        Settle();
        EXPECT_FALSE(HasPlaceholder());
    }

    TEST_F(PanelDockTest, AnEditorThatCannotMakeAChatHasNoWindowInTheColumn) {
        Settle();

        EXPECT_FALSE(HasPlaceholder());
        const ImGuiDockNode* const middle = NodeNamed("Viewport");
        ASSERT_NE(middle, nullptr);
        EXPECT_EQ(middle->Size.x, ImGui::DockBuilderGetNode(_dockspace)->Size.x);
    }

    TEST_F(PanelDockTest, WithNoMakerOfChatsTheColumnIsThereWhileAChangeIsPending) {
        Settle();
        const float alone = MiddleWidth();
        {
            PendingChange pending;
            Settle();
            ASSERT_TRUE(HasPlaceholder());
            EXPECT_LT(MiddleWidth(), alone);

            pending.Keep();
            Settle();
            EXPECT_FALSE(HasPlaceholder());
            EXPECT_EQ(MiddleWidth(), alone);
        }
        const PendingChange again;
        Settle();
        EXPECT_TRUE(HasPlaceholder());
    }

    TEST_F(PanelDockTest, AColumnThePersonHidStaysHiddenWhenAChangeArrives) {
        Settle();
        _dock->SetChatShown(false);
        Settle();

        const PendingChange pending;
        Settle();

        EXPECT_FALSE(HasPlaceholder());
        EXPECT_FALSE(_dock->GetModel().IsChatShown());
    }

    TEST_F(PanelDockTest, NoWindowCanSplitTheSkeletonOrLieOverTheViewportOrTheChats) {
        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();

        const ImGuiDockNode* const middle = NodeNamed("Viewport");
        const ImGuiDockNode* const chat = NodeNamed("Claude 1###chat1");
        ASSERT_NE(middle, nullptr);
        ASSERT_NE(chat, nullptr);
        EXPECT_TRUE(middle->MergedFlags & ImGuiDockNodeFlags_NoDockingSplit);
        EXPECT_TRUE(chat->MergedFlags & ImGuiDockNodeFlags_NoDockingSplit);
        EXPECT_TRUE(middle->MergedFlags & ImGuiDockNodeFlags_NoDockingOverMe);
        EXPECT_TRUE(chat->MergedFlags & ImGuiDockNodeFlags_NoDockingOverMe);
    }

    TEST_F(PanelDockTest, ALoadedLayoutMovesThePanelsAndOneWithoutTheSkeletonLeavesThemAtTheirPlaces) {
        Settle();
        Open(kSceneEditor);
        Open(kConsole);
        Move(kSceneEditor, _dock->GetNodeId(PanelPlace::Bottom));
        const String bottom(ImGui::SaveIniSettingsToMemory());
        _dock->ApplyPreset(EditorWorkspace::Profiling);
        Settle();
        ASSERT_TRUE(IsOnTheLeft(kSceneEditor));

        _dock->LoadLayout(bottom);
        Settle();

        EXPECT_TRUE(IsUnderTheViewport(kSceneEditor));
        EXPECT_EQ(_dock->GetModel().GetPlace(kSceneEditor), PanelPlace::Bottom);

        // As a layout of a build before the skeleton: a tree of another dock space
        _dock->LoadLayout(String("[Docking][Data]\nDockSpace ID=0x0BADCAFE Window=0x11111111 Pos=0,0 Size=800,600 CentralNode=1\n\n"));
        Settle();

        EXPECT_TRUE(IsUnderTheViewport(kSceneEditor));
        EXPECT_TRUE(IsUnderTheViewport(kConsole));
        EXPECT_EQ(_dock->GetModel().GetPlace(kConsole), PanelPlace::Bottom) << "no panel became a window of its own";
    }

    TEST_F(PanelDockTest, WindowsOfTheirOwnOpenInACascadeInsideTheWorkArea) {
        Settle();

        Open(kHistory);
        Open(kPreferences);

        const ImGuiWindow* const history = ImGui::FindWindowByName("History###History");
        const ImGuiWindow* const preferences = ImGui::FindWindowByName("Preferences###Preferences");
        ASSERT_NE(history, nullptr);
        ASSERT_NE(preferences, nullptr);
        EXPECT_TRUE(history->Pos.x != preferences->Pos.x || history->Pos.y != preferences->Pos.y);
        for (const ImGuiWindow* const window : {history, preferences}) {
            EXPECT_GE(window->Pos.x, 0.0f);
            EXPECT_GE(window->Pos.y, 0.0f);
            EXPECT_LE(window->Pos.x + window->Size.x, kDisplaySize.x);
            EXPECT_LE(window->Pos.y + window->Size.y, kDisplaySize.y);
        }
    }

    TEST_F(PanelDockTest, APanelNobodyHasIsOneWarningPerPanel) {
        EndRun();
        EditorWorkspaceEntry lab = MakeWorkspaceEntry("Lab", {{"SceneEditor", "Left"}, {"Ghost", "Right"}, {"Phantom", "CenterBottom"}});
        lab.pins.emplace();
        for (const PoolString pin : {PoolString("Phantom"_intern), PoolString(kSceneEditor), PoolString("Wraith"_intern)}) {
            lab.pins->emplace_back().panel = pin;
        }
        _catalog.Add(lab);
        StartRun();
        Settle();
        const LogRecorder log;

        _dock->WarnOfUnknownPanels();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "Ghost"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "Phantom"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "Wraith"}), 1u) << "a panel only pins name";
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 3u);
    }

    TEST_F(PanelDockTest, APressReachesAPanelListedSinceTheLastFrame) {
        Settle();
        // The rail draws from the live catalogue, so a document's panel made just now already has a tab
        AddPanel("Document"_intern, "Document###Document", PanelPlace::Bottom, false);
        _dock->Press("Document"_intern);

        EXPECT_TRUE(Panel("Document"_intern).open);
    }

    TEST_F(PanelDockTest, ACommandMovesAnOpenPanelBetweenTheColumnsAndTheOtherLeftOneCloses) {
        Settle();
        Open(kSceneEditor);
        Open(kConsole);

        ASSERT_TRUE(_dock->Move(kConsole, PanelPlace::Left));
        Settle();

        EXPECT_TRUE(IsOnTheLeft(kConsole));
        EXPECT_FALSE(Panel(kSceneEditor).open);
        EXPECT_EQ(_dock->GetModel().GetPlace(kConsole), PanelPlace::Left);

        // The column the last window left goes with it, and the next move makes it again
        ASSERT_TRUE(_dock->Move(kConsole, PanelPlace::Bottom));
        Settle();
        EXPECT_TRUE(IsUnderTheViewport(kConsole));
        ASSERT_TRUE(_dock->Move(kConsole, PanelPlace::Left));
        Settle();
        EXPECT_TRUE(IsOnTheLeft(kConsole));
        EXPECT_EQ(_dock->GetModel().GetPlace(kConsole), PanelPlace::Left);
    }

    TEST_F(PanelDockTest, ACommandOpensAClosedPanelAtThePlaceAlsoWhereNoPanelStands) {
        Settle();

        ASSERT_TRUE(_dock->Move(kConsole, PanelPlace::Left));
        ASSERT_TRUE(_dock->Move(kTodo, PanelPlace::Bottom));
        Settle();

        EXPECT_TRUE(Panel(kConsole).open);
        EXPECT_TRUE(IsOnTheLeft(kConsole));
        EXPECT_TRUE(Panel(kTodo).open);
        EXPECT_TRUE(IsUnderTheViewport(kTodo));
    }

    TEST_F(PanelDockTest, AMovedPanelStandsInFrontOfTheTabsItJoins) {
        Settle();
        Open(kSceneEditor);
        Open(kConsole);
        Open(kAssetBrowser);
        ASSERT_NE(NodeOf(kAssetBrowser), nullptr);

        ASSERT_TRUE(_dock->Move(kSceneEditor, PanelPlace::Bottom));
        Settle();

        ASSERT_TRUE(IsUnderTheViewport(kSceneEditor));
        EXPECT_EQ(NodeOf(kSceneEditor)->VisibleWindow, ImGui::FindWindowByName(Panel(kSceneEditor).window.c_str()));

        ASSERT_TRUE(_dock->Move(kConsole, PanelPlace::Bottom));
        Settle();
        EXPECT_EQ(NodeOf(kConsole)->VisibleWindow, ImGui::FindWindowByName(Panel(kConsole).window.c_str()));
    }

    TEST_F(PanelDockTest, ACommandPutsADockedPanelIntoAWindowOfTheWorkAreaOnNoOtherOneAndBack) {
        Settle();
        Open(kHistory);
        Open(kConsole);
        Open(kSceneEditor);

        ASSERT_TRUE(_dock->Move(kConsole, PanelPlace::Window));
        ASSERT_TRUE(_dock->Move(kTodo, PanelPlace::Window));
        Settle();

        const ImGuiWindow* const history = ImGui::FindWindowByName("History###History");
        const ImGuiWindow* const console = ImGui::FindWindowByName("Console###Console");
        const ImGuiWindow* const todo = ImGui::FindWindowByName("Todo###Todo");
        ASSERT_TRUE(history != nullptr && console != nullptr && todo != nullptr);
        for (const ImGuiWindow* const window : {console, todo}) {
            EXPECT_EQ(window->DockNode, nullptr);
            EXPECT_GE(window->Pos.x, 0.0f);
            EXPECT_GE(window->Pos.y, 0.0f);
            EXPECT_LE(window->Pos.x + window->Size.x, kDisplaySize.x);
            EXPECT_LE(window->Pos.y + window->Size.y, kDisplaySize.y);
            EXPECT_LT(window->Size.x, kDisplaySize.x / 2.0f) << "not the width of the node it left";
        }
        EXPECT_TRUE(console->Pos.x != history->Pos.x || console->Pos.y != history->Pos.y);
        EXPECT_TRUE(todo->Pos.x != history->Pos.x || todo->Pos.y != history->Pos.y);
        EXPECT_TRUE(todo->Pos.x != console->Pos.x || todo->Pos.y != console->Pos.y);
        EXPECT_EQ(_dock->GetModel().GetPlace(kConsole), PanelPlace::Window);
        EXPECT_TRUE(IsOnTheLeft(kSceneEditor)) << "the column of the others stays";

        ASSERT_TRUE(_dock->Move(kConsole, PanelPlace::Bottom));
        Settle();
        EXPECT_TRUE(IsUnderTheViewport(kConsole));
        EXPECT_EQ(_dock->GetModel().GetPlace(kConsole), PanelPlace::Bottom);
    }

    TEST_F(PanelDockTest, MovesAndPinsOfTheCommandsComeBackAfterARestart) {
        Settle();
        Open(kSceneEditor);
        ASSERT_TRUE(_dock->Move(kSceneEditor, PanelPlace::Window));
        ASSERT_TRUE(_dock->Move(kConsole, PanelPlace::Left));
        ASSERT_TRUE(_dock->SetPinned(kConsole, true));
        Settle();

        Restart();

        EXPECT_TRUE(Panel(kSceneEditor).open);
        EXPECT_EQ(NodeOf(kSceneEditor), nullptr);
        EXPECT_TRUE(IsOnTheLeft(kConsole));
        EXPECT_TRUE(_dock->GetModel().IsPinned(kConsole));
    }

    TEST_F(PanelDockTest, TheViewportAndAnUnknownIdTakeNoMoveAndNoPin) {
        Settle();

        EXPECT_FALSE(_dock->Move(kViewport, PanelPlace::Left));
        EXPECT_FALSE(_dock->SetPinned(kViewport, true));
        EXPECT_FALSE(_dock->Move("Gone"_intern, PanelPlace::Window));
        Settle();
        EXPECT_EQ(NodeNamed("Viewport")->Size.x, ImGui::DockBuilderGetNode(_dockspace)->Size.x);
    }

    TEST_F(PanelDockTest, AFirstStartInAnAppsWorkspaceShowsItAsItIsSaid) {
        StartInLab();
        Settle();
        AddExperiment();

        ASSERT_NO_FATAL_FAILURE(ExpectTheLabScreen());
        Open(kPreferences);
        const ImVec2 history = WindowOf(kHistory)->Pos;
        const ImVec2 preferences = WindowOf(kPreferences)->Pos;
        EXPECT_TRUE(history.x != preferences.x || history.y != preferences.y) << "both were placed before either had a window";
    }

    TEST_F(PanelDockTest, AResetGivesTheAppsStartBackAndARestartBeforeItKeepsWhatThePersonDid) {
        StartInLab();
        Settle();
        AddExperiment();
        Open(kTodo);
        ASSERT_NO_FATAL_FAILURE(DragLeftWidth(kDraggedWidth));
        ASSERT_TRUE(_dock->Move(kExperiment, PanelPlace::Bottom));
        Panel(kHistory).open = false;
        _viewport->open = false;
        _dock->SetChatShown(true);
        Settle();

        const bool viewport = _viewport->open;
        EndRun();
        StartRun();
        AddExperiment();
        _viewport->open = viewport;  // as its own stored state does
        Settle();

        ASSERT_TRUE(IsOnTheLeft(kTodo));
        EXPECT_NEAR(LeftWidth(kTodo), kDraggedWidth, kWidthSlack);
        EXPECT_TRUE(IsUnderTheViewport(kExperiment));
        EXPECT_FALSE(Panel(kSceneEditor).open);
        EXPECT_FALSE(Panel(kHistory).open);
        EXPECT_TRUE(_dock->GetModel().IsChatShown());

        _dock->Reset();
        Settle();

        ASSERT_NO_FATAL_FAILURE(ExpectTheLabScreen());
        EXPECT_EQ(_dock->GetShownWorkspace(), WorkspaceId(kLab));
    }

    TEST_F(PanelDockTest, APagedLayoutTakesAWorkspaceAndTheDesktopShowsItOnTheWayBack) {
        StartInLab();
        Settle();
        AddExperiment();
        Open(kTodo);
        ASSERT_TRUE(_dock->Move(kConsole, PanelPlace::Window));
        Settle();

        SetPaged(true);
        _dock->Reset();
        Settle();
        SetPaged(false);

        ASSERT_NO_FATAL_FAILURE(ExpectTheLabScreen());
    }

    TEST_F(PanelDockTest, ASettledFrameAllocatesNothing) {
        const EditorChatWindowHandle source = EditorChatWindows::GetInstance().RegisterSource();
        Settle();
        Open(kSceneEditor);
        Open(kConsole);

        ExpectNoAllocations([&] { Settle(); });
    }

    TEST_F(PanelDockTest, AStoredStateOfARetiredPanelIsToldAsAToastOnceForEachPlaceItWentTo) {
        EndRun();
        WriteFile(_directory / kPanelsFileName, R"({"panels": {"ConfigEditor": {"open": true}, "SpriteLibrary": {"open": true}, "Scenes": {"open": true, "place": "Window"}}})");
        const ToastRecorder toasts;
        StartRun();

        Settle();
        Settle();

        EXPECT_EQ(toasts.texts, (Vector<String>{"Config Editor and Sprite Library are now part of Files", "The Scenes panel is now the list of the scene button in the top bar"}));
    }

}  // namespace BECore::Tests
