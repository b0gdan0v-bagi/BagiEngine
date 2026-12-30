// The right column of the dock: the chats above, the panels of the right column below, either alone taking the whole of it.

#include <BECore/PanelDockHarness.h>
#include <Common/AllocCheck.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kChatName = "Claude 1###chat1";
        // Far enough from the default share of the panels under the chats to tell
        constexpr float kLabRightShare = 0.6f;
        constexpr float kShareSlack = 0.01f;
        constexpr float kDraggedHeight = 500.0f;
        constexpr float kDraggedColumn = 520.0f;

    }  // namespace

    class PanelDockColumnTest : public PanelDockTest {
    protected:
        [[nodiscard]] bool IsOnTheRight(PoolString id) {
            return NodeOf(id) != nullptr && NodeOf(id)->ID == _dock->GetNodeId(PanelPlace::Right);
        }

        [[nodiscard]] float DockHeight() const {
            return ImGui::DockBuilderGetNode(_dockspace)->Size.y;
        }

        /// A chat and the Scene Editor in the right column
        void ShowBoth() {
            _chats.push_back(MakeUnique<FakeChat>(1));
            Settle();
            ASSERT_TRUE(_dock->Move(EditorPanelIds::kSceneEditor, PanelPlace::Right));
            Settle();
        }

        /// @p id stands below the chat, in the same column, at @p share of its height
        void ExpectUnderTheChat(PoolString id, float share = kDockRightBottomHeight) {
            ASSERT_TRUE(IsOnTheRight(id));
            ASSERT_TRUE(IsInTheChatColumn(1));
            const ImGuiDockNode* const panel = NodeOf(id);
            const ImGuiDockNode* const chat = NodeNamed(kChatName);
            EXPECT_EQ(panel->Pos.x, chat->Pos.x);
            EXPECT_EQ(panel->Size.x, chat->Size.x);
            EXPECT_GT(panel->Pos.y, chat->Pos.y);
            EXPECT_NEAR(panel->Size.y, share * DockHeight(), kWidthSlack);
        }

        void ExpectTheChatHasTheWholeColumn() const {
            ASSERT_TRUE(IsInTheChatColumn(1));
            EXPECT_EQ(NodeNamed(kChatName)->Size.y, DockHeight());
        }

        /// The person's drag of the tab of the window @p name to @p target, with the mouse, from the press to the release
        void DragTab(const char* name, ImVec2 target) {
            const ImGuiWindow* const dragged = ImGui::FindWindowByName(name);
            ASSERT_NE(dragged, nullptr);
            const ImVec2 tab = dragged->DC.DockTabItemRect.GetCenter();
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(tab.x, tab.y);
            Frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            Frame();
            // Out of the tab bar first, which undocks the window
            io.AddMousePosEvent(tab.x - 300.0f, tab.y + 200.0f);
            Frame();
            Frame();
            io.AddMousePosEvent(target.x, target.y);
            Settle();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            Settle();
        }
    };

    TEST_F(PanelDockColumnTest, TheChatAndARightPanelShareTheColumnAndEitherAloneTakesTheWholeOfIt) {
        ASSERT_NO_FATAL_FAILURE(ShowBoth());
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(EditorPanelIds::kSceneEditor));
        const float column = NodeNamed(kChatName)->Size.x;

        _dock->SetChatShown(false);
        Settle();
        ASSERT_TRUE(IsOnTheRight(EditorPanelIds::kSceneEditor));
        EXPECT_TRUE(Panel(EditorPanelIds::kSceneEditor).open) << "hiding the chats closes no panel";
        EXPECT_EQ(NodeOf(EditorPanelIds::kSceneEditor)->Size.y, DockHeight());
        EXPECT_EQ(NodeOf(EditorPanelIds::kSceneEditor)->Size.x, column);

        _dock->SetChatShown(true);
        Settle();
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(EditorPanelIds::kSceneEditor));

        Panel(EditorPanelIds::kSceneEditor).open = false;
        Settle();
        ASSERT_NO_FATAL_FAILURE(ExpectTheChatHasTheWholeColumn());
        Open(EditorPanelIds::kSceneEditor);
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(EditorPanelIds::kSceneEditor));

        _dock->SetChatShown(false);
        Panel(EditorPanelIds::kSceneEditor).open = false;
        Settle();
        EXPECT_EQ(NodeNamed("Viewport")->Size.x, ImGui::DockBuilderGetNode(_dockspace)->Size.x) << "an empty column takes no room";
    }

    TEST_F(PanelDockColumnTest, WithNoChatARightPanelHasTheWholeColumn) {
        Settle();
        ASSERT_TRUE(_dock->Move(EditorPanelIds::kSceneEditor, PanelPlace::Right));
        Settle();

        ASSERT_TRUE(IsOnTheRight(EditorPanelIds::kSceneEditor));
        const ImGuiDockNode* const panel = NodeOf(EditorPanelIds::kSceneEditor);
        EXPECT_EQ(panel->Size.y, DockHeight());
        EXPECT_GE(panel->Pos.x, NodeNamed("Viewport")->Pos.x + NodeNamed("Viewport")->Size.x);
    }

    TEST_F(PanelDockColumnTest, AWorkspaceShowsItsRightPanelUnderTheChatAtItsShareAndTheSplittersAreKeptOverARestart) {
        EndRun();
        EditorWorkspaceEntry lab = MakeWorkspaceEntry("Lab", {{"Viewport", "Center"}, {"History", "Right"}});
        lab.chat = true;
        lab.rightBottomHeight = kLabRightShare;
        _catalog.Add(lab);
        _firstStart = WorkspaceId(kLab);
        StartRun();
        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(kHistory, kLabRightShare));

        // As the splitters between the two halves and beside the column set them
        ImGuiDockNode* const panel = ImGui::DockBuilderGetNode(_dock->GetNodeId(PanelPlace::Right));
        ImGuiDockNode* const chat = ImGui::DockBuilderGetNode(_dock->GetChatNodeId());
        panel->SizeRef.y = kDraggedHeight;
        chat->SizeRef.y = DockHeight() - kDraggedHeight;
        panel->ParentNode->SizeRef.x = kDraggedColumn;
        Settle();
        const float share = kDraggedHeight / DockHeight();
        EXPECT_NEAR(_dock->GetModel().GetRightBottomHeight(), share, kShareSlack);
        EXPECT_NEAR(_dock->GetModel().GetChatWidth(), kDraggedColumn / kDisplaySize.x, kShareSlack);

        Restart();
        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(kHistory, share));
        EXPECT_NEAR(NodeOf(kHistory)->Size.x, kDraggedColumn, kWidthSlack);

        _dock->Reset();
        Settle();
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(kHistory, kLabRightShare));
    }

    TEST_F(PanelDockColumnTest, TheOnlyRightPanelDraggedOutLeavesTheChatsInTheColumn) {
        ASSERT_NO_FATAL_FAILURE(ShowBoth());
        const float column = NodeNamed(kChatName)->Size.x;

        Move(EditorPanelIds::kSceneEditor, 0);
        EXPECT_EQ(NodeOf(EditorPanelIds::kSceneEditor), nullptr);
        EXPECT_EQ(_dock->GetModel().GetPlace(EditorPanelIds::kSceneEditor), PanelPlace::Window);
        ASSERT_NO_FATAL_FAILURE(ExpectTheChatHasTheWholeColumn());
        EXPECT_EQ(NodeNamed(kChatName)->Size.x, column);

        // The half of the panels is there again
        ASSERT_TRUE(_dock->Move(EditorPanelIds::kConsole, PanelPlace::Right));
        Settle();
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(EditorPanelIds::kConsole));

        // Also with the chats hidden, which then are in no node
        _dock->SetChatShown(false);
        Settle();
        Move(EditorPanelIds::kConsole, 0);
        _dock->SetChatShown(true);
        Settle();
        ASSERT_NO_FATAL_FAILURE(ExpectTheChatHasTheWholeColumn());
    }

    TEST_F(PanelDockColumnTest, AFloatedChatLeavesTheRightPanelInTheColumnAndAResetBringsItBack) {
        ASSERT_NO_FATAL_FAILURE(ShowBoth());

        ImGui::DockBuilderDockWindow(kChatName, 0);
        Settle();
        EXPECT_EQ(NodeNamed(kChatName), nullptr);
        ASSERT_TRUE(IsOnTheRight(EditorPanelIds::kSceneEditor));
        EXPECT_EQ(NodeOf(EditorPanelIds::kSceneEditor)->Size.y, DockHeight());
        EXPECT_EQ(_dock->GetModel().GetPlace(EditorPanelIds::kSceneEditor), PanelPlace::Right);

        _dock->Reset();
        Settle();
        ASSERT_NO_FATAL_FAILURE(ExpectTheChatHasTheWholeColumn());
    }

    TEST_F(PanelDockColumnTest, APanelIsDraggedOntoTheRightOneAndAwayAgain) {
        ASSERT_NO_FATAL_FAILURE(ShowBoth());
        Open(EditorPanelIds::kConsole);

        Move(EditorPanelIds::kConsole, _dock->GetNodeId(PanelPlace::Right));
        EXPECT_EQ(_dock->GetModel().GetPlace(EditorPanelIds::kConsole), PanelPlace::Right);
        EXPECT_FALSE(Panel(EditorPanelIds::kSceneEditor).open) << "one panel of a column is open";
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(EditorPanelIds::kConsole));

        Move(EditorPanelIds::kConsole, _dock->GetNodeId(PanelPlace::Bottom));
        EXPECT_EQ(_dock->GetModel().GetPlace(EditorPanelIds::kConsole), PanelPlace::Bottom);
        EXPECT_TRUE(IsUnderTheViewport(EditorPanelIds::kConsole));
        ASSERT_NO_FATAL_FAILURE(ExpectTheChatHasTheWholeColumn());

        Open(EditorPanelIds::kSceneEditor);
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(EditorPanelIds::kSceneEditor));
    }

    TEST_F(PanelDockColumnTest, AChatDraggedByItsTabCannotLandOnTheRightPanelAndNoPanelLiesOverTheChats) {
        ASSERT_NO_FATAL_FAILURE(ShowBoth());
        EXPECT_TRUE(NodeNamed(kChatName)->MergedFlags & ImGuiDockNodeFlags_NoDockingOverMe);
        EXPECT_FALSE(NodeOf(EditorPanelIds::kSceneEditor)->MergedFlags & ImGuiDockNodeFlags_NoDockingOverMe);

        // Where the panel stands once the chat has left the column to it
        const ImVec2 panel(NodeNamed(kChatName)->Pos.x + NodeNamed(kChatName)->Size.x * 0.5f, DockHeight() * 0.5f);
        ASSERT_NO_FATAL_FAILURE(DragTab(kChatName, panel));

        EXPECT_EQ(NodeNamed(kChatName), nullptr) << "a float, not a tab over the panel";
        ASSERT_TRUE(IsOnTheRight(EditorPanelIds::kSceneEditor));
        EXPECT_EQ(NodeOf(EditorPanelIds::kSceneEditor)->VisibleWindow, WindowOf(EditorPanelIds::kSceneEditor));
    }

    TEST_F(PanelDockColumnTest, AChatDraggedOutByItsTabCanBeDroppedBackOnTheOtherChats) {
        _chats.push_back(MakeUnique<FakeChat>(1));
        _chats.push_back(MakeUnique<FakeChat>(2));
        Settle();
        ImGui::FocusWindow(ImGui::FindWindowByName(kChatName));
        Settle();

        const ImGuiDockNode* const column = NodeNamed(kChatName);
        ASSERT_NE(column, nullptr);
        ASSERT_NO_FATAL_FAILURE(DragTab(kChatName, ImVec2(column->Pos.x + column->Size.x * 0.5f, column->Pos.y + column->Size.y * 0.5f)));

        EXPECT_TRUE(IsInTheChatColumn(1));
    }

    TEST_F(PanelDockColumnTest, TheViewportDraggedOutByItsTabCanBeDroppedBackOnItsPlace) {
        Settle();
        const ImGuiDockNode* const middle = NodeNamed("Viewport");
        ASSERT_NE(middle, nullptr);
        const ImVec2 center(middle->Pos.x + middle->Size.x * 0.5f, middle->Pos.y + middle->Size.y * 0.5f);
        // Out of the middle first, to the place a person leaves it floating
        ASSERT_NO_FATAL_FAILURE(DragTab("Viewport", ImVec2(120.0f, 120.0f)));
        ASSERT_EQ(NodeNamed("Viewport"), nullptr);

        const ImGuiWindow* const floating = ImGui::FindWindowByName("Viewport");
        ImGuiIO& io = ImGui::GetIO();
        const ImVec2 title(floating->Pos.x + floating->Size.x * 0.5f, floating->Pos.y + ImGui::GetStyle().FramePadding.y * 2.0f);
        io.AddMousePosEvent(title.x, title.y);
        Frame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        Frame();
        io.AddMousePosEvent(center.x, center.y);
        Settle();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        Settle();

        ASSERT_NE(NodeNamed("Viewport"), nullptr);
        EXPECT_TRUE(NodeNamed("Viewport")->IsCentralNode());
    }

    TEST_F(PanelDockColumnTest, AnImguiIniWithTheColumnInOneNodeKeepsTheChatsThereAndTheTabInFront) {
        _chats.push_back(MakeUnique<FakeChat>(1));
        _chats.push_back(MakeUnique<FakeChat>(2));
        Settle();
        Open(EditorPanelIds::kAssetBrowser);
        Open(EditorPanelIds::kConsole);
        ImGui::FocusWindow(ImGui::FindWindowByName(Panel(EditorPanelIds::kAssetBrowser).window.c_str()));
        Settle();
        // ImGui merges the column into one node when a half is left: the tree an older build wrote, whose column was never split
        ImGui::DockBuilderDockWindow("Claude 2###chat2", _dock->GetNodeId(PanelPlace::Right));
        Settle();
        ImGui::DockBuilderDockWindow("Claude 2###chat2", 0);
        const String ini(ImGui::SaveIniSettingsToMemory());
        ASSERT_EQ(ImGui::DockBuilderGetNode(_dock->GetChatNodeId()), nullptr);

        EndRun();
        StartRun();
        ImGui::LoadIniSettingsFromMemory(ini.c_str(), ini.size());
        // The terminal's widget makes its windows after the layout's first frame
        Frame();
        _chats.push_back(MakeUnique<FakeChat>(1));
        Settle();

        ASSERT_NO_FATAL_FAILURE(ExpectTheChatHasTheWholeColumn());
        ASSERT_TRUE(IsUnderTheViewport(EditorPanelIds::kAssetBrowser));
        EXPECT_EQ(NodeOf(EditorPanelIds::kAssetBrowser)->VisibleWindow, WindowOf(EditorPanelIds::kAssetBrowser));
        ASSERT_TRUE(_dock->Move(EditorPanelIds::kSceneEditor, PanelPlace::Right));
        Settle();
        ASSERT_NO_FATAL_FAILURE(ExpectUnderTheChat(EditorPanelIds::kSceneEditor));
    }

    TEST_F(PanelDockColumnTest, ASettledFrameWithBothHalvesAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(ShowBoth());

        ExpectNoAllocations([&] { Settle(); });
    }

}  // namespace BECore::Tests
