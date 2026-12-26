#include <BECore/Config/ConfigManager.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/TestAppDocument.h>
#include <BECore/WorkspaceEntries.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AppDocuments/AppDocumentPanelsWidget.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/AppDocuments/AppDocumentsModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/PanelShell/PanelDock.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr const char* kPanelName = "Number###NumberPanel";
        constexpr const char* kOtherName = "Other";
        constexpr const char* kSecondName = "Second###SecondPanel";

        constexpr const char* kPanelAsset = R"(<PanelAsset id="NumberPanel" title="Number" width="300" height="200">
  <elements>
    <element type="PanelButton" id="add" text="Add two" command="number.add" argument="2"/>
    <element type="PanelButton" id="close" text="Put it away" command="document.close"/>
  </elements>
</PanelAsset>)";

        constexpr const char* kSecondAsset = R"(<PanelAsset id="SecondPanel" title="Second" width="300" height="200">
  <elements>
    <element type="PanelButton" id="add" text="Add one" command="number.add" argument="1"/>
  </elements>
</PanelAsset>)";

        constexpr const char* kPaletteAsset = R"(<PanelAsset id="NumberPalette" title="Palette" window="Floating" width="300" height="200">
  <elements>
    <element type="PanelButton" id="add" text="Add one" command="number.add" argument="1"/>
  </elements>
</PanelAsset>)";

        /// What the hidden `Dialogs` host of the Documents dialog does with a command
        class DocumentCommands : public SubscriptionHolder {
        public:
            DocumentCommands() {
                _model->Initialize();
                Subscribe<EditorCommandEvent, &DocumentCommands::OnCommand>(this);
            }

        private:
            void OnCommand(const EditorCommandEvent& event) {
                _model->RunCommand(event.commandId.ToStringView(), StringView(event.argument));
            }

            IntrusivePtr<AppDocumentsModel> _model = New<AppDocumentsModel>();
        };

        /// A host that answers where a document's panel is placed and stands as the layout widget does, from its dock
        class PlacingHost : public ProbeEditorLayoutHost {
        public:
            PlacingHost(const Path& folder, const PanelDock& dock) : ProbeEditorLayoutHost(folder), _dock(dock) {}

            [[nodiscard]] Optional<bool> FindPlacedPanelOpen(PoolString panel) const override {
                return _dock.FindPlacedPanelOpen(panel);
            }

            [[nodiscard]] Optional<PanelPlace> FindPanelColumn(PoolString panel) const override {
                return _dock.FindPanelColumn(panel);
            }

        private:
            const PanelDock& _dock;
        };

        class AppDocumentPanelsTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _dir = TestTempDirectory("document_panels");
                MakeEmptyDirectory(_dir);
                WriteFile(_dir / "NumberPanel.xml", kPanelAsset);
                WriteFile(_dir / "NumberPalette.xml", kPaletteAsset);
                WriteFile(_dir / "SecondPanel.xml", kSecondAsset);
                ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
                _configs.Initialize();

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                _fonts = LoadImGuiFonts(io, _buffers);
                SetActiveImGuiFonts(_fonts);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
                _index.Arm(*ImGui::GetCurrentContext());

                IntrusivePtr<TestAppDocument> document = New<TestAppDocument>("number"_intern);
                _document = document.Get();
                _document->files[String("first")] = 1;
                _document->panels.push_back("NumberPanel");
                ASSERT_TRUE(AppDocuments::GetInstance().Add(std::move(document)));
                _commands = MakeUnique<DocumentCommands>();

                _widget = New<AppDocumentPanelsWidget>();
                _widget->SetConfigManager(_configs);
                const UniquePtr<IDeserializer> deserializer = _configs.CreateDeserializer("NumberPanel"_intern);
                ASSERT_TRUE(deserializer);
                ASSERT_TRUE(_widget->Initialize(*deserializer));
            }

            void TearDown() override {
                SetActiveEditorLayout(_layoutBefore);
                _hostHandle.Reset();
                _host.reset();
                _placingHost.reset();
                _dock.reset();
                _widget.Reset();
                _commands.reset();
                AppDocuments::DestroyInstance();
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
                RemoveDirectory(_dir);
            }

            void Open() {
                ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(*_document, "first"));
                Settle();
                ASSERT_EQ(_widget->GetPanels().size(), _document->panels.size());
            }

            /// The editor of an app whose workspace `Lab` docks the document's panel on the left and whose `Bench` does not dock it. `Pair` puts two panels on
            /// the left, `Front` two under the viewport with the first in front
            void StartPlacing(WorkspaceId firstStart) {
                WorkspaceCatalog catalog;
                catalog.Add(MakeWorkspaceEntry("Lab", {{"NumberPanel", "Left"}}));
                catalog.Add(MakeWorkspaceEntry("Bench", {}));
                catalog.Add(MakeWorkspaceEntry("Pair", {{"NumberPanel", "Left"}, {"SecondPanel", "Left"}}));
                catalog.Add(MakeWorkspaceEntry("Front", {{"NumberPanel", "CenterBottom", {}, true}, {"SecondPanel", "CenterBottom"}}));
                const PoolString documentPanels[] = {"NumberPanel"_intern, "NumberPalette"_intern, "SecondPanel"_intern};
                catalog.SetDocumentPanels(documentPanels);
                _dock.emplace(_dir, std::move(catalog), firstStart);
                _placingHost.emplace(_dir, *_dock);
                _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*_placingHost);
                Settle();
            }

            /// The editor's end and its next start over the same folder
            void Restart(WorkspaceId firstStart) {
                ASSERT_NO_FATAL_FAILURE(Close());
                _dock->Shutdown();
                _hostHandle.Reset();
                _placingHost.reset();
                _dock.reset();
                ImGui::DockContextClearNodes(ImGui::GetCurrentContext(), 0, true);
                StartPlacing(firstStart);
            }

            void OpenPair() {
                _document->panels.push_back("SecondPanel");
                StartPlacing(WorkspaceId("Pair"_intern));
                ASSERT_NO_FATAL_FAILURE(Open());
            }

            [[nodiscard]] bool IsOpen(size_t panel) const {
                return _widget->GetPanels()[panel]->IsOpen();
            }

            void ShowPanels() {
                EditorCommandEvent::Emit(EditorCommandIds::kDocumentShowPanels);
                Settle();
            }

            void SwitchTo(WorkspaceId workspace) {
                _dock->ApplyPreset(workspace);
                Settle();
            }

            void Close() {
                ASSERT_TRUE(AppDocuments::GetInstance().RequestClose());
                Settle();
                ASSERT_TRUE(_widget->GetPanels().empty());
            }

            /// Whether the document's panel is on screen in a column at the left edge of the dock space
            [[nodiscard]] bool IsDockedLeft() const {
                const ImGuiWindow* const window = ImGui::FindWindowByName(kPanelName);
                const ImGuiDockNode* const dockspace = ImGui::DockBuilderGetNode(_dockspace);
                return window != nullptr && window->WasActive && window->DockNode != nullptr && dockspace != nullptr && window->DockNode->Pos.x == dockspace->Pos.x &&
                       window->DockNode->Size.x < dockspace->Size.x;
            }

            /// The Phone layout on its Scene Editor page, as the layout widget would have left it
            PhoneLayoutModel& EnterPhoneLayout() {
                SetActiveEditorLayout(EditorLayoutKind::Phone);
                _host.emplace(_dir);
                _hostHandle = EditorLayoutHostRegistry::GetInstance().Register(*_host);
                const PoolString open[] = {EditorPanelIds::kViewport, EditorPanelIds::kSceneEditor};
                _host->phonePages.SetOpenPanels(open);
                _host->phonePages.Open(EditorPanelIds::kSceneEditor);
                return _host->phonePages;
            }

            /// The order of the editor's frame: the dock of the layout widget, then this one
            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                if (_dock) {
                    _dock->ApplyPending();
                }
                ImGui::NewFrame();
                if (_dock) {
                    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                    ImGui::SetNextWindowSize(kDisplaySize);
                    ImGui::Begin("##Host", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus);
                    _dockspace = ImGui::GetID("PanelDock");
                    _dock->Draw(_dockspace, kDisplaySize);
                    ImGui::End();
                }
                ImGui::SetNextWindowPos(ImVec2(900.0f, 500.0f), ImGuiCond_FirstUseEver);
                ImGui::Begin(kOtherName);
                ImGui::End();
                _widget->Update();
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            void Click(StringView text) {
                const ImGuiItemRecord* found = nullptr;
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label.data(), item.label.size()).find(text) != StringView::npos) {
                        found = &item;
                    }
                }
                ASSERT_NE(found, nullptr) << String(text).c_str();
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(found->CenterX(), found->CenterY());
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                Frame();
                Settle();
            }

            static bool IsShown() {
                const ImGuiWindow* const window = ImGui::FindWindowByName(kPanelName);
                return window != nullptr && window->WasActive;
            }

            AssetPanelWidget& Panel() {
                return *_widget->GetPanels()[0];
            }

            Path _dir;
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            TestAppDocument* _document = nullptr;
            UniquePtr<DocumentCommands> _commands;
            IntrusivePtr<AppDocumentPanelsWidget> _widget;
            Optional<PanelDock> _dock;
            ImGuiID _dockspace = 0;
            Optional<PlacingHost> _placingHost;
            Optional<ProbeEditorLayoutHost> _host;
            EditorLayoutHostHandle _hostHandle;
            EditorLayoutKind _layoutBefore = GetActiveEditorLayout();
        };

    }  // namespace

    TEST_F(AppDocumentPanelsTest, AnOpenDocumentShowsItsPanelWithNoBannerWhileNoAppRunsAndItsButtonRunsTheCommand) {
        Settle();
        EXPECT_TRUE(_widget->GetPanels().empty());
        ASSERT_NO_FATAL_FAILURE(Open());

        EXPECT_TRUE(IsShown());
        EXPECT_TRUE(Panel().GetHolder().Issues().empty()) << "number.add is a command while the scenes are edited";
        ASSERT_NO_FATAL_FAILURE(Click("Add two"));

        EXPECT_EQ(_document->GetValue(), 3);
    }

    TEST_F(AppDocumentPanelsTest, ACloseClickedInThePanelTakesThePanelAway) {
        ASSERT_NO_FATAL_FAILURE(Open());

        ASSERT_NO_FATAL_FAILURE(Click("Put it away"));

        EXPECT_EQ(AppDocuments::GetInstance().GetActive(), nullptr);
        EXPECT_TRUE(_widget->GetPanels().empty());
        EXPECT_FALSE(IsShown());
        EXPECT_EQ(EditorPanelRegistry::GetInstance().Find("NumberPanel"_intern), nullptr);
    }

    TEST_F(AppDocumentPanelsTest, ShowPanelsOpensAgainWhatThePersonClosed) {
        ASSERT_NO_FATAL_FAILURE(Open());
        Panel().SetOpen(false);
        Settle();
        ASSERT_FALSE(IsShown());

        EditorCommandEvent::Emit(EditorCommandIds::kDocumentShowPanels);
        Settle();

        EXPECT_TRUE(IsShown());
    }

    TEST_F(AppDocumentPanelsTest, TheFocusArrivingAtThePanelMakesTheDocumentTheUndoTarget) {
        ASSERT_NO_FATAL_FAILURE(Open());
        ImGui::SetWindowFocus(kOtherName);
        Settle();
        EditorUndoRegistry::GetInstance().FocusScene();
        Settle();
        ASSERT_FALSE(EditorUndoRegistry::GetInstance().IsTarget(*_document));

        ImGui::SetWindowFocus(kPanelName);
        Settle();

        EXPECT_TRUE(EditorUndoRegistry::GetInstance().IsTarget(*_document));
    }

    TEST_F(AppDocumentPanelsTest, InThePhoneLayoutADocumentWithAToolOpensOnTheViewportAndItsPanelStaysAPage) {
        PhoneLayoutModel& pages = EnterPhoneLayout();
        _document->hasTool = true;

        ASSERT_NO_FATAL_FAILURE(Open());
        // What the layout widget lists in its next frame
        const PoolString open[] = {EditorPanelIds::kViewport, EditorPanelIds::kSceneEditor, "NumberPanel"_intern};
        pages.SetOpenPanels(open);

        EXPECT_EQ(pages.GetCurrent(), EditorPanelIds::kViewport);
        EXPECT_TRUE(Panel().IsOpen());
        EXPECT_TRUE(pages.Open("NumberPanel"_intern));
    }

    TEST_F(AppDocumentPanelsTest, InThePhoneLayoutAFloatingPanelOfADocumentWithAToolStartsClosedUntilShowPanels) {
        EnterPhoneLayout();
        _document->hasTool = true;
        _document->panels[0] = "NumberPalette";

        ASSERT_NO_FATAL_FAILURE(Open());
        EXPECT_FALSE(Panel().IsOpen());

        EditorCommandEvent::Emit(EditorCommandIds::kDocumentShowPanels);
        Settle();

        EXPECT_TRUE(Panel().IsOpen());
    }

    TEST_F(AppDocumentPanelsTest, InThePhoneLayoutADocumentWithoutAToolOpensItsFloatingPanelsAndLeavesThePage) {
        const PhoneLayoutModel& pages = EnterPhoneLayout();
        _document->panels[0] = "NumberPalette";

        ASSERT_NO_FATAL_FAILURE(Open());

        EXPECT_TRUE(Panel().IsOpen());
        EXPECT_EQ(pages.GetCurrent(), EditorPanelIds::kSceneEditor);
    }

    TEST_F(AppDocumentPanelsTest, ASwitchOfTheWorkspaceLeavesThePanelAsItIs) {
        _dock.emplace(_dir);
        Settle();
        ASSERT_NO_FATAL_FAILURE(Open());
        // Closed in one workspace and open again in another: a stored flag would close it on the way back
        Panel().SetOpen(false);
        Settle();
        _dock->ApplyPreset(EditorWorkspace::UI);
        Settle();
        Panel().SetOpen(true);
        Settle();

        _dock->ApplyPreset(EditorWorkspace::Scene);
        Settle();

        EXPECT_TRUE(Panel().IsOpen());
        ASSERT_NE(EditorPanelRegistry::GetInstance().Find("NumberPanel"_intern), nullptr) << "the Phone layout lists the pages from the registry";
    }

    TEST_F(AppDocumentPanelsTest, APanelAWorkspaceNamesDocksInItsSlotWhenTheDocumentOpens) {
        StartPlacing(WorkspaceId("Lab"_intern));
        ASSERT_NO_FATAL_FAILURE(Open());

        EXPECT_TRUE(IsDockedLeft());
    }

    TEST_F(AppDocumentPanelsTest, TheCloseOfANamedPanelOutlivesItsDocument) {
        StartPlacing(WorkspaceId("Lab"_intern));
        ASSERT_NO_FATAL_FAILURE(Open());
        Panel().SetOpen(false);
        Settle();

        ASSERT_NO_FATAL_FAILURE(Close());
        ASSERT_NO_FATAL_FAILURE(Open());

        EXPECT_FALSE(Panel().IsOpen());
        EditorCommandEvent::Emit(EditorCommandIds::kDocumentShowPanels);
        Settle();
        EXPECT_TRUE(IsDockedLeft());
    }

    TEST_F(AppDocumentPanelsTest, ASwitchAwayAndBackKeepsTheNamedPanelInItsPlace) {
        StartPlacing(WorkspaceId("Lab"_intern));
        ASSERT_NO_FATAL_FAILURE(Open());

        SwitchTo(EditorWorkspace::Scene);
        SwitchTo(WorkspaceId("Lab"_intern));

        EXPECT_TRUE(IsDockedLeft());
    }

    TEST_F(AppDocumentPanelsTest, AWorkspaceLeftBeforeTheDocumentOpenedStillShowsThePanelItDocks) {
        StartPlacing(WorkspaceId("Lab"_intern));
        SwitchTo(EditorWorkspace::Scene);
        ASSERT_NO_FATAL_FAILURE(Open());
        Panel().SetOpen(false);
        Settle();

        SwitchTo(WorkspaceId("Lab"_intern));

        EXPECT_TRUE(IsDockedLeft()) << "the flag of the Scene workspace is not Lab's";
    }

    TEST_F(AppDocumentPanelsTest, AnEnginesWorkspaceLeavesANamedPanelAsItIsAndAnAppsThatDoesNotDockItClosesIt) {
        StartPlacing(EditorWorkspace::Scene);
        ASSERT_NO_FATAL_FAILURE(Open());
        EXPECT_TRUE(Panel().IsOpen());
        SwitchTo(EditorWorkspace::UI);
        EXPECT_TRUE(Panel().IsOpen());

        ASSERT_NO_FATAL_FAILURE(Close());
        SwitchTo(WorkspaceId("Bench"_intern));
        ASSERT_NO_FATAL_FAILURE(Open());

        EXPECT_FALSE(Panel().IsOpen());
        // A paged layout shows one panel at a time, so nothing of the desktop's flags keeps a page away
        _dock->SetPaged(true);
        EXPECT_EQ(_dock->FindPlacedPanelOpen("NumberPanel"_intern), Optional<bool>(true));
    }

    TEST_F(AppDocumentPanelsTest, AnEnginesWorkspaceWithNothingStoredForThePanelShowsWhatAnAppsWorkspaceClosed) {
        StartPlacing(WorkspaceId("Lab"_intern));
        ASSERT_NO_FATAL_FAILURE(Open());
        SwitchTo(WorkspaceId("Bench"_intern));
        EXPECT_FALSE(Panel().IsOpen());

        SwitchTo(EditorWorkspace::Scene);

        EXPECT_TRUE(Panel().IsOpen()) << "Scene took the flag of Bench";
    }

    TEST_F(AppDocumentPanelsTest, ADocumentsPanelNoWorkspaceNamesOpensWithItsDocumentAsBefore) {
        _document->panels[0] = "NumberPalette";
        StartPlacing(WorkspaceId("Lab"_intern));
        ASSERT_NO_FATAL_FAILURE(Open());
        EXPECT_FALSE(Panel().IsKeptByWorkspaces());
        Panel().SetOpen(false);
        Settle();

        ASSERT_NO_FATAL_FAILURE(Close());
        ASSERT_NO_FATAL_FAILURE(Open());

        EXPECT_TRUE(Panel().IsOpen());
    }

    TEST_F(AppDocumentPanelsTest, OfTwoPanelsOfTheLeftColumnOneOpensAndTheOtherKeepsATab) {
        ASSERT_NO_FATAL_FAILURE(OpenPair());

        EXPECT_TRUE(IsDockedLeft());
        EXPECT_FALSE(IsOpen(1));
        const Span<const PoolString> rail = _dock->GetModel().GetRail();
        EXPECT_NE(eastl::find(rail.begin(), rail.end(), PoolString("SecondPanel"_intern)), rail.end()) << "its tab is how it is reached";
    }

    TEST_F(AppDocumentPanelsTest, ShowPanelsLeavesThePanelThatStandsInTheColumnAndOpensTheFirstAtAnEmptyOne) {
        ASSERT_NO_FATAL_FAILURE(OpenPair());
        _dock->Press("SecondPanel"_intern);
        Settle();
        ASSERT_TRUE(IsOpen(1));
        ASSERT_FALSE(IsOpen(0));

        ShowPanels();

        EXPECT_TRUE(IsOpen(1));
        EXPECT_FALSE(IsOpen(0));

        _widget->GetPanels()[1]->SetOpen(false);
        Settle();
        ShowPanels();

        EXPECT_TRUE(IsOpen(0));
        EXPECT_FALSE(IsOpen(1));
    }

    TEST_F(AppDocumentPanelsTest, AfterARestartTheColumnHoldsThePanelThePersonLeftThere) {
        ASSERT_NO_FATAL_FAILURE(OpenPair());
        _dock->Press("SecondPanel"_intern);
        Settle();

        ASSERT_NO_FATAL_FAILURE(Restart(WorkspaceId("Pair"_intern)));
        ASSERT_NO_FATAL_FAILURE(Open());

        EXPECT_FALSE(IsOpen(0));
        EXPECT_TRUE(IsOpen(1));
        const ImGuiWindow* const second = ImGui::FindWindowByName(kSecondName);
        ASSERT_NE(second, nullptr);
        ASSERT_NE(second->DockNode, nullptr);
        EXPECT_EQ(second->DockNode->Pos.x, ImGui::DockBuilderGetNode(_dockspace)->Pos.x);
    }

    TEST_F(AppDocumentPanelsTest, AWorkspacesFrontPanelGetsItsTabWhenTheDocumentOpens) {
        _document->panels.push_back("SecondPanel");
        StartPlacing(WorkspaceId("Front"_intern));
        ASSERT_NO_FATAL_FAILURE(Open());

        const ImGuiWindow* const first = ImGui::FindWindowByName(kPanelName);
        ASSERT_NE(first, nullptr);
        ASSERT_NE(first->DockNode, nullptr);
        EXPECT_EQ(first->DockNode->VisibleWindow, first) << "the second one is drawn later and would take the tab";
    }

    TEST_F(AppDocumentPanelsTest, AFloatingPanelOfADocumentCanBeNamedByAWorkspaceToo) {
        _document->panels.push_back("NumberPalette");

        const Vector<PoolString> ids = FindDocumentPanelIds(_configs);

        EXPECT_NE(eastl::find(ids.begin(), ids.end(), PoolString("NumberPanel"_intern)), ids.end());
        EXPECT_NE(eastl::find(ids.begin(), ids.end(), PoolString("NumberPalette"_intern)), ids.end());
    }

}  // namespace BECore::Tests
