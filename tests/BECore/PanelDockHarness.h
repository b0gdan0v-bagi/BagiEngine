#pragma once

// PanelDock over a real ImGui docking context, with panels and chat windows as the editor has them.

#include <BECore/WorkspaceEntries.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/EditorLayout/PanelShell/PanelDock.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    inline constexpr auto kLab = "Lab"_intern;
    inline constexpr auto kExperiment = "Experiment"_intern;
    inline constexpr auto kHistory = "History"_intern;
    inline constexpr auto kPreferences = "Preferences"_intern;

    // Internal linkage: another harness has this name with another size, and as one inline variable the linker would keep either
    constexpr ImVec2 kDisplaySize{1600.0f, 900.0f};
    inline constexpr ImVec2 kFloatingSize{480.0f, 360.0f};
    inline constexpr float kFrameSeconds = 1.0f / 60.0f;
    inline constexpr int kSettleFrames = 4;
    // A width a person could drag the left column to, and what rounding and the splitter may take from it
    inline constexpr float kDraggedWidth = 420.0f;
    inline constexpr float kWidthSlack = 6.0f;
    // What the Lab workspace says, far enough from the defaults to tell
    inline constexpr float kLabLeftShare = 0.18f;
    inline constexpr float kLabBottomShare = 0.45f;
    inline constexpr ImVec2 kExperimentSize{520.0f, 380.0f};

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
        ViewportPanel() : handle(EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kViewport, *this)) {}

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
            AddPanel(EditorPanelIds::kSceneEditor, "Scene Editor", PanelPlace::Left, true);
            AddPanel(EditorPanelIds::kTodo, "Todo###Todo", PanelPlace::Left, false);
            AddPanel(EditorPanelIds::kAssetBrowser, "Files###AssetBrowser", PanelPlace::Bottom, true);
            AddPanel(EditorPanelIds::kConsole, "Console###Console", PanelPlace::Bottom, false);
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
            ASSERT_TRUE(IsOnTheLeft(EditorPanelIds::kSceneEditor));
            EXPECT_FALSE(Panel(EditorPanelIds::kTodo).open);
            ASSERT_TRUE(IsUnderTheViewport(EditorPanelIds::kConsole));
            EXPECT_TRUE(IsUnderTheViewport(EditorPanelIds::kAssetBrowser));
            EXPECT_EQ(NodeOf(EditorPanelIds::kConsole)->VisibleWindow, WindowOf(EditorPanelIds::kConsole)) << "the workspace asks for this tab";
            EXPECT_TRUE(_viewport->open);
            EXPECT_FALSE(_dock->GetModel().IsChatShown());
            EXPECT_NEAR(LeftWidth(EditorPanelIds::kSceneEditor), kLabLeftShare * kDisplaySize.x, kWidthSlack);
            EXPECT_NEAR(NodeOf(EditorPanelIds::kConsole)->Size.y, kLabBottomShare * kDisplaySize.y, kWidthSlack);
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

}  // namespace BECore::Tests
