#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/PanelHotReloadProbe.h>
#include <BECore/RefCounted/New.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/LayoutStore.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/EditorLayout/PanelShell/PanelDock.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        using namespace EditorPanelIds;

        constexpr ImVec2 kDisplaySize{1600.0f, 900.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr float kBarHeight = 48.0f;
        constexpr int kSettleFrames = 4;
        constexpr float kIniSavingSeconds = 0.01f;

        /// A docked panel as the editor has it: a window drawn while it is open, asking the Phone layout first like the three window sources do
        class PageWindow : public IEditorPanel {
        public:
            explicit PageWindow(const WorkspacePanel& panel) : id(panel.id), window(panel.window) {
                // As a fresh editor opens them: the panels of the Scene workspace
                open = MakeReadyState(EditorWorkspace::Scene).open[id];
                handle = EditorPanelRegistry::GetInstance().Register(id, *this);
                // The viewport is the middle of the editor, no panel of the catalogue
                if (id != kViewport) {
                    listed = PanelCatalog::GetInstance().Register({id, String(window), String(window), {}, {}, PanelPlace::Bottom, 0, this});
                }
            }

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
                ImGuiWindowFlags flags = ImGuiWindowFlags_None;
                if (!BeginPhonePage(id, PhoneWindowRole::Page, flags)) {
                    return;
                }
                ImGui::Begin(window.data(), &open, flags);
                ImGui::End();
            }

            PoolString id;
            StringView window;
            bool open = false;
            EditorPanelHandle handle;
            PanelCatalogHandle listed;
        };

        constexpr StringView kConfigName = "PhoneProbePanel";
        constexpr const char* kPageWindowName = "###Probe";

        /// `{}` slots: the id and the `window` kind of the asset; the model counts its `Update`s
        constexpr const char* kProbeAsset = R"(<PanelAsset id="{}" title="Probe" window="{}" command="view.fileChanges" open="true" width="300" height="200">
  <sources><source name="a" model="CountingPanelModel"/></sources>
  <elements>
    <element type="PanelButton" id="go" text="Go" command="fileChanges.rescan"/>
  </elements>
</PanelAsset>)";

        String IniText() {
            size_t size = 0;
            const char* text = ImGui::SaveIniSettingsToMemory(&size);
            return String(text, size);
        }

    }  // namespace

    /// The dock and the placement over a real ImGui docking context with no backend, driven as EditorLayoutWidget drives them
    class PhoneWindowPlacementTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _directory = TestTempDirectory("PhoneWindowPlacement");
            MakeEmptyDirectory(_directory);
            _activeLayout = GetActiveEditorLayout();
            StartRun();
        }

        void TearDown() override {
            EndRun();
            SetActiveEditorLayout(_activeLayout);
            ClearPhonePageArea();
            RemoveDirectory(_directory);
        }

        /// A new editor: a context with no ini, new panels, a dock that reads the folder. @p preset applies the Scene workspace, so that there are panels on screen
        void StartRun(bool preset = true) {
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            // As the editor has it: ImGui writes this file by itself, soon after a change
            _ini = _directory / "imgui.ini";
            io.IniFilename = _ini.CStr();
            io.IniSavingRate = kIniSavingSeconds;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            for (const WorkspacePanel& panel : GetWorkspacePanels()) {
                _panels.push_back(MakeUnique<PageWindow>(panel));
            }
            _dock.emplace(_directory);
            if (preset) {
                _dock->ApplyPreset(EditorWorkspace::Scene);
            }
            SetActiveEditorLayout(EditorLayoutKind::Desktop);
            _wanted = EditorLayoutKind::Desktop;
        }

        /// The editor's end: the panels die first, then the dock stores, then the context
        void EndRun() {
            _panels.clear();
            if (_dock) {
                _dock->Shutdown();
                _dock.reset();
            }
            ImGui::DestroyContext();
        }

        /// A frame as the layout widget makes it: the layout in force changes before the frame, the Phone layout has no dock space
        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            if (_wanted != GetActiveEditorLayout()) {
                SetActiveEditorLayout(_wanted);
                _dock->SetPaged(_wanted == EditorLayoutKind::Phone);
            }
            _dock->ApplyPending();
            ImGui::NewFrame();
            SetPhonePageArea(_page, kBarHeight);
            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(kDisplaySize);
            ImGui::Begin("##Host", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus);
            if (_wanted == EditorLayoutKind::Desktop) {
                _dock->Draw(ImGui::GetID("PanelDock"), kDisplaySize);
            }
            ImGui::End();
            for (const UniquePtr<PageWindow>& panel : _panels) {
                panel->Draw();
            }
            ImGui::EndFrame();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        void ChooseLayout(EditorLayoutKind kind) {
            _wanted = kind;
            Settle();
        }

        /// Opens a panel the Phone table hides
        void OpenStringTable() {
            Settle();
            Panel(EditorPanelIds::kStringTable).open = true;
            Settle();
        }

        /// Opens two panels beside the Scene Editor, as a person does: both dock under the viewport, so moving Files away leaves the place they share
        void OpenFiles() {
            OpenStringTable();
            Panel(EditorPanelIds::kAssetBrowser).open = true;
            Settle();
        }

        [[nodiscard]] PageWindow& Panel(PoolString id) {
            return *static_cast<PageWindow*>(EditorPanelRegistry::GetInstance().Find(id));
        }

        [[nodiscard]] ImGuiWindow* WindowOf(PoolString id) {
            return ImGui::FindWindowByName(Panel(id).window.data());
        }

        /// Whether the window of @p id was submitted in the last frame
        [[nodiscard]] bool IsDrawn(PoolString id) {
            const ImGuiWindow* const window = WindowOf(id);
            return window != nullptr && window->LastFrameActive == ImGui::GetFrameCount();
        }

        /// The dock node the window of @p id is in, null when it floats or was never made
        [[nodiscard]] ImGuiDockNode* NodeOf(PoolString id) {
            const ImGuiWindow* const window = WindowOf(id);
            return window != nullptr ? window->DockNode : nullptr;
        }

        /// The user's drag of the window of @p moved onto the tabs of @p target
        void MoveWindowToNodeOf(PoolString moved, PoolString target) {
            const ImGuiDockNode* const node = NodeOf(target);
            ASSERT_NE(node, nullptr);
            ImGui::DockBuilderDockWindow(Panel(moved).window.data(), node->ID);
            Settle();
        }

        [[nodiscard]] String PanelsFile() const {
            return ReadFile(_directory / kPanelsFileName);
        }

        Path _directory;
        Path _ini;
        Vector<UniquePtr<PageWindow>> _panels;
        Optional<PanelDock> _dock;
        EditorLayoutKind _activeLayout = EditorLayoutKind::Desktop;
        EditorLayoutKind _wanted = EditorLayoutKind::Desktop;
        PoolString _page = kViewport;
    };

    TEST_F(PhoneWindowPlacementTest, TheDesktopLayoutIsLeftAlone) {
        OpenStringTable();
        ImGuiWindowFlags flags = ImGuiWindowFlags_None;
        EXPECT_TRUE(BeginPhonePage(kConsole, PhoneWindowRole::Page, flags));
        EXPECT_EQ(flags, ImGuiWindowFlags_None);
        EXPECT_NE(NodeOf(kSceneEditor), nullptr);
        EXPECT_TRUE(IsDrawn(kSceneEditor));
        EXPECT_TRUE(IsDrawn(kStringTable));
    }

    TEST_F(PhoneWindowPlacementTest, ADockedWindowIsUndockedFillsTheAreaUnderTheBarAndOnlyTheCurrentPageIsDrawn) {
        Settle();
        ASSERT_NE(NodeOf(kSceneEditor), nullptr);

        ChooseLayout(EditorLayoutKind::Phone);

        EXPECT_TRUE(IsDrawn(kViewport));
        const ImGuiWindow* const viewport = WindowOf(kViewport);
        EXPECT_EQ(viewport->DockNode, nullptr) << "the window was docked by the layout";
        EXPECT_FALSE(viewport->DockIsActive);
        EXPECT_EQ(viewport->Pos.x, 0.0f);
        EXPECT_EQ(viewport->Pos.y, kBarHeight);
        EXPECT_EQ(viewport->Size.x, kDisplaySize.x);
        EXPECT_EQ(viewport->Size.y, kDisplaySize.y - kBarHeight);
        EXPECT_TRUE(viewport->Flags & ImGuiWindowFlags_NoTitleBar);
        EXPECT_FALSE(IsDrawn(kSceneEditor)) << "not the current page";
        EXPECT_FALSE(IsDrawn(kAssetBrowser));
        EXPECT_TRUE(Panel(kSceneEditor).open) << "a page that is not drawn stays open";
    }

    TEST_F(PhoneWindowPlacementTest, TheStoredLayoutIsWhatDesktopLeftAndStaysWhilePhoneLasts) {
        Settle();
        EXPECT_TRUE(_dock->GetDesktopLayout().empty()) << "nothing is kept while the layout is on screen";

        ChooseLayout(EditorLayoutKind::Phone);
        const String stored(_dock->GetDesktopLayout());
        ASSERT_FALSE(stored.empty());
        EXPECT_TRUE(LooksLikeLayoutText(StringView(stored)));

        _page = kSceneEditor;
        Settle();
        EXPECT_EQ(String(_dock->GetDesktopLayout()), stored);
    }

    TEST_F(PhoneWindowPlacementTest, ThePanelsTheTableHidesAreNotDrawnWhateverThePage) {
        OpenStringTable();
        ASSERT_TRUE(Panel(kStringTable).open);
        _page = kStringTable;

        ChooseLayout(EditorLayoutKind::Phone);

        EXPECT_FALSE(IsDrawn(kStringTable));
        EXPECT_TRUE(Panel(kStringTable).open);
    }

    TEST_F(PhoneWindowPlacementTest, AnotherPageIsDrawnWhenItBecomesTheCurrentOne) {
        Settle();
        ChooseLayout(EditorLayoutKind::Phone);

        _page = kSceneEditor;
        Settle();

        EXPECT_TRUE(IsDrawn(kSceneEditor));
        EXPECT_FALSE(IsDrawn(kViewport));
        EXPECT_EQ(WindowOf(kSceneEditor)->DockNode, nullptr);
        EXPECT_EQ(WindowOf(kSceneEditor)->Pos.y, kBarHeight);
    }

    TEST_F(PhoneWindowPlacementTest, BackToDesktopTheWindowsAreDockedAgainByTheLayoutThatWasStored) {
        OpenFiles();
        MoveWindowToNodeOf(kAssetBrowser, kViewport);
        ASSERT_EQ(NodeOf(kAssetBrowser), NodeOf(kViewport));
        ASSERT_NE(NodeOf(kViewport), NodeOf(kSceneEditor));

        ChooseLayout(EditorLayoutKind::Phone);
        _page = kAssetBrowser;
        Settle();
        EXPECT_EQ(NodeOf(kAssetBrowser), nullptr);
        _page = kSceneEditor;
        Settle();
        ChooseLayout(EditorLayoutKind::Desktop);

        EXPECT_NE(NodeOf(kViewport), nullptr);
        EXPECT_EQ(NodeOf(kAssetBrowser), NodeOf(kViewport)) << "the user's arrangement came back, not the ready one";
        EXPECT_NE(NodeOf(kViewport), NodeOf(kSceneEditor));
        EXPECT_TRUE(IsDrawn(kSceneEditor));
        EXPECT_TRUE(IsDrawn(kViewport));
        EXPECT_FALSE(WindowOf(kSceneEditor)->Flags & ImGuiWindowFlags_NoTitleBar);
    }

    TEST_F(PhoneWindowPlacementTest, PanelsOpenedOrClosedInPhoneAreNotCarriedBackToDesktop) {
        OpenFiles();
        ASSERT_FALSE(Panel(kConsole).open);
        ASSERT_TRUE(Panel(kAssetBrowser).open);

        ChooseLayout(EditorLayoutKind::Phone);
        Panel(kConsole).open = true;
        Panel(kAssetBrowser).open = false;
        Settle();
        ChooseLayout(EditorLayoutKind::Desktop);

        EXPECT_FALSE(Panel(kConsole).open);
        EXPECT_TRUE(Panel(kAssetBrowser).open);
    }

    TEST_F(PhoneWindowPlacementTest, PhoneStoresNothingOfTheScreenSoTheDesktopLayoutStaysInTheFileAndInImGui) {
        OpenStringTable();
        MoveWindowToNodeOf(kStringTable, kViewport);
        ChooseLayout(EditorLayoutKind::Phone);
        const String stored = PanelsFile();
        ASSERT_FALSE(stored.empty());

        Panel(kConsole).open = true;
        Panel(kSceneEditor).open = false;
        _page = kConsole;
        Settle();
        EXPECT_EQ(PanelsFile(), stored) << "no open flag and no place of the Phone screen";
        EXPECT_NE(IniText().find("[Docking][Data]"), String::npos) << "ImGui still has the dock tree the imgui.ini holds";

        _dock->Shutdown();
        EXPECT_EQ(PanelsFile(), stored) << "not at the end of a run in Phone either";
    }

    TEST_F(PhoneWindowPlacementTest, AStartInPhoneWritesNoDockTreeAndDesktopThenStartsWithTheStartLayout) {
        EndRun();
        RemoveDirectory(_directory);
        MakeEmptyDirectory(_directory);
        StartRun(false);
        _wanted = EditorLayoutKind::Phone;
        Settle();

        EXPECT_EQ(IniText().find("DockNode"), String::npos) << "no dock space was ever made";
        _dock->Shutdown();
        EXPECT_FALSE(GetFileInfo(_directory / kPanelsFileName));

        ChooseLayout(EditorLayoutKind::Desktop);
        ASSERT_NE(NodeOf(kViewport), nullptr);
        EXPECT_TRUE(NodeOf(kViewport)->IsCentralNode());
        EXPECT_FALSE(Panel(kSceneEditor).open) << "a first start shows no panel";
    }

    TEST_F(PhoneWindowPlacementTest, AWorkspaceChosenInPhoneIsShownWhenDesktopComesBack) {
        Settle();
        ChooseLayout(EditorLayoutKind::Phone);

        _dock->ApplyPreset(EditorWorkspace::Profiling);
        Settle();
        EXPECT_FALSE(Panel(kProfiler).open) << "nothing of a workspace is put on screen in Phone";

        ChooseLayout(EditorLayoutKind::Desktop);
        EXPECT_EQ(_dock->GetShownWorkspace(), WorkspaceId(EditorWorkspace::Profiling));
        EXPECT_TRUE(Panel(kProfiler).open);
        EXPECT_NE(NodeOf(kProfiler), nullptr);
        EXPECT_FALSE(Panel(kStringTable).open);
    }

    TEST_F(PhoneWindowPlacementTest, ImGuiWritesNoImguiIniWhilePhoneLastsAndTheDesktopTreeIsInItAgainAfterwards) {
        OpenFiles();
        MoveWindowToNodeOf(kAssetBrowser, kViewport);
        // ImGui writes no file for a change of the selected tab alone, which follows the move
        ImGui::MarkIniSettingsDirty();
        Settle();
        const String desktop = ReadFile(_ini);
        const size_t tree = desktop.find("[Docking][Data]");
        ASSERT_NE(tree, String::npos) << "ImGui writes imgui.ini by itself in the Desktop layout";

        ChooseLayout(EditorLayoutKind::Phone);
        EXPECT_EQ(ImGui::GetIO().IniFilename, nullptr);
        _page = kSceneEditor;
        Settle();
        _page = kConsole;
        Panel(kConsole).open = true;
        Settle();
        EXPECT_EQ(ReadFile(_ini), desktop) << "the pages left their nodes, which merged in ImGui: that is not what the file holds";

        ChooseLayout(EditorLayoutKind::Desktop);
        Settle();
        EXPECT_EQ(ImGui::GetIO().IniFilename, _ini.CStr());
        const String back = ReadFile(_ini);
        ASSERT_NE(back.find("[Docking][Data]"), String::npos);
        EXPECT_EQ(back.substr(back.find("[Docking][Data]")), desktop.substr(tree)) << "the same dock tree, written again";
    }

    TEST_F(PhoneWindowPlacementTest, AFloatingWindowFillsTheAreaToo) {
        ChooseLayout(EditorLayoutKind::Phone);
        ImGui::GetIO().DeltaTime = kFrameSeconds;
        ImGui::NewFrame();
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoDocking;
        ASSERT_TRUE(BeginPhonePage("Preferences"_intern, PhoneWindowRole::Floating, flags));
        ImGui::Begin("Preferences###Preferences", nullptr, flags);
        const ImGuiWindow* const window = ImGui::GetCurrentWindow();
        EXPECT_EQ(window->Pos.y, kBarHeight);
        EXPECT_EQ(window->Size.x, kDisplaySize.x);
        EXPECT_FALSE(window->Flags & ImGuiWindowFlags_NoTitleBar) << "it keeps its close button";
        EXPECT_TRUE(window->Flags & ImGuiWindowFlags_NoResize);
        ImGui::End();
        ImGui::EndFrame();
    }

    /// The asset widget, which draws the windows of the panel assets, in the Phone layout
    class PhoneAssetPanelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CountingPanelModel::Reset();
            _activeLayout = GetActiveEditorLayout();
            _dir = TestTempDirectory("PhoneAssetPanel");
            MakeEmptyDirectory(_dir);
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = kDisplaySize;
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
            SetActiveEditorLayout(EditorLayoutKind::Phone);
        }

        void TearDown() override {
            _widget.Reset();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            SetActiveEditorLayout(_activeLayout);
            ClearPhonePageArea();
            RemoveDirectory(_dir);
        }

        void Start(StringView id, StringView windowKind) {
            WriteFile(_dir / "PhoneProbePanel.xml", Format(kProbeAsset, id, windowKind));
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(kConfigName);
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            Settle();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = kFrameSeconds;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::EndFrame();
        }

        void Settle() {
            for (int i = 0; i < kSettleFrames; ++i) {
                Frame();
            }
        }

        /// The window of the asset, null before it was ever drawn
        static ImGuiWindow* Window() {
            return ImGui::FindWindowByName(kPageWindowName);
        }

        static bool IsDrawn() {
            const ImGuiWindow* const window = Window();
            return window != nullptr && window->LastFrameActive == ImGui::GetFrameCount();
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        EditorLayoutKind _activeLayout = EditorLayoutKind::Desktop;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(PhoneAssetPanelTest, AnAssetThatIsNotTheCurrentPageDrawsNothingButItsModelUpdatesAndItStaysOpen) {
        SetPhonePageArea("Another"_intern, kBarHeight);
        ASSERT_NO_FATAL_FAILURE(Start("Probe", "Docked"));
        const int updates = CountingPanelModel::updates;

        Settle();

        EXPECT_FALSE(IsDrawn());
        EXPECT_EQ(CountingPanelModel::updates, updates + kSettleFrames) << "the model of a page that is not shown goes on, like that of a collapsed window";
        EXPECT_TRUE(EditorPanelRegistry::GetInstance().Find("Probe"_intern)->IsOpen());
    }

    TEST_F(PhoneAssetPanelTest, TheCurrentPageFillsTheAreaUnderTheBarWithNoTitleBar) {
        SetPhonePageArea("Probe"_intern, kBarHeight);
        ASSERT_NO_FATAL_FAILURE(Start("Probe", "Docked"));

        ASSERT_TRUE(IsDrawn());
        const ImGuiWindow* const window = Window();
        EXPECT_EQ(window->Pos.y, kBarHeight);
        EXPECT_EQ(window->Size.x, kDisplaySize.x);
        EXPECT_EQ(window->Size.y, kDisplaySize.y - kBarHeight);
        EXPECT_TRUE(window->Flags & ImGuiWindowFlags_NoTitleBar);
        EXPECT_EQ(window->DockNode, nullptr);
    }

    TEST_F(PhoneAssetPanelTest, AFloatingAssetIsDrawnWhateverThePageAndKeepsItsTitleBar) {
        SetPhonePageArea("Another"_intern, kBarHeight);
        ASSERT_NO_FATAL_FAILURE(Start("Probe", "Floating"));

        ASSERT_TRUE(IsDrawn());
        const ImGuiWindow* const window = Window();
        EXPECT_EQ(window->Pos.y, kBarHeight);
        EXPECT_EQ(window->Size.y, kDisplaySize.y - kBarHeight);
        EXPECT_FALSE(window->Flags & ImGuiWindowFlags_NoTitleBar);
    }

    TEST_F(PhoneAssetPanelTest, AnAssetTheTableHidesIsNeverDrawnEvenAsTheCurrentPage) {
        SetPhonePageArea("Generate"_intern, kBarHeight);
        ASSERT_NO_FATAL_FAILURE(Start("Generate", "Docked"));
        const int updates = CountingPanelModel::updates;

        Settle();

        EXPECT_FALSE(IsDrawn());
        EXPECT_GT(CountingPanelModel::updates, updates);
    }

    TEST_F(PhoneAssetPanelTest, TheDesktopLayoutDrawsTheSameAssetWhateverThePage) {
        SetActiveEditorLayout(EditorLayoutKind::Desktop);
        SetPhonePageArea("Another"_intern, kBarHeight);
        ASSERT_NO_FATAL_FAILURE(Start("Probe", "Docked"));

        EXPECT_TRUE(IsDrawn());
        EXPECT_FALSE(Window()->Flags & ImGuiWindowFlags_NoTitleBar);
    }

}  // namespace BECore::Tests
