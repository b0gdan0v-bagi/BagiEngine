#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/ScopedEditorVariable.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/RenderEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 16;
        constexpr float kFrameSeconds = 1.0f / 60.0f;

        constexpr auto kNotes = "RailNotes"_intern;
        constexpr const char* kNotesWindow = "RailNotes";

        struct RailAsset {
            const char* id;
            const char* attributes;
        };

        /// Ids of engine panels, so the start layout closes them
        constexpr RailAsset kAssets[] = {
            {"Console", R"(tab="Console" command="view.console" icon="terminal" place="Bottom" pin="1")"},
            {"Profiler", R"(tab="Profiler" command="view.profiler" icon="gauge" place="Bottom" pin="2")"},
            {"Todo", R"(tab="Todo" command="view.todo" icon="list-checks" place="Left" pin="3")"},
            {"Generate", R"(tab="Generate" command="view.generate" place="Left" pin="4")"},
            {"History", R"(tab="History" command="view.history" icon="history" window="Floating")"},
        };

        /// A flag registered as a docked panel; with a window of its own name while it is open
        class FlagPanel : public IEditorPanel {
        public:
            FlagPanel(PoolString id, bool open) : _id(id), _window(id.ToStringView()), _open(open), _handle(EditorPanelRegistry::GetInstance().Register(id, *this)) {}

            /// Lists it as a document's panel is: with no command
            void List() {
                _listed = PanelCatalog::GetInstance().Register({_id, _window, "Notes", {}, {}, PanelPlace::Bottom, 0, this});
            }

            [[nodiscard]] bool IsOpen() const override {
                return _open;
            }
            void SetOpen(bool open) override {
                _open = open;
            }

            void Draw() {
                if (_open && _listed) {
                    ImGui::Begin(_window.c_str(), &_open);
                    ImGui::End();
                }
            }

        private:
            PoolString _id;
            String _window;
            bool _open;
            EditorPanelHandle _handle;
            PanelCatalogHandle _listed;
        };

    }  // namespace

    /// The rail of the real layout widget beside real panel widgets, clicked with the mouse of an ImGui context with no backend
    class PanelRailTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("PanelRail");
            MakeEmptyDirectory(_directory);
            MakeEmptyDirectory(_directory / "config");
            for (const RailAsset& asset : kAssets) {
                WriteFile(_directory / "config" / Format("{}.xml", asset.id), Format(R"(<PanelAsset id="{}" title="{}" {}><elements/></PanelAsset>)", asset.id, asset.id, asset.attributes));
            }
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _directory / "config"));
            _configs.Initialize();
            _variable.emplace();
            ScopedEditorVariable::Set(_directory.CStr());
            _defaultLayout = DefaultEditorLayout();
            // The status bar shows the name of the active scene
            EngineEnvironment::UseSceneManager(New<SceneManager>());
        }

        void TearDown() override {
            _index.Disarm();
            _panels.clear();
            _notes.reset();
            _viewport.reset();
            _widget.Reset();
            EngineEnvironment::UseSceneManager({});
            if (ImGui::GetCurrentContext() != nullptr) {
                ImGui::DestroyContext();
            }
            SetActiveImGuiFonts({});
            SetDefaultEditorLayout(_defaultLayout);
            SetActiveEditorLayout(_defaultLayout);
            _variable.reset();
            RemoveDirectory(_directory);
        }

        void Start() {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(1280.0f, 720.0f);
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            _widget = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(_widget->Initialize(deserializer));
            _viewport.emplace(EditorPanelIds::kViewport, true);
            _notes.emplace(kNotes, false);
            _notes->List();
            for (const RailAsset& asset : kAssets) {
                IntrusivePtr<AssetPanelWidget> panel = New<AssetPanelWidget>();
                panel->SetConfigManager(_configs);
                panel->SetAsset(asset.id);
                panel->Connect();
                _panels.push_back(std::move(panel));
            }
            _index.Arm(*ImGui::GetCurrentContext());
            Settle();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            RenderEvents::ImGuiNewFrameEvent::Emit();
            ImGui::NewFrame();
            _widget->Update();
            for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
                panel->Update();
            }
            _notes->Draw();
            ImGui::Render();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The tabs as they are drawn, from the top
        [[nodiscard]] Vector<const ImGuiItemRecord*> Tabs() const {
            Vector<const ImGuiItemRecord*> tabs;
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.window.find("##PanelRail") != String::npos && item.label.find("##") == String::npos && !item.label.empty()) {
                    tabs.push_back(&item);
                }
            }
            eastl::sort(tabs.begin(), tabs.end(), [](const ImGuiItemRecord* left, const ImGuiItemRecord* right) { return left->minY < right->minY; });
            // "All" stands under the tabs and is no tab of a panel
            if (!tabs.empty() && tabs.back()->label == "All") {
                tabs.pop_back();
            }
            return tabs;
        }

        [[nodiscard]] Vector<String> Labels() const {
            Vector<String> labels;
            for (const ImGuiItemRecord* tab : Tabs()) {
                labels.push_back(tab->label);
            }
            return labels;
        }

        [[nodiscard]] const ImGuiItemRecord* FindTab(StringView label) const {
            for (const ImGuiItemRecord* tab : Tabs()) {
                if (StringView(tab->label) == label) {
                    return tab;
                }
            }
            return nullptr;
        }

        /// Whether the tab carries the violet mark of an open panel
        [[nodiscard]] bool IsMarked(StringView label) const {
            const ImGuiItemRecord* const tab = FindTab(label);
            const ImGuiWindow* const window = tab != nullptr ? ImGui::FindWindowByName(tab->window.c_str()) : nullptr;
            if (window == nullptr) {
                ADD_FAILURE() << "no tab " << String(label).c_str();
                return false;
            }
            const ImU32 mark = ImGui::GetColorU32(GetImGuiPalette().accent);
            for (const ImDrawVert& vertex : window->DrawList->VtxBuffer) {
                if (vertex.col == mark && vertex.pos.x >= tab->minX && vertex.pos.x <= tab->maxX && vertex.pos.y >= tab->minY && vertex.pos.y <= tab->maxY) {
                    return true;
                }
            }
            return false;
        }

        void Click(StringView label) {
            const ImGuiItemRecord* const tab = FindTab(label);
            ASSERT_NE(tab, nullptr) << String(label).c_str();
            ClickAt(ImVec2(tab->CenterX(), tab->CenterY()));
        }

        void ClickAt(ImVec2 center) {
            ImGuiIO& io = ImGui::GetIO();
            io.AddMousePosEvent(center.x, center.y);
            Frame();
            io.AddMouseButtonEvent(0, true);
            Frame();
            io.AddMouseButtonEvent(0, false);
            Settle();
        }

        /// Open, and seen: not behind another tab of its node
        [[nodiscard]] static bool IsInFront(const char* window) {
            const ImGuiWindow* const found = ImGui::FindWindowByName(window);
            return found != nullptr && found->DockNode != nullptr && found->DockNode->VisibleWindow == found;
        }

        [[nodiscard]] static bool IsDrawn(const char* window) {
            const ImGuiWindow* const found = ImGui::FindWindowByName(window);
            return found != nullptr && found->LastFrameActive == ImGui::GetFrameCount();
        }

        /// The window of a panel that just closed is still drawn while it fades, so the flag is asked
        [[nodiscard]] bool IsOpen(StringView id) const {
            for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
                if (StringView(panel->GetPanelId()) == id) {
                    return panel->IsOpen();
                }
            }
            ADD_FAILURE() << "no panel " << String(id).c_str();
            return false;
        }

        /// Two panels of one node: a press on the covered one must bring it forward, not close it
        template <typename TPress>
        void ExpectThePressCycle(TPress&& press) {
            press("Console", EditorCommandIds::kViewConsole.View());
            EXPECT_TRUE(IsInFront("Console###Console"));
            press("Profiler", EditorCommandIds::kViewProfiler.View());
            EXPECT_TRUE(IsInFront("Profiler###Profiler"));
            ASSERT_TRUE(IsDrawn("Console###Console"));

            press("Console", EditorCommandIds::kViewConsole.View());
            EXPECT_TRUE(IsInFront("Console###Console")) << "a covered panel comes to the front";
            EXPECT_TRUE(IsDrawn("Profiler###Profiler"));

            press("Console", EditorCommandIds::kViewConsole.View());
            EXPECT_FALSE(IsOpen("Console")) << "a panel in front closes";
            EXPECT_TRUE(IsOpen("Profiler"));
        }

        Path _directory;
        FileSystem _fileSystem;
        ConfigManager _configs{_fileSystem};
        Optional<ScopedEditorVariable> _variable;
        EditorLayoutKind _defaultLayout = EditorLayoutKind::Desktop;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        ImGuiItemIndex _index;
        IntrusivePtr<EditorLayoutWidget> _widget;
        Optional<FlagPanel> _viewport;
        Optional<FlagPanel> _notes;
        Vector<IntrusivePtr<AssetPanelWidget>> _panels;
    };

    TEST_F(PanelRailTest, TheRailShowsThePinnedPanelsByTheirPinThenTheOtherOpenOnesAndMarksTheOpenOnes) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(true);
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Labels(), (Vector<String>{"Console", "Profiler", "Todo", "Generate"}));
        EXPECT_FALSE(IsMarked("Console"));

        EditorCommandEvent::Emit(EditorCommandIds::kViewHistory);
        Settle();
        _notes->SetOpen(true);
        Settle();
        EditorCommandEvent::Emit(EditorCommandIds::kViewConsole);
        Settle();
        EXPECT_EQ(Labels(), (Vector<String>{"Console", "Profiler", "Todo", "Generate", "History", "Notes"}));
        EXPECT_TRUE(IsMarked("Console"));
        EXPECT_TRUE(IsMarked("History"));
        EXPECT_FALSE(IsMarked("Todo"));

        EditorCommandEvent::Emit(EditorCommandIds::kViewHistory);
        Settle();
        EXPECT_EQ(Labels(), (Vector<String>{"Console", "Profiler", "Todo", "Generate", "Notes"}));
    }

    TEST_F(PanelRailTest, AClickOpensAPanelBringsACoveredOneForwardAndClosesTheOneInFront) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(true);
        ASSERT_NO_FATAL_FAILURE(Start());

        ExpectThePressCycle([this](StringView label, StringView /*command*/) { Click(label); });
    }

    /// What a menu item, a hotkey and `editor_command` emit
    TEST_F(PanelRailTest, TheCommandOfAPanelDoesWhatItsTabDoes) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(true);
        ASSERT_NO_FATAL_FAILURE(Start());

        ExpectThePressCycle([this](StringView /*label*/, StringView command) {
            EditorCommandEvent::Emit(PoolString::Intern(command));
            Settle();
        });
    }

    TEST_F(PanelRailTest, TheHeaderOfAnAssetPanelSendsItToTheLeft) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        EditorCommandEvent::Emit(EditorCommandIds::kViewConsole);
        Settle();
        const float below = ImGui::FindWindowByName("Console###Console")->Pos.y;
        const auto left = eastl::find_if(_index.Items().begin(), _index.Items().end(), [](const ImGuiItemRecord& item) { return item.visible && item.label == "##panelLeft"; });
        ASSERT_NE(left, _index.Items().end());

        ASSERT_NO_FATAL_FAILURE(ClickAt(ImVec2(left->CenterX(), left->CenterY())));

        EXPECT_TRUE(IsInFront("Console###Console"));
        EXPECT_LT(ImGui::FindWindowByName("Console###Console")->Pos.y, below) << "the column on the left is the whole height of the dock";
    }

    TEST_F(PanelRailTest, APanelWithNoCommandIsOpenedBroughtForwardAndClosedByItsTab) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        _notes->SetOpen(true);
        Settle();
        EditorCommandEvent::Emit(EditorCommandIds::kViewConsole);
        Settle();
        ASSERT_TRUE(IsInFront("Console###Console"));

        ASSERT_NO_FATAL_FAILURE(Click("Notes"));
        EXPECT_TRUE(_notes->IsOpen());
        EXPECT_TRUE(IsInFront(kNotesWindow));
        ASSERT_NO_FATAL_FAILURE(Click("Notes"));
        EXPECT_FALSE(_notes->IsOpen());
    }

    TEST_F(PanelRailTest, TheBrowserHostHasNoTabOfAPanelItDoesNotOffer) {
        const ScopedEditorHost host(EditorHostKind::Browser);
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Labels(), (Vector<String>{"Console", "Profiler"}));
    }

    TEST_F(PanelRailTest, APagedLayoutHasNoRail) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_TRUE(Tabs().empty());
    }

    TEST_F(PanelRailTest, ASteadyFrameWithTheRailAllocatesNothing) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(true);
        ASSERT_NO_FATAL_FAILURE(Start());
        EditorCommandEvent::Emit(EditorCommandIds::kViewConsole);
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
