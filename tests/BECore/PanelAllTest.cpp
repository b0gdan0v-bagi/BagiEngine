#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/PanelWidgetHarness.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteadyFrames = 4;

        struct TestAsset {
            const char* id;
            const char* attributes;
        };

        constexpr TestAsset kAssets[] = {
            {"Console", R"(tab="Console" command="view.console" icon="terminal" category="Tools" description="The log of the engine")"},
            {"Profiler", R"(tab="Profiler" command="view.profiler" icon="gauge" category="Tools")"},
        };

        /// A shipped asset, loaded as the editor loads it
        constexpr StringView kShippedPanel = "HistoryPanel";

    }  // namespace

    /// "All" of the real layout widget over two assets of the test, a shipped one and the harness's document-like panels
    class PanelAllTest : public PanelWidgetHarness {
    protected:
        void SetUp() override {
            _host.emplace(EditorHostKind::Desktop);
            PanelWidgetHarness::SetUp();
            MakeEmptyDirectory(_directory / "config");
            const Path shipped = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / Format("{}.xml", kShippedPanel);
            WriteFile(_directory / "config" / Format("{}.xml", kShippedPanel), ReadFile(shipped));
            for (const TestAsset& asset : kAssets) {
                WriteFile(_directory / "config" / Format("{}.xml", asset.id), Format(R"(<PanelAsset id="{}" title="{}" {}><elements/></PanelAsset>)", asset.id, asset.id, asset.attributes));
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _directory / "config"));
            _configs.Initialize();
            for (const TestAsset& asset : kAssets) {
                Add(asset.id);
            }
            Add(kShippedPanel);
            _index.Arm(*ImGui::GetCurrentContext());
            Settle();
        }

        void TearDown() override {
            _index.Disarm();
            _panels.clear();
            PanelWidgetHarness::TearDown();
        }

        void Add(StringView name) {
            IntrusivePtr<AssetPanelWidget> panel = New<AssetPanelWidget>();
            panel->SetConfigManager(_configs);
            panel->SetAsset(name);
            panel->Connect();
            _panels.push_back(std::move(panel));
        }

        void DrawMore() override {
            for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
                panel->Update();
            }
        }

        [[nodiscard]] const ImGuiItemRecord* Find(StringView label, StringView window = {}) const {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label) == label && (window.empty() || item.window.find(window.data(), 0, window.size()) != String::npos)) {
                    return &item;
                }
            }
            return nullptr;
        }

        /// The labels of the rows of "All"; empty while it is closed
        [[nodiscard]] Vector<String> Rows() const {
            Vector<String> rows;
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && StringView(item.label).ends_with("##all")) {
                    rows.push_back(item.label);
                }
            }
            eastl::sort(rows.begin(), rows.end());
            return rows;
        }

        void Click(StringView label, StringView window = {}) {
            const ImGuiItemRecord* const item = Find(label, window);
            ASSERT_NE(item, nullptr) << String(label).c_str();
            const ImVec2 center(item->CenterX(), item->CenterY());
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(center.x, center.y);
            Settle();
            io.AddMouseButtonEvent(0, true);
            Settle();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        void OpenAll() {
            Run(EditorCommandIds::kViewAllPanels, "");
        }

        void PressEscape() {
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
            Settle();
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
            Settle();
        }

        [[nodiscard]] bool IsOpen(StringView id) const {
            for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
                if (StringView(panel->GetPanelId()) == id) {
                    return panel->IsOpen();
                }
            }
            return false;
        }

        [[nodiscard]] static bool IsInFront(const char* window) {
            const ImGuiWindow* const found = ImGui::FindWindowByName(window);
            return found != nullptr && found->DockNode != nullptr && found->DockNode->VisibleWindow == found;
        }

        Optional<ScopedEditorHost> _host;
        FileSystem _fileSystem;
        ConfigManager _configs{_fileSystem};
        ImGuiItemIndex _index;
        Vector<IntrusivePtr<AssetPanelWidget>> _panels;
    };

    TEST_F(PanelAllTest, TheLastTabOfTheRailOpensAListOfEveryPanel) {
        EXPECT_TRUE(Rows().empty());

        ASSERT_NO_FATAL_FAILURE(Click("All", "##PanelRail"));

        EXPECT_EQ(Rows(), (Vector<String>{"Console##all", "History##all", "Notes##all", "Profiler##all", "Sheet##all"}));
    }

    TEST_F(PanelAllTest, TheSearchFieldHasTheKeyboardAndFilters) {
        OpenAll();

        ImGui::GetIO().AddInputCharactersUTF8("log of");
        Settle();

        EXPECT_EQ(Rows(), (Vector<String>{"Console##all"}));
        PressEscape();
        OpenAll();
        EXPECT_EQ(Rows().size(), 5U) << "each opening starts with an empty search";
    }

    TEST_F(PanelAllTest, APressOnAClosedPanelOpensItAndClosesTheList) {
        OpenAll();
        ASSERT_NO_FATAL_FAILURE(Click("Console##all"));

        EXPECT_TRUE(IsOpen("Console"));
        EXPECT_TRUE(Rows().empty());

        OpenAll();
        ASSERT_NO_FATAL_FAILURE(Click("Notes##all"));
        EXPECT_TRUE(_notes->IsOpen()) << "a panel with no command is opened on the dock";
    }

    TEST_F(PanelAllTest, APressOnAnOpenPanelBringsItForwardAndNeverClosesIt) {
        Run(EditorCommandIds::kViewConsole, "");
        Run(EditorCommandIds::kViewProfiler, "");
        ASSERT_TRUE(IsInFront("Profiler###Profiler"));

        OpenAll();
        ASSERT_NO_FATAL_FAILURE(Click("Console##all"));
        EXPECT_TRUE(IsInFront("Console###Console"));
        EXPECT_TRUE(IsOpen("Profiler"));

        OpenAll();
        ASSERT_NO_FATAL_FAILURE(Click("Console##all"));
        EXPECT_TRUE(IsOpen("Console"));
        EXPECT_TRUE(IsInFront("Console###Console"));
    }

    TEST_F(PanelAllTest, APanelBehindAnotherTabIsStillOpenForTheMenus) {
        Run(EditorCommandIds::kViewConsole, "");
        Run(EditorCommandIds::kViewProfiler, "");
        ASSERT_FALSE(IsInFront("Console###Console"));

        PanelChordText* const menus = PanelChordTextRegistry::GetInstance().Get();
        ASSERT_NE(menus, nullptr);
        EXPECT_TRUE(menus->IsPanelOpen("view.console"));
        EXPECT_TRUE(menus->IsPanelOpen("view.profiler"));
        EXPECT_FALSE(menus->IsPanelOpen("view.history"));
    }

    TEST_F(PanelAllTest, APinAddsATabToTheRailAndKeepsTheListOpen) {
        OpenAll();
        EXPECT_EQ(Find("History", "##PanelRail"), nullptr);

        ASSERT_NO_FATAL_FAILURE(Click("##pin.History"));
        EXPECT_NE(Find("History", "##PanelRail"), nullptr);
        EXPECT_FALSE(Rows().empty());
        EXPECT_FALSE(IsOpen("History"));

        ASSERT_NO_FATAL_FAILURE(Click("##pin.History"));
        EXPECT_EQ(Find("History", "##PanelRail"), nullptr);
    }

    TEST_F(PanelAllTest, EscapeAndAPressOutsideCloseIt) {
        OpenAll();
        PressEscape();
        EXPECT_TRUE(Rows().empty());

        OpenAll();
        ASSERT_FALSE(Rows().empty());
        ImGui::GetIO().AddMousePosEvent(1200.0f, 600.0f);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        Settle();
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        Settle();
        EXPECT_TRUE(Rows().empty());
    }

    TEST_F(PanelAllTest, ALowWindowScrollsTheList) {
        ImGui::GetIO().DisplaySize = ImVec2(1280.0f, 200.0f);
        Settle();

        OpenAll();

        const ImGuiItemRecord* const row = Find("Console##all");
        const ImGuiItemRecord* const last = Find("Sheet##all");
        ASSERT_TRUE(row != nullptr || last != nullptr);
        const ImGuiWindow* const list = ImGui::FindWindowByName((row != nullptr ? row : last)->window.c_str());
        ASSERT_NE(list, nullptr);
        EXPECT_GT(list->ScrollMax.y, 0.0f);
        EXPECT_LE(list->Pos.y + list->Size.y, 200.0f);
    }

    TEST_F(PanelAllTest, ASteadyFrameWithTheListOpenAllocatesNothing) {
        OpenAll();
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Settle();
            }
        });
    }

    TEST_F(PanelAllTest, APagedLayoutHasNoList) {
        _index.Disarm();
        _panels.clear();
        Stop();
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        Start();
        _index.Arm(*ImGui::GetCurrentContext());

        OpenAll();

        EXPECT_TRUE(Rows().empty());
    }

}  // namespace BECore::Tests
