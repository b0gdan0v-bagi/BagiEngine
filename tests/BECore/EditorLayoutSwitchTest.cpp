#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/ScopedEditorVariable.h>
#include <BECore/TestAppDocument.h>
#include <BECore/Widgets/PanelAssets/PanelBindingReader.h>
#include <BECore/Widgets/PanelAssets/PanelCondition.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/RenderEvents.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorChatWindows.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/LayoutStore.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        /// The addresses RecordPage got: the widget's opener is a plain function, so no test reaches the person's browser
        Vector<String>& OpenedPages() {
            static Vector<String> pages;
            return pages;
        }

        String RecordPage(StringView url) {
            OpenedPages().emplace_back(url.data(), url.size());
            return {};
        }

        /// A docked panel that is only a flag, registered as the editor's panels are
        class FlagPanel : public IEditorPanel {
        public:
            FlagPanel(PoolString id, bool open) : _open(open), _handle(EditorPanelRegistry::GetInstance().Register(id, *this)) {
                // The viewport is the middle of the editor, no panel of the catalogue
                if (id != EditorPanelIds::kViewport) {
                    const String name(id.ToStringView());
                    _listed = PanelCatalog::GetInstance().Register({id, name, name, {}, {}, PanelPlace::Bottom, 0, this});
                }
            }

            [[nodiscard]] bool IsOpen() const override {
                return _open;
            }
            void SetOpen(bool open) override {
                _open = open;
            }

        private:
            bool _open;
            EditorPanelHandle _handle;
            PanelCatalogHandle _listed;
        };

        /// The bool of the global panel source `layout`, read as an asset's `visible` reads it; false when it cannot be read
        bool SourceSays(StringView term) {
            const auto parsed = ParsePanelCondition(term);
            PanelBindingReader reader;
            String scratch;
            return parsed && EvaluatePanelCondition(reader, PanelDataSources::GetInstance(), *parsed, false, scratch);
        }

    }  // namespace

    /// The real layout widget over a folder of its own in an ImGui context with no backend: the layout commands and the stored choice, with no second widget made
    class EditorLayoutSwitchTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("EditorLayoutSwitch");
            MakeEmptyDirectory(_directory);
            _variable.emplace();
            ScopedEditorVariable::Set(_directory.CStr());
            _defaultLayout = DefaultEditorLayout();
            // The status bar shows the name of the active scene
            EngineEnvironment::UseSceneManager(New<SceneManager>());
        }

        void TearDown() override {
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
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            // What ImGuiWidget does before its NewFrame: a change of layout is put in force there
            RenderEvents::ImGuiNewFrameEvent::Emit();
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Render();
        }

        /// Whether the window of the docked panel @p id is drawn in a frame of the widget: what BeginPhonePage says in the frame after its Update
        bool IsDrawnAsPage(PoolString id) {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            RenderEvents::ImGuiNewFrameEvent::Emit();
            ImGui::NewFrame();
            _widget->Update();
            ImGuiWindowFlags flags = ImGuiWindowFlags_None;
            const bool drawn = BeginPhonePage(id, PhoneWindowRole::Page, flags);
            if (drawn) {
                ImGui::Begin("##Probe", nullptr, flags);
                ImGui::End();
            }
            ImGui::Render();
            return drawn;
        }

        /// Whether the host window submitted its dock space in the last frame (ImGui keeps the node of one that is no longer submitted)
        static bool HasDockSpace() {
            ImGuiWindow* const host = ImGui::FindWindowByName("##EditorRoot");
            const ImGuiDockNode* const node = host != nullptr ? ImGui::DockBuilderGetNode(host->GetID("PanelDock")) : nullptr;
            return node != nullptr && node->LastFrameActive == ImGui::GetFrameCount();
        }

        /// Whether the toolbar of the Desktop layout, a child of the host window, was drawn in the last frame
        static bool HasToolbar() {
            for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
                if (window->Name != nullptr && std::strstr(window->Name, "MainToolbar") != nullptr && window->LastFrameActive == ImGui::GetFrameCount()) {
                    return true;
                }
            }
            return false;
        }

        [[nodiscard]] EditorLayoutChoice StoredChoice() const {
            EditorSettings settings(_directory);
            settings.Load();
            return settings.GetPreferences().layout;
        }

        Path _directory;
        Optional<ScopedEditorVariable> _variable;
        EditorLayoutKind _defaultLayout = EditorLayoutKind::Desktop;
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        IntrusivePtr<EditorLayoutWidget> _widget;
    };

    TEST_F(EditorLayoutSwitchTest, GetTheEditorOpensThePlainEditorsPageOnceAndOnlyWhereItIsOffered) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedProjectTemplates templates(false);
        OpenedPages().clear();
        Start();
        _widget->SetUrlOpener(&RecordPage);
        Frame();

        {
            const ScopedSealedPackage sealed(false);
            EditorCommandEvent::Emit(EditorCommandIds::kHelpGetEditor);
            Frame();
            EXPECT_TRUE(OpenedPages().empty());
        }

        const ScopedSealedPackage sealed(true);
        EditorCommandEvent::Emit(EditorCommandIds::kHelpGetEditor);
        Frame();
        Frame();
        ASSERT_EQ(OpenedPages().size(), 1u);
        EXPECT_EQ(StringView(OpenedPages().front()), kPlainEditorPageUrl);
    }

    TEST_F(EditorLayoutSwitchTest, TheStoredChoiceIsInForceAtTheFirstFrame) {
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"phone"})");
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();

        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
    }

    TEST_F(EditorLayoutSwitchTest, AnAutoChoiceFollowsTheDefaultOfTheBuild) {
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
    }

    TEST_F(EditorLayoutSwitchTest, ALayoutCommandIsStoredAndInForceInTheNextFrameOfTheSameWidget) {
        SetDefaultEditorLayout(EditorLayoutKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutPhone);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
        EXPECT_EQ(_widget->GetSettings()->GetPreferences().layout, EditorLayoutChoice::Phone);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Phone) << "the choice is kept in the preferences file";

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutDesktop);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Desktop);

        // Auto goes back to what the build says, whatever was chosen before
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutAuto);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
        EXPECT_EQ(StoredChoice(), EditorLayoutChoice::Auto);
    }

    TEST_F(EditorLayoutSwitchTest, AnOldChatChoiceInThePreferencesGivesTheBuildsLayoutWithNoWorkspaceAppliedAndALayoutChoiceAfterItWorks) {
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"chat"})");
        SetDefaultEditorLayout(EditorLayoutKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);
        EXPECT_EQ(_widget->GetSettings()->GetPreferences().layout, EditorLayoutChoice::Auto);
        EXPECT_EQ(_widget->GetActiveWorkspace(), Optional<WorkspaceId>(WorkspaceId(PoolString()))) << "no workspace was applied";
        const String saved = ReadFile(_directory / kPreferencesFileName);
        EXPECT_EQ(saved.find("chat"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("auto"), String::npos) << saved.c_str();

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutPhone);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutDesktop);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Desktop);
        EXPECT_TRUE(HasDockSpace());
        EXPECT_TRUE(HasToolbar());
    }

    TEST_F(EditorLayoutSwitchTest, AFirstStartOpensTheWorkspaceOfTheProductsEditorConfigWithItsPanels) {
        const Path product = TestTempDirectory("EditorLayoutSwitchProduct");
        MakeEmptyDirectory(product);
        WriteFile(product / "EditorConfig.xml", R"(<?xml version="1.0"?><root workspace="Agents" />)");
        FlagPanel todo(EditorPanelIds::kTodo, false);
        FlagPanel console(EditorPanelIds::kConsole, true);
        {
            const ScopedShippedConfig config(product);
            ASSERT_NO_FATAL_FAILURE(Start());
        }
        RemoveDirectory(product);
        Frame();

        EXPECT_EQ(_widget->GetActiveWorkspace().value_or(EditorWorkspace::Scene), EditorWorkspace::Agents);
        EXPECT_TRUE(todo.IsOpen());
        EXPECT_FALSE(console.IsOpen()) << "the ready layout of the workspace closes the panels it does not dock";
        const ImGuiWindowSettings* const placed = ImGui::FindWindowSettingsByID(ImHashStr("Todo"));
        ImGuiWindow* const host = ImGui::FindWindowByName("##EditorRoot");
        ASSERT_NE(placed, nullptr);
        ASSERT_NE(host, nullptr);
        const ImGuiDockNode* const column = ImGui::DockBuilderGetNode(placed->DockId);
        ASSERT_NE(column, nullptr);
        // By its place in the tree: an empty node is never given a position, and the dock space starts past the rail
        const ImGuiDockNode* const root = ImGui::DockBuilderGetNode(host->GetID("PanelDock"));
        ASSERT_TRUE(root != nullptr && root->IsSplitNode() && root->ChildNodes[0]->IsSplitNode());
        EXPECT_EQ(column, root->ChildNodes[0]->ChildNodes[0]) << "the Todo panel is the left column";
    }

    TEST_F(EditorLayoutSwitchTest, AFirstStartOfAChatProductIsTheStartLayoutWithNoPanelOpen) {
        const Path product = TestTempDirectory("EditorLayoutSwitchProductChat");
        MakeEmptyDirectory(product);
        WriteFile(product / "EditorConfig.xml", R"(<?xml version="1.0"?><root workspace="Chat" />)");
        FlagPanel todo(EditorPanelIds::kTodo, true);
        FlagPanel console(EditorPanelIds::kConsole, true);
        {
            const ScopedShippedConfig config(product);
            ASSERT_NO_FATAL_FAILURE(Start());
        }
        RemoveDirectory(product);
        Frame();

        EXPECT_FALSE(todo.IsOpen());
        EXPECT_FALSE(console.IsOpen());
    }

    TEST_F(EditorLayoutSwitchTest, AFirstStartShowsTheViewportAloneAndResetLayoutComesBackToIt) {
        FlagPanel viewport(EditorPanelIds::kViewport, true);
        FlagPanel sceneEditor(EditorPanelIds::kSceneEditor, true);
        FlagPanel console(EditorPanelIds::kConsole, true);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        EXPECT_TRUE(viewport.IsOpen());
        EXPECT_FALSE(sceneEditor.IsOpen());
        EXPECT_FALSE(console.IsOpen());

        sceneEditor.SetOpen(true);
        console.SetOpen(true);
        Frame();
        EditorCommandEvent::Emit(EditorCommandIds::kViewResetLayout);
        Frame();
        Frame();

        EXPECT_TRUE(viewport.IsOpen());
        EXPECT_FALSE(sceneEditor.IsOpen());
        EXPECT_FALSE(console.IsOpen());
    }

    TEST_F(EditorLayoutSwitchTest, TheCommandOfAnAppsWorkspaceShowsItForAnAgentToo) {
        const Path product = TestTempDirectory("EditorLayoutSwitchProductLab");
        MakeEmptyDirectory(product);
        WriteFile(product / "EditorWorkspaces.xml", R"(<?xml version="1.0"?><root><workspaces>
            <item name="Lab"><panels><item panel="Viewport" slot="Center"/></panels></item>
        </workspaces></root>)");
        {
            const ScopedShippedConfig config(product);
            ASSERT_NO_FATAL_FAILURE(Start());
        }
        RemoveDirectory(product);
        Frame();
        ASSERT_EQ(_widget->GetAppWorkspaces().size(), 1u);

        ControlService& service = CoreManager::GetControlService();
        ControlReply reply;
        service.Post(MakeRequestText(1, "editor_command", R"({"id":"workspace.app.Lab"})"), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
        service.Drain();
        Frame();
        service.EndFrame();

        EXPECT_TRUE(reply.IsOk()) << String(reply.Text()).c_str();
        EXPECT_EQ(_widget->GetActiveWorkspace().value_or(EditorWorkspace::Scene), WorkspaceId("Lab"_intern));
    }

    TEST_F(EditorLayoutSwitchTest, ADocumentKindsDockedPanelIsPlacedByTheWorkspaceThatNamesIt) {
        const Path product = TestTempDirectory("EditorLayoutSwitchProductDocument");
        MakeEmptyDirectory(product);
        WriteFile(product / "EditorWorkspaces.xml", R"(<?xml version="1.0"?><root><workspaces>
            <item name="Lab"><panels><item panel="Numbers" slot="Left"/></panels></item>
            <item name="Bench"><panels><item panel="Viewport" slot="Center"/></panels></item>
        </workspaces></root>)");
        WriteFile(product / "NumberPanel.xml", R"(<PanelAsset id="Numbers" title="Number"><elements/></PanelAsset>)");
        IntrusivePtr<TestAppDocument> document = New<TestAppDocument>("number"_intern);
        document->panels.push_back("NumberPanel");
        ASSERT_TRUE(AppDocuments::GetInstance().Add(std::move(document)));
        {
            const ScopedShippedConfig config(product);
            ASSERT_NO_FATAL_FAILURE(Start());
        }
        RemoveDirectory(product);
        Frame();

        EditorCommandEvent::Emit("workspace.app.Bench"_intern);

        EXPECT_EQ(_widget->FindPlacedPanelOpen("Numbers"_intern), Optional<bool>(false)) << "the asset's id, not the name of its file";
        EXPECT_EQ(_widget->FindPlacedPanelOpen("Viewport"_intern), std::nullopt);
        _widget.Reset();
        AppDocuments::DestroyInstance();
    }

    TEST_F(EditorLayoutSwitchTest, TheAgentCommandHidesAndShowsTheChatColumnAndANewChatShowsIt) {
        const EditorChatWindowHandle source = EditorChatWindows::GetInstance().RegisterSource();
        SetDefaultEditorLayout(EditorLayoutKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        ASSERT_TRUE(_widget->HasChatColumn());
        ASSERT_TRUE(_widget->IsChatColumnShown());

        EditorCommandEvent::Emit(EditorCommandIds::kViewAgent);
        Frame();
        EXPECT_FALSE(_widget->IsChatColumnShown());
        const String stored = ReadFile(_directory / kPanelsFileName);
        EXPECT_NE(stored.find("\"chat\": false"), String::npos) << stored.c_str();

        EditorCommandEvent::Emit(EditorCommandIds::kTerminalNewChat);
        EXPECT_TRUE(_widget->IsChatColumnShown());

        EditorCommandEvent::Emit(EditorCommandIds::kViewAgent);
        EditorCommandEvent::Emit(EditorCommandIds::kViewAgent);
        EXPECT_TRUE(_widget->IsChatColumnShown());

        // A paged layout has no column, and the command leaves what the person chose
        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutPhone);
        Frame();
        Frame();
        EXPECT_FALSE(_widget->HasChatColumn());
        EditorCommandEvent::Emit(EditorCommandIds::kViewAgent);
        EXPECT_TRUE(_widget->IsChatColumnShown());
    }

    TEST_F(EditorLayoutSwitchTest, TheSizeProfileOfTheThemeFollowsTheLayoutAndTheDestructorGivesItBack) {
        SetDefaultEditorLayout(EditorLayoutKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        EXPECT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Pointer);

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutPhone);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Touch);

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutDesktop);
        Frame();
        Frame();
        EXPECT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Pointer);

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutPhone);
        Frame();
        Frame();
        ASSERT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Touch);
        _widget.Reset();
        EXPECT_EQ(GetActiveImGuiSizeProfile(), ImGuiSizeProfile::Pointer);
    }

    TEST_F(EditorLayoutSwitchTest, TheLayoutSourceOfThePanelAssetsFollowsTheLayoutCommand) {
        SetDefaultEditorLayout(EditorLayoutKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        EXPECT_FALSE(SourceSays("layout.phone"));
        EXPECT_TRUE(PanelDataSources::GetInstance().Contains("layout"));

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutPhone);
        Frame();
        Frame();
        EXPECT_TRUE(SourceSays("layout.phone"));
        EXPECT_FALSE(SourceSays("layout.desktop"));

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutDesktop);
        Frame();
        Frame();
        EXPECT_FALSE(SourceSays("layout.phone"));

        _widget.Reset();
        EXPECT_FALSE(PanelDataSources::GetInstance().Contains("layout"));
    }

    TEST_F(EditorLayoutSwitchTest, ThePhoneLayoutHasNoToolbarAndNoDockSpaceAndTheDesktopLayoutHasBoth) {
        SetDefaultEditorLayout(EditorLayoutKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        EXPECT_TRUE(HasToolbar());
        EXPECT_TRUE(HasDockSpace());

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutPhone);
        Frame();
        Frame();
        ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);
        EXPECT_FALSE(HasToolbar());
        EXPECT_FALSE(HasDockSpace());

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutDesktop);
        Frame();
        Frame();
        EXPECT_TRUE(HasToolbar());
        EXPECT_TRUE(HasDockSpace());
    }

    TEST_F(EditorLayoutSwitchTest, ThePhoneBarIsDrawnInPlaceOfTheToolbarAndNotInTheDesktopLayout) {
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        Frame();
        const auto barDrawn = [] {
            for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
                if (window->Name != nullptr && std::strstr(window->Name, "PhoneBar") != nullptr && window->LastFrameActive == ImGui::GetFrameCount()) {
                    return true;
                }
            }
            return false;
        };
        EXPECT_TRUE(barDrawn());

        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutDesktop);
        Frame();
        Frame();
        EXPECT_FALSE(barDrawn());
    }

    TEST_F(EditorLayoutSwitchTest, InPhoneALayoutIsSavedAsTheDesktopLayoutThatWasOnScreenOnTheWayIn) {
        SetDefaultEditorLayout(EditorLayoutKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        Frame();
        const String desktop(ImGui::SaveIniSettingsToMemory());
        ASSERT_TRUE(LooksLikeLayoutText(StringView(desktop)));
        EditorCommandEvent::Emit(EditorCommandIds::kViewLayoutPhone);
        Frame();
        Frame();
        ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);

        ASSERT_TRUE(_widget->SaveCurrentLayoutAs("mine"));
        for (int i = 0; i < 3; ++i) {
            Frame();
        }
        ASSERT_TRUE(_widget->SaveCurrentLayoutAs("again"));

        const auto first = _widget->GetLayouts()->Load("mine");
        const auto second = _widget->GetLayouts()->Load("again");
        ASSERT_TRUE(first);
        ASSERT_TRUE(second);
        EXPECT_EQ(StringView(*first).substr(0, desktop.size()), StringView(desktop));
        EXPECT_TRUE(PanelShellModel::HasLayoutState(StringView(*first)));
        EXPECT_EQ(*second, *first) << "the pages that came and went in Phone are not part of it";
    }

    TEST_F(EditorLayoutSwitchTest, InPhoneWithNoDesktopLayoutStoredASaveFailsAndWritesNoFile) {
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"phone"})");
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        Frame();
        ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);

        const auto result = _widget->SaveCurrentLayoutAs("mine");

        ASSERT_FALSE(result);
        EXPECT_EQ(result.error(), "The Phone layout has no dock layout to save; switch to Desktop first");
        EXPECT_FALSE(_widget->GetLayouts()->Load("mine"));
    }

    TEST_F(EditorLayoutSwitchTest, ARunInPhoneStoresNoPanelPlaces) {
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"phone"})");
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();
        Frame();
        ASSERT_EQ(GetActiveEditorLayout(), EditorLayoutKind::Phone);

        _widget.Reset();

        EXPECT_FALSE(GetFileInfo(_directory / kPanelsFileName)) << "nothing was on screen, so nothing is stored";
    }

    TEST_F(EditorLayoutSwitchTest, APanelThatIsOpenedInPhoneBecomesThePageAndTheViewportIsItAtTheStart) {
        WriteFile(_directory / kPreferencesFileName, R"({"version":1,"layout":"phone"})");
        FlagPanel viewport(EditorPanelIds::kViewport, true);
        FlagPanel sceneEditor(EditorPanelIds::kSceneEditor, true);
        FlagPanel console(EditorPanelIds::kConsole, false);
        ASSERT_NO_FATAL_FAILURE(Start());
        Frame();

        EXPECT_TRUE(IsDrawnAsPage(EditorPanelIds::kViewport));
        EXPECT_FALSE(IsDrawnAsPage(EditorPanelIds::kSceneEditor));
        EXPECT_FALSE(IsDrawnAsPage(EditorPanelIds::kConsole));

        console.SetOpen(true);
        EXPECT_TRUE(IsDrawnAsPage(EditorPanelIds::kConsole));
        EXPECT_FALSE(IsDrawnAsPage(EditorPanelIds::kViewport));

        console.SetOpen(false);
        EXPECT_TRUE(IsDrawnAsPage(EditorPanelIds::kViewport)) << "the closing of the page falls back to the Viewport";
    }

}  // namespace BECore::Tests
