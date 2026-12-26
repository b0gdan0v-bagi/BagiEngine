#include <BECore/PanelWidgetHarness.h>
#include <Common/Printers.h>
#include <Common/ScopedShippedConfig.h>
#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr auto kHistory = "History"_intern;
        constexpr const char* kChatName = "Claude 1###chat1";
        // What rounding and a splitter may take from a share of the dock
        constexpr float kSizeSlack = 8.0f;

        /// Absolute: `__FILE__` is relative to the build folder with a ccache `base_dir`
        Path SampleFolder() {
            return AbsoluteNormalPath(Path(__FILE__).Parent().Parent().Parent()) / "docs" / "guide" / "examples" / "editor" / "config";
        }

        /// The middle of the editor, no panel of the catalogue
        class MiddlePanel : public IEditorPanel {
        public:
            MiddlePanel() : _handle(EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kViewport, *this)) {}

            [[nodiscard]] bool IsOpen() const override {
                return true;
            }
            void SetOpen(bool /*open*/) override {}

        private:
            EditorPanelHandle _handle;
        };

    }  // namespace

    /// The workspace of the guide's example folder over the real layout widget, with the panels it names
    class WorkspaceSampleTest : public PanelWidgetHarness {
    protected:
        void SetUp() override {
            _config.emplace(SampleFolder());
            MakePanels();
            PanelWidgetHarness::SetUp();
        }

        void TearDown() override {
            PanelWidgetHarness::TearDown();
            _chat.reset();
            _panels.clear();
            _viewport.reset();
            _config.reset();
        }

        void MakePanels() {
            _viewport.emplace();
            _panels.clear();
            for (const PoolString id : {PoolString(EditorPanelIds::kSceneEditor), PoolString(EditorPanelIds::kAssetBrowser), PoolString(EditorPanelIds::kConsole), PoolString(kHistory)}) {
                _panels.push_back(MakeUnique<WindowedPanel>(id));
            }
        }

        /// A new editor over the same folder, its panels as new as the widget
        void Restart() {
            Stop();
            MakePanels();
            Start();
        }

        void DrawMore() override {
            ImGui::Begin("Viewport");
            ImGui::End();
            for (const UniquePtr<WindowedPanel>& panel : _panels) {
                panel->Draw();
            }
            const IEditorLayoutHost* const host = EditorLayoutHostRegistry::GetInstance().Get();
            if (_chat && host != nullptr && host->IsChatColumnShown()) {
                ImGui::Begin(kChatName);
                ImGui::End();
            }
        }

        [[nodiscard]] bool IsOpen(PoolString id) const {
            return EditorPanelRegistry::GetInstance().Find(id)->IsOpen();
        }

        [[nodiscard]] static const ImGuiWindow& Window(const char* name) {
            return *ImGui::FindWindowByName(name);
        }

        [[nodiscard]] static ImVec2 DockSize(const char* name) {
            return ImGui::DockNodeGetRootNode(Window(name).DockNode)->Size;
        }

        void ExpectTheSampleOnScreen() const {
            ASSERT_TRUE(IsOpen(EditorPanelIds::kSceneEditor));
            ASSERT_TRUE(IsOpen(EditorPanelIds::kConsole));
            ASSERT_TRUE(IsOpen(kHistory));
            EXPECT_FALSE(IsOpen(EditorPanelIds::kAssetBrowser));
            const ImGuiWindow& viewport = Window("Viewport");
            const ImGuiWindow& left = Window("SceneEditor");
            const ImGuiWindow& bottom = Window("Console");
            const ImGuiWindow& right = Window("History");
            ASSERT_NE(left.DockNode, nullptr);
            ASSERT_NE(bottom.DockNode, nullptr);
            ASSERT_NE(right.DockNode, nullptr);
            EXPECT_LE(left.Pos.x + left.Size.x, viewport.Pos.x);
            EXPECT_GE(bottom.Pos.y, viewport.Pos.y + viewport.Size.y);
            EXPECT_GE(right.Pos.x, viewport.Pos.x + viewport.Size.x);
            const ImVec2 dock = DockSize("SceneEditor");
            EXPECT_NEAR(left.DockNode->Size.x, 0.2f * dock.x, kSizeSlack);
            EXPECT_NEAR(right.DockNode->Size.x, 0.22f * dock.x, kSizeSlack);
            EXPECT_NEAR(bottom.DockNode->Size.y, 0.28f * dock.y, kSizeSlack);
        }

        [[nodiscard]] Vector<PoolString> Rail() const {
            const Span<const PoolString> rail = EditorLayoutHostRegistry::GetInstance().Get()->GetPanelShellModel()->GetRail();
            return {rail.begin(), rail.end()};
        }

        Optional<ScopedShippedConfig> _config;
        Optional<MiddlePanel> _viewport;
        Vector<UniquePtr<WindowedPanel>> _panels;
        Optional<EditorChatWindowHandle> _chat;
    };

    TEST_F(WorkspaceSampleTest, AFirstStartShowsThePanelsTheSizesThePinsAndNoChatColumn) {
        ASSERT_NO_FATAL_FAILURE(ExpectTheSampleOnScreen());
        EXPECT_EQ(Window("History").DockNode->Size.y, DockSize("History").y) << "with no chat column the right panel has the whole column";
        EXPECT_FALSE(EditorLayoutHostRegistry::GetInstance().Get()->IsChatColumnShown());
        EXPECT_EQ(Rail(), (Vector<PoolString>{EditorPanelIds::kSceneEditor, EditorPanelIds::kAssetBrowser, EditorPanelIds::kConsole, kHistory}));

        Run(EditorCommandIds::kViewMovePanelLeft, "AssetBrowser");

        EXPECT_TRUE(IsOpen(EditorPanelIds::kAssetBrowser));
        EXPECT_FALSE(IsOpen(EditorPanelIds::kSceneEditor)) << "the column on the left holds one panel at a time";
    }

    TEST_F(WorkspaceSampleTest, AShownChatColumnHasTheRightPanelUnderTheChat) {
        _chat.emplace(EditorChatWindows::GetInstance().Register("###chat1"));
        EditorLayoutHostRegistry::GetInstance().Get()->ShowChatColumn();
        Settle();

        const ImGuiWindow& chat = Window(kChatName);
        const ImGuiWindow& history = Window("History");
        ASSERT_NE(chat.DockNode, nullptr);
        ASSERT_NE(history.DockNode, nullptr);
        EXPECT_EQ(history.DockNode->Pos.x, chat.DockNode->Pos.x);
        EXPECT_GT(history.DockNode->Pos.y, chat.DockNode->Pos.y);
        EXPECT_NEAR(history.DockNode->Size.y, 0.5f * DockSize("History").y, kSizeSlack);
    }

    TEST_F(WorkspaceSampleTest, AChangeSurvivesARestartAndResetBringsTheSampleBack) {
        Run(EditorCommandIds::kViewMovePanelLeft, "AssetBrowser");
        Run(EditorCommandIds::kViewMovePanelBottom, "History");

        Restart();

        EXPECT_TRUE(IsOpen(EditorPanelIds::kAssetBrowser));
        EXPECT_FALSE(IsOpen(EditorPanelIds::kSceneEditor));
        EXPECT_EQ(Window("History").DockNode, Window("Console").DockNode);

        Run(EditorCommandIds::kViewResetLayout, "");

        ASSERT_NO_FATAL_FAILURE(ExpectTheSampleOnScreen());
    }

}  // namespace BECore::Tests
