#include <BECore/WorkspaceEntries.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/WorkspaceLayouts.h>
#include <Widgets/EditorLayout/WorkspaceSwitcher.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        using namespace EditorPanelIds;

        constexpr auto kLab = "Lab"_intern;
        constexpr auto kExperiment = "Experiment"_intern;
        // An app's panel asset, a window the engine's table lacks
        constexpr auto kExperimentWindow = "The Experiment###Experiment"_intern;

        constexpr ImVec2 kDisplaySize{1600.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;

        /// A panel as the editor has it: a window that is submitted while open
        class WindowPanel : public IEditorPanel {
        public:
            explicit WindowPanel(const WorkspacePanel& panel) : id(panel.id), window(panel.window) {
                // As a fresh editor opens them: the panels of the Scene workspace
                open = MakeReadyState(EditorWorkspace::Scene).open[id];
                handle = EditorPanelRegistry::GetInstance().Register(id, *this);
            }

            [[nodiscard]] bool IsOpen() const override {
                return open;
            }
            void SetOpen(bool value) override {
                open = value;
            }

            PoolString id;
            StringView window;
            bool open = false;
            EditorPanelHandle handle;
        };

        /// A chat window as the terminal makes it: registered under `###chat<n>`, drawn as `Claude <n>###chat<n>` for as long as it lives
        struct FakeChat {
            explicit FakeChat(int number) : name(Format("Claude {}###chat{}", number, number)), handle(EditorChatWindows::GetInstance().Register(Format("###chat{}", number))) {}

            String name;
            EditorChatWindowHandle handle;
        };

    }  // namespace

    /// The switcher over a real ImGui docking context with no backend, driven as EditorLayoutWidget drives it, with one window per engine panel
    class WorkspaceLayoutsTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _directory = TestTempDirectory("WorkspaceLayouts");
            MakeEmptyDirectory(_directory);
            StartRun();
        }

        void TearDown() override {
            EndRun();
            RemoveDirectory(_directory);
        }

        /// A new editor: a context with no ini, new panels, a switcher that reads the folder
        void StartRun() {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            for (const WorkspacePanel& panel : GetWorkspacePanels()) {
                _panels.push_back(MakeUnique<WindowPanel>(panel));
            }
            for (const WorkspacePanel& panel : _appPanels) {
                _panels.push_back(MakeUnique<WindowPanel>(panel));
                // As an asset with `open="true"`
                _panels.back()->open = true;
            }
            _switcher.emplace(_directory, _firstStart, _catalog);
        }

        /// A new editor with no user files, of an app that declares the workspace `Lab` and has the panel `Experiment`. `Lab` also names two panels that nobody has
        void StartAppEditor(WorkspaceId firstStart = EditorWorkspace::Scene) {
            EndRun();
            RemoveDirectory(_directory);
            MakeEmptyDirectory(_directory);
            _appPanels = {{kExperiment, PoolString(kExperimentWindow).ToStringView()}};
            _catalog.Add(MakeWorkspaceEntry("Lab", {{"Experiment", "Left"}, {"Viewport", "Center"}, {"Ghost", "Right"}, {"Phantom", "CenterBottom"}}));
            _firstStart = firstStart;
            StartRun();
        }

        /// The editor's end: the panels die first, then the switcher stores, then the context
        void EndRun() {
            _chats.clear();
            _panels.clear();
            if (_switcher) {
                _switcher->Shutdown();
                _switcher.reset();
            }
            ImGui::DestroyContext();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            _switcher->ApplyPending();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kDisplaySize);
            ImGui::Begin("##Host", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus);
            _dockspace = ImGui::GetID("MainDockSpace");
            _switcher->Update(_dockspace, kDisplaySize);
            ImGui::DockSpace(_dockspace);
            ImGui::End();
            for (const UniquePtr<WindowPanel>& panel : _panels) {
                if (panel->open) {
                    ImGui::Begin(panel->window.data(), &panel->open);
                    ImGui::End();
                }
            }
            for (const UniquePtr<FakeChat>& chat : _chats) {
                ImGui::Begin(chat->name.c_str());
                ImGui::End();
            }
            ImGui::EndFrame();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        void SwitchTo(WorkspaceId workspace) {
            _switcher->SwitchTo(workspace);
            Settle();
        }

        [[nodiscard]] WindowPanel& Panel(PoolString id) {
            return *static_cast<WindowPanel*>(EditorPanelRegistry::GetInstance().Find(id));
        }

        /// The dock node the window of @p id is in, null when it floats or was never made
        [[nodiscard]] ImGuiDockNode* NodeOf(PoolString id) {
            const ImGuiWindow* const window = ImGui::FindWindowByName(Panel(id).window.data());
            ImGuiDockNode* const node = window != nullptr ? window->DockNode : nullptr;
            return node != nullptr && ImGui::DockNodeGetRootNode(node)->ID == _dockspace ? node : nullptr;
        }

        void AddChat(int number) {
            _chats.push_back(MakeUnique<FakeChat>(number));
        }

        /// The chat with the number @p number is gone: its registration ends and the window is no longer drawn
        void RemoveChat(int number) {
            const String name = Format("Claude {}###chat{}", number, number);
            _chats.erase(eastl::remove_if(_chats.begin(), _chats.end(), [&](const UniquePtr<FakeChat>& chat) { return chat->name == name; }), _chats.end());
        }

        /// The dock node of the chat window @p number in the dock space, null when it floats or was never drawn
        [[nodiscard]] ImGuiDockNode* ChatNode(int number) {
            const String name = Format("Claude {}###chat{}", number, number);
            const ImGuiWindow* const window = ImGui::FindWindowByName(name.c_str());
            ImGuiDockNode* const node = window != nullptr ? window->DockNode : nullptr;
            return node != nullptr && ImGui::DockNodeGetRootNode(node)->ID == _dockspace ? node : nullptr;
        }

        /// The user pulls the chat window @p number out of its node
        void FloatChat(int number) {
            const String name = Format("Claude {}###chat{}", number, number);
            ImGuiWindow* const window = ImGui::FindWindowByName(name.c_str());
            ASSERT_NE(window, nullptr);
            ImGui::SetWindowDock(window, 0, ImGuiCond_Always);
            Settle();
        }

        /// The user's drag of the window of @p moved onto the tabs of @p target
        void MoveWindowToNodeOf(PoolString moved, PoolString target) {
            const ImGuiDockNode* const node = NodeOf(target);
            ASSERT_NE(node, nullptr);
            ImGui::DockBuilderDockWindow(Panel(moved).window.data(), node->ID);
            Settle();
        }

        Path _directory;
        Vector<WorkspacePanel> _appPanels;  // the panels of the app, beside the engine's
        WorkspaceCatalog _catalog;
        WorkspaceId _firstStart = EditorWorkspace::Scene;
        Vector<UniquePtr<WindowPanel>> _panels;
        Vector<UniquePtr<FakeChat>> _chats;
        Optional<WorkspaceSwitcher> _switcher;
        ImGuiID _dockspace = 0;
    };

    TEST_F(WorkspaceLayoutsTest, EveryReadyLayoutOpensItsPanelsAndDocksEachWhereItsSlotSays) {
        Settle();
        for (const EditorWorkspace workspace : EnumUtils<EditorWorkspace>::Values()) {
            SwitchTo(workspace);
            const String name(EnumUtils<EditorWorkspace>::ToString(workspace));
            const WorkspaceState ready = MakeReadyState(workspace);
            for (const UniquePtr<WindowPanel>& panel : _panels) {
                EXPECT_EQ(panel->open, ready.open.at(panel->id)) << name.c_str() << " " << panel->window.data();
            }
            const ImGuiDockNode* const center = NodeOf(kViewport);
            ASSERT_NE(center, nullptr) << name.c_str();
            for (const WorkspaceDock& dock : GetReadyWorkspace(workspace).docks) {
                const ImGuiDockNode* const node = NodeOf(dock.panel);
                ASSERT_NE(node, nullptr) << name.c_str() << " " << dock.panel.ToStringView().data();
                const bool left = dock.slot == WorkspaceSlot::Left || dock.slot == WorkspaceSlot::LeftBottom;
                const bool right = dock.slot == WorkspaceSlot::Right || dock.slot == WorkspaceSlot::RightBottom;
                EXPECT_EQ(node->Pos.x < center->Pos.x, left) << name.c_str() << " " << dock.panel.ToStringView().data();
                EXPECT_EQ(node->Pos.x > center->Pos.x, right) << name.c_str() << " " << dock.panel.ToStringView().data();
                // Each slot is a node of its own
                for (const WorkspaceDock& other : GetReadyWorkspace(workspace).docks) {
                    if (other.panel != dock.panel) {
                        EXPECT_NE(NodeOf(other.panel), node) << name.c_str();
                    }
                }
            }
        }
    }

    TEST_F(WorkspaceLayoutsTest, TheAgentsWorkspaceShowsTheTodoPanelAndTheSceneViewAndNothingElse) {
        Settle();
        SwitchTo(EditorWorkspace::Agents);

        for (const UniquePtr<WindowPanel>& panel : _panels) {
            const bool expected = panel->id == kTodo || panel->id == kViewport;
            EXPECT_EQ(panel->open, expected) << panel->window.data();
        }
        const ImGuiDockNode* const center = NodeOf(kViewport);
        const ImGuiDockNode* const todo = NodeOf(kTodo);
        ASSERT_NE(center, nullptr);
        ASSERT_NE(todo, nullptr);
        EXPECT_LT(todo->Pos.x, center->Pos.x);
    }

    TEST_F(WorkspaceLayoutsTest, AMovedWindowAndAnOpenedPanelComeBackWithTheirWorkspace) {
        Settle();
        MoveWindowToNodeOf(kSpriteLibrary, kSceneEditor);
        ASSERT_EQ(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor));
        Panel(kConsole).open = true;
        Settle();

        SwitchTo(EditorWorkspace::UI);
        EXPECT_NE(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor));
        EXPECT_FALSE(Panel(kConsole).open);

        SwitchTo(EditorWorkspace::Scene);
        EXPECT_NE(NodeOf(kSpriteLibrary), nullptr);
        EXPECT_EQ(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor));
        EXPECT_TRUE(Panel(kConsole).open);
    }

    TEST_F(WorkspaceLayoutsTest, TwoSwitchesBeforeAFrameStoreNothingOfTheScreenStillShown) {
        Settle();
        MoveWindowToNodeOf(kSpriteLibrary, kSceneEditor);

        _switcher->SwitchTo(EditorWorkspace::UI);
        SwitchTo(EditorWorkspace::Animation);
        SwitchTo(EditorWorkspace::UI);
        EXPECT_NE(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor)) << "the UI never had the Scene's screen";

        SwitchTo(EditorWorkspace::Scene);
        EXPECT_EQ(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor));
    }

    TEST_F(WorkspaceLayoutsTest, ResetBringsTheActiveWorkspaceBackToItsReadyLayoutAndPanels) {
        Settle();
        MoveWindowToNodeOf(kSpriteLibrary, kSceneEditor);
        Panel(kConsole).open = true;
        Settle();

        _switcher->Reset();
        Settle();

        EXPECT_NE(NodeOf(kSpriteLibrary), nullptr);
        EXPECT_NE(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor));
        EXPECT_FALSE(Panel(kConsole).open);
    }

    TEST_F(WorkspaceLayoutsTest, TheNextRunWithoutADockTreeShowsTheActiveWorkspaceAsItWasLeft) {
        Settle();
        SwitchTo(EditorWorkspace::Profiling);
        MoveWindowToNodeOf(kProfiler, kSceneEditor);
        Panel(kActivity).open = true;
        Settle();

        EndRun();
        StartRun();
        Settle();

        EXPECT_EQ(_switcher->GetActive(), EditorWorkspace::Profiling);
        EXPECT_TRUE(Panel(kProfiler).open);
        EXPECT_TRUE(Panel(kActivity).open);
        EXPECT_FALSE(Panel(kSpriteLibrary).open);
        EXPECT_NE(NodeOf(kProfiler), nullptr);
        EXPECT_EQ(NodeOf(kProfiler), NodeOf(kSceneEditor));
    }

    TEST_F(WorkspaceLayoutsTest, ARunThatEndsWhileASwitchWaitsKeepsWhatTheSwitchStored) {
        Settle();
        MoveWindowToNodeOf(kSpriteLibrary, kSceneEditor);
        _switcher->SwitchTo(EditorWorkspace::UI);

        EndRun();
        StartRun();
        Settle();

        EXPECT_EQ(_switcher->GetActive(), EditorWorkspace::UI);
        EXPECT_NE(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor)) << "the Scene's screen was never stored as the UI's";
        SwitchTo(EditorWorkspace::Scene);
        EXPECT_EQ(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor));
    }

    TEST_F(WorkspaceLayoutsTest, ARunWithNoFileKeepsTheTreeAndThePanelsItStartsWith) {
        // What imgui.ini gives: a tree that is not the ready one
        Settle();
        MoveWindowToNodeOf(kSpriteLibrary, kSceneEditor);
        size_t size = 0;
        const char* text = ImGui::SaveIniSettingsToMemory(&size);
        const String ini(text, size);
        EndRun();
        RemoveDirectory(_directory);
        MakeEmptyDirectory(_directory);

        StartRun();
        ImGui::LoadIniSettingsFromMemory(ini.c_str(), ini.size());
        Panel(kConsole).open = true;
        Settle();

        EXPECT_EQ(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor));
        EXPECT_TRUE(Panel(kConsole).open);
        EXPECT_FALSE(GetFileInfo(_directory / kWorkspacesFileName)) << "nothing changed, so nothing is written yet";
    }

    TEST_F(WorkspaceLayoutsTest, ASettledFrameAllocatesNothing) {
        Settle();
        SwitchTo(EditorWorkspace::UI);

        ExpectNoAllocations([&] { Settle(); });
    }

    TEST_F(WorkspaceLayoutsTest, ARunThatNeverDrewStoresNothing) {
        EndRun();

        EXPECT_FALSE(GetFileInfo(_directory / kWorkspacesFileName));
        StartRun();
    }

    TEST_F(WorkspaceLayoutsTest, ALoadedLayoutBecomesTheActiveWorkspaces) {
        Settle();
        MoveWindowToNodeOf(kSpriteLibrary, kSceneEditor);
        size_t size = 0;
        const char* text = ImGui::SaveIniSettingsToMemory(&size);
        const String named(text, size);
        SwitchTo(EditorWorkspace::Animation);

        _switcher->LoadLayout(named);
        Settle();
        EXPECT_EQ(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor));

        SwitchTo(EditorWorkspace::UI);
        SwitchTo(EditorWorkspace::Animation);
        EXPECT_NE(NodeOf(kSpriteLibrary), nullptr);
        EXPECT_EQ(NodeOf(kSpriteLibrary), NodeOf(kSceneEditor));
    }

    TEST_F(WorkspaceLayoutsTest, SwitchingToChatDocksEveryChatWindowAsTabsLeftOfTheViewportAndOpensNothingElse) {
        Settle();
        AddChat(1);
        AddChat(2);
        Settle();
        EXPECT_EQ(ChatNode(1), nullptr) << "a chat made while another workspace is active is left alone";

        SwitchTo(EditorWorkspace::Chat);

        for (const UniquePtr<WindowPanel>& panel : _panels) {
            EXPECT_EQ(panel->open, panel->id == kViewport) << panel->window.data();
        }
        const ImGuiDockNode* const center = NodeOf(kViewport);
        const ImGuiDockNode* const column = ChatNode(1);
        ASSERT_NE(center, nullptr);
        ASSERT_NE(column, nullptr);
        EXPECT_EQ(ChatNode(2), column);
        EXPECT_NE(column, center);
        EXPECT_LT(column->Pos.x, center->Pos.x);
        EXPECT_NEAR(column->Size.x / kDisplaySize.x, GetReadyWorkspace(EditorWorkspace::Chat).leftWidth, 0.02f);
    }

    TEST_F(WorkspaceLayoutsTest, ResetInChatBringsAChatTheUserFloatedBackIntoTheColumn) {
        Settle();
        AddChat(1);
        AddChat(2);
        SwitchTo(EditorWorkspace::Chat);
        ASSERT_NO_FATAL_FAILURE(FloatChat(1));
        ASSERT_EQ(ChatNode(1), nullptr);

        _switcher->Reset();
        Settle();

        ASSERT_NE(ChatNode(1), nullptr);
        EXPECT_EQ(ChatNode(1), ChatNode(2));
        EXPECT_LT(ChatNode(1)->Pos.x, NodeOf(kViewport)->Pos.x);
    }

    TEST_F(WorkspaceLayoutsTest, AChatMadeInChatDocksIntoTheNodeOfOneThatIsDockedElseSplitsTheColumnOffTheViewport) {
        Settle();
        SwitchTo(EditorWorkspace::Chat);
        const ImGuiDockNode* const alone = NodeOf(kViewport);
        ASSERT_NE(alone, nullptr);
        EXPECT_EQ(alone->ID, _dockspace) << "with no chat window the Viewport is the whole dock space";
        EXPECT_TRUE(alone->IsLeafNode());

        AddChat(1);
        Settle();
        const ImGuiDockNode* const first = ChatNode(1);
        ASSERT_NE(first, nullptr);
        EXPECT_NE(first, NodeOf(kViewport));
        EXPECT_LT(first->Pos.x, NodeOf(kViewport)->Pos.x);

        AddChat(2);
        Settle();
        EXPECT_EQ(ChatNode(2), ChatNode(1));
    }

    TEST_F(WorkspaceLayoutsTest, AChatMadeInChatFloatsWhenTheDockSpaceIsSplitAndNoChatIsDockedToJoin) {
        Settle();
        SwitchTo(EditorWorkspace::Chat);
        // The user's own arrangement: the Console in a part below the Viewport
        ImGuiID below = 0;
        ImGui::DockBuilderSplitNode(_dockspace, ImGuiDir_Down, 0.3f, &below, nullptr);
        ImGui::DockBuilderDockWindow(Panel(kConsole).window.data(), below);
        Panel(kConsole).open = true;
        Settle();
        ASSERT_NE(NodeOf(kConsole), nullptr);
        ASSERT_FALSE(ImGui::DockBuilderGetNode(_dockspace)->IsLeafNode());

        AddChat(1);
        Settle();

        EXPECT_EQ(ChatNode(1), nullptr);
    }

    TEST_F(WorkspaceLayoutsTest, AChatWindowThatWasRegisteredAtTheStartKeepsTheNodeTheLayoutFileGave) {
        Settle();
        AddChat(1);
        SwitchTo(EditorWorkspace::Chat);
        const ImGuiDockNode* const column = ChatNode(1);
        ASSERT_NE(column, nullptr);

        EndRun();
        StartRun();
        AddChat(1);
        Settle();

        ASSERT_NE(ChatNode(1), nullptr);
        EXPECT_LT(ChatNode(1)->Pos.x, NodeOf(kViewport)->Pos.x);
    }

    TEST_F(WorkspaceLayoutsTest, AChatMadeOutsideChatDocksWhenTheStoredChatLayoutIsShownAgain) {
        Settle();
        AddChat(1);
        SwitchTo(EditorWorkspace::Chat);
        SwitchTo(EditorWorkspace::Scene);
        AddChat(2);
        Settle();

        SwitchTo(EditorWorkspace::Chat);

        ASSERT_NE(ChatNode(2), nullptr);
        EXPECT_EQ(ChatNode(2), ChatNode(1));
    }

    TEST_F(WorkspaceLayoutsTest, AChatWindowThatLeavesTheRegistryIsForgottenSoItDocksAgainAsANewOne) {
        Settle();
        SwitchTo(EditorWorkspace::Chat);
        AddChat(1);
        Settle();
        ASSERT_NO_FATAL_FAILURE(FloatChat(1));
        ASSERT_EQ(ChatNode(1), nullptr);

        RemoveChat(1);
        Settle();
        AddChat(1);
        Settle();

        ASSERT_NE(ChatNode(1), nullptr);
        EXPECT_LT(ChatNode(1)->Pos.x, NodeOf(kViewport)->Pos.x);
    }

    TEST_F(WorkspaceLayoutsTest, TheLayoutBuilderLeavesOneIniEntryForAChatWindowAndItIsTheOneItsRealWindowUses) {
        Settle();
        AddChat(1);
        SwitchTo(EditorWorkspace::Chat);

        size_t size = 0;
        const char* text = ImGui::SaveIniSettingsToMemory(&size);
        const String ini(text, size);
        size_t entries = 0;
        for (size_t at = ini.find("chat1]"); at != String::npos; at = ini.find("chat1]", at + 1)) {
            ++entries;
        }
        EXPECT_EQ(entries, 1u) << ini.c_str();
        EXPECT_NE(ini.find("DockId="), String::npos);
    }

    TEST_F(WorkspaceLayoutsTest, ASettledFrameOfTheChatWorkspaceAllocatesNothing) {
        Settle();
        AddChat(1);
        SwitchTo(EditorWorkspace::Chat);

        ExpectNoAllocations([&] { Settle(); });
    }

    TEST_F(WorkspaceLayoutsTest, AnAppsPanelIsDockedInItsSlotByItsWorkspaceAndClosedByTheEngines) {
        StartAppEditor();
        Settle();
        EXPECT_FALSE(Panel(kExperiment).open) << "a first start closes what the ready Scene does not dock";

        SwitchTo(WorkspaceId(kLab));
        const ImGuiDockNode* const center = NodeOf(kViewport);
        const ImGuiDockNode* const left = NodeOf(kExperiment);
        ASSERT_NE(center, nullptr);
        ASSERT_NE(left, nullptr);
        EXPECT_LT(left->Pos.x, center->Pos.x);
        EXPECT_FALSE(Panel(kSceneEditor).open);

        SwitchTo(EditorWorkspace::UI);
        EXPECT_FALSE(Panel(kExperiment).open);

        SwitchTo(WorkspaceId(kLab));
        Panel(kExperiment).open = false;
        Settle();
        _switcher->Reset();
        Settle();
        EXPECT_TRUE(Panel(kExperiment).open);
        EXPECT_NE(NodeOf(kExperiment), nullptr);
    }

    TEST_F(WorkspaceLayoutsTest, ASlotOfAPanelThatIsAbsentTakesNoRoom) {
        StartAppEditor(WorkspaceId(kLab));
        Settle();

        const ImGuiDockNode* const center = NodeOf(kViewport);
        const ImGuiDockNode* const dockspace = ImGui::DockBuilderGetNode(_dockspace);
        ASSERT_NE(center, nullptr);
        ASSERT_NE(dockspace, nullptr);
        EXPECT_FLOAT_EQ(center->Pos.x + center->Size.x, dockspace->Pos.x + dockspace->Size.x) << "the Right slot of Ghost";
        EXPECT_FLOAT_EQ(center->Size.y, dockspace->Size.y) << "the CenterBottom slot of Phantom";
    }

    TEST_F(WorkspaceLayoutsTest, AFirstStartInAnAppsWorkspaceShowsItAndTheNextRunRestoresIt) {
        StartAppEditor(WorkspaceId(kLab));
        Settle();
        ASSERT_NE(NodeOf(kExperiment), nullptr);
        EXPECT_FALSE(Panel(kSceneEditor).open);
        MoveWindowToNodeOf(kExperiment, kViewport);
        Panel(kConsole).open = true;
        Settle();

        EndRun();
        _firstStart = EditorWorkspace::Scene;
        StartRun();
        Settle();

        EXPECT_EQ(_switcher->GetActive(), WorkspaceId(kLab));
        EXPECT_TRUE(Panel(kConsole).open);
        ASSERT_NE(NodeOf(kExperiment), nullptr);
        EXPECT_EQ(NodeOf(kExperiment), NodeOf(kViewport));
    }

    TEST_F(WorkspaceLayoutsTest, APanelNobodyHasIsOneWarningPerPanel) {
        StartAppEditor();
        const LogRecorder log;

        _switcher->WarnOfUnknownPanels();
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "Ghost"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "Phantom"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 2u);
    }

    TEST_F(WorkspaceLayoutsTest, ASettledFrameOfAnAppsWorkspaceAllocatesNothing) {
        StartAppEditor(WorkspaceId(kLab));
        Settle();

        ExpectNoAllocations([&] { Settle(); });
    }

}  // namespace BECore::Tests
