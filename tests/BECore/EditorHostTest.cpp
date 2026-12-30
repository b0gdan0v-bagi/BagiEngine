#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/PanelHotReloadProbe.h>
#include <BECore/RefCounted/New.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/CommandFilter.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/EditorLayout/PreferencesHotkeys.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/Projects/Builds/BagiCi.h>
#include <algorithm>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kConfigName = "HostPanel";

        /// A panel that is open from the start, with a model, under a command a browser does not offer
        constexpr const char* kUnofferedPanel = R"(<PanelAsset id="HostPanel" title="Changes" command="view.fileChanges" open="true" width="300" height="200">
  <sources><source name="a" model="CountingPanelModel"/></sources>
  <elements>
    <element type="PanelText" id="text" text="Changes"/>
  </elements>
</PanelAsset>)";

        bool Offers(const Vector<const EditorCommand*>& commands, StringView id) {
            return std::ranges::any_of(commands, [id](const EditorCommand* command) { return command->id.ToStringView() == id; });
        }

        bool HasRow(const Vector<HotkeyRow>& rows, StringView id) {
            return std::ranges::any_of(rows, [id](const HotkeyRow& row) { return StringView(row.id) == id; });
        }

    }  // namespace

    TEST(EditorHostTest, ABrowserDoesNotOfferWhatNeedsAProcessAFileWatchOrAFileToTakeAway) {
        const ScopedEditorHost host(EditorHostKind::Browser);
        for (const StringView id : {"view.generate",      "artgen.run",        "artgen.accept",    "view.export",       "view.artInbox",           "artInbox.choose", "export.start",
                                    "view.fileChanges",   "fileChanges.apply", "profiler.trace",   "view.attach",       "remote.attach",           "remote.detach",   "project.new",
                                    "project.new.create", "view.todo",         "todo.send",        "terminal.newChat",  "terminal.begin",          "view.artSources", "artSources.use",
                                    "view.mcpConnect",    "mcpConnect.start",  "workspace.agents", "terminal.fileTodo", "todo.entries.startAgent", "workspace.chat",  "help.updateApp",
                                    "help.cancelUpdate"}) {
            EXPECT_FALSE(IsEditorCommandAvailable(id)) << id.data();
        }
        for (const StringView id : {"scene.save", "view.profiler", "profiler.spikeClear", "file.quit", "view.console", "play.pause", "workspace.profiling", "help.getEditor"}) {
            EXPECT_TRUE(IsEditorCommandAvailable(id)) << id.data();
        }
    }

    TEST(EditorHostTest, APhoneOffersNothingABrowserDoesNotAndNoWayIntoPlayModeOrOutOfItsStorage) {
        const ScopedProjectTemplates templates(true);
        const ScopedEngineTools tools(true);
        for (const EditorCommand& command : GetEditorCommands()) {
            const StringView id = command.id.ToStringView();
            bool inBrowser = false;
            {
                const ScopedEditorHost browser(EditorHostKind::Browser);
                inBrowser = IsEditorCommandAvailable(id);
            }
            const ScopedEditorHost phone(EditorHostKind::Phone);
            const bool phoneOnly = command.id == EditorCommandIds::kModeToggle || command.id == EditorCommandIds::kEditLayerExport || command.id == EditorCommandIds::kHelpGetEditor;
            EXPECT_EQ(IsEditorCommandAvailable(id), inBrowser && !phoneOnly) << id.data();
        }
        const ScopedEditorHost phone(EditorHostKind::Phone);
        EXPECT_TRUE(IsEditorCommandAvailable("editLayer.discard"));
    }

    TEST(EditorHostTest, APhoneOffersEveryCommandOfItsBar) {
        const ScopedEditorHost host(EditorHostKind::Phone);
        const String bar = ReadFile(Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "PhoneBarPanel.xml");
        constexpr StringView kAttribute = "command=\"";
        size_t commands = 0;
        for (size_t at = bar.find(kAttribute.data()); at != String::npos; at = bar.find(kAttribute.data(), at + kAttribute.size())) {
            const size_t from = at + kAttribute.size();
            const String id = bar.substr(from, bar.find('"', from) - from);
            EXPECT_TRUE(IsEditorCommandAvailable(StringView(id.data(), id.size()))) << id.c_str();
            ++commands;
        }
        EXPECT_GT(commands, 0u);
    }

    TEST(EditorHostTest, ADesktopOffersEveryCommandOfTheTableButThoseOfAnEditLayerAndTheDownload) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedProjectTemplates templates(true);
        const ScopedEngineTools tools(true);
        const ScopedBagiCi bagiCi(true);
        const ScopedExportAdb adb("/sdk/platform-tools/adb");
        for (const EditorCommand& command : GetEditorCommands()) {
            const bool offered = command.id != EditorCommandIds::kEditLayerDiscard && command.id != EditorCommandIds::kEditLayerExport && command.id != EditorCommandIds::kHelpGetEditor;
            EXPECT_EQ(IsEditorCommandAvailable(command.id.ToStringView()), offered) << command.id.ToStringView().data();
        }
    }

    TEST(EditorHostTest, TheAgentsAndChatWorkspaceCommandsAreInTheTableOnceAndHaveNoChord) {
        for (const PoolString id : {PoolString(EditorCommandIds::kWorkspaceAgents), PoolString(EditorCommandIds::kWorkspaceChat)}) {
            size_t rows = 0;
            for (const EditorCommand& command : GetEditorCommands()) {
                if (command.id == id) {
                    ++rows;
                    EXPECT_FALSE(command.defaultChord);
                }
            }
            EXPECT_EQ(rows, 1u) << id.ToStringView().data();
        }
    }

    TEST(EditorHostTest, ANewAppIsOfferedOnlyByAProgramWithTemplates) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        for (const bool shipped : {false, true}) {
            const ScopedProjectTemplates templates(shipped);
            EXPECT_EQ(IsEditorCommandAvailable("project.new"), shipped);
            EXPECT_EQ(IsEditorCommandAvailable("project.open"), shipped);
            EXPECT_EQ(IsEditorCommandAvailable("project.lists"), shipped);
            EXPECT_EQ(Offers(FilterCommands("new app", GetEditorCommands()), "project.new"), shipped);
        }
    }

    TEST(EditorHostTest, FetchingAndSendingAProjectNeedBagiCiAndTheListsDoNot) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedProjectTemplates templates(true);
        for (const bool installed : {false, true}) {
            const ScopedBagiCi bagiCi(installed);
            EXPECT_EQ(IsEditorCommandAvailable("project.fetch"), installed);
            EXPECT_EQ(IsEditorCommandAvailable("project.lists.openBuild"), installed);
            EXPECT_EQ(IsEditorCommandAvailable("project.send"), installed);
            EXPECT_EQ(IsEditorCommandAvailable("project.send.start"), installed);
            EXPECT_TRUE(IsEditorCommandAvailable("project.send.close"));
            EXPECT_TRUE(IsEditorCommandAvailable("project.lists"));
            EXPECT_TRUE(IsEditorCommandAvailable("project.lists.openLocal"));
        }
    }

    TEST(EditorHostTest, ThePlainEditorsDownloadIsOfferedByASealedPackageThatCannotMakeAnApp) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        for (const bool sealed : {false, true}) {
            const ScopedSealedPackage package(sealed);
            for (const bool shipped : {false, true}) {
                const ScopedProjectTemplates templates(shipped);
                EXPECT_EQ(IsEditorCommandAvailable("help.getEditor"), sealed && !shipped) << sealed << shipped;
                EXPECT_EQ(Offers(FilterCommands("get the editor", GetEditorCommands()), "help.getEditor"), sealed && !shipped) << sealed << shipped;
            }
        }
    }

    TEST(EditorHostTest, ExportAndTheGenerationServiceAreOfferedOnlyWithTheirPythonTools) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        for (const bool shipped : {false, true}) {
            const ScopedEngineTools tools(shipped);
            for (const StringView id : {"view.export", "export.start", "artgen.service", "artgen.setup"}) {
                EXPECT_EQ(IsEditorCommandAvailable(id), shipped) << id.data();
            }
            EXPECT_EQ(Offers(FilterCommands("export", GetEditorCommands()), "view.export"), shipped);
            EXPECT_TRUE(IsEditorCommandAvailable("view.console"));
        }

        const ScopedEngineTools tools(false);
        Optional<StringView> ofTheMakingEditor;
        {
            const ScopedProjectTemplates templates(true);
            ofTheMakingEditor = FindEditorCommandUnavailableReason("export.start");
        }
        const ScopedProjectTemplates templates(false);
        const Optional<StringView> ofAnAppsEditor = FindEditorCommandUnavailableReason("export.start");
        ASSERT_TRUE(ofTheMakingEditor && ofAnAppsEditor);
        EXPECT_NE(ofTheMakingEditor->find("export.py"), StringView::npos) << ofTheMakingEditor->data();
        EXPECT_NE(ofAnAppsEditor->find("plain BagiEngine editor"), StringView::npos) << ofAnAppsEditor->data();
    }

    TEST(EditorHostTest, EveryRowTheHostDoesNotOfferSaysWhy) {
        const ScopedProjectTemplates templates(false);
        const ScopedEngineTools tools(false);
        const ScopedExportPackage package(false);
        for (const EditorHostKind kind : {EditorHostKind::Desktop, EditorHostKind::Browser, EditorHostKind::Phone}) {
            const ScopedEditorHost host(kind);
            for (const EditorCommand& command : GetEditorCommands()) {
                const StringView id = command.id.ToStringView();
                const Optional<StringView> reason = FindEditorCommandUnavailableReason(id);
                if (reason) {
                    EXPECT_FALSE(reason->empty()) << id.data();
                }
            }
        }
    }

    TEST(EditorHostTest, WhereNothingExportsTheReasonNamesAWayAroundAndSomeRowsNameTheirOwnCause) {
        constexpr StringView kGeneric = "cannot do this: it needs a program";
        for (const EditorHostKind kind : {EditorHostKind::Browser, EditorHostKind::Phone}) {
            const ScopedEditorHost host(kind);
            const Optional<StringView> exporting = FindEditorCommandUnavailableReason("export.start");
            ASSERT_TRUE(exporting.has_value());
            EXPECT_NE(exporting->find("downloaded editor"), StringView::npos) << exporting->data();
            EXPECT_NE(exporting->find("sources"), StringView::npos) << exporting->data();
            EXPECT_EQ(exporting->find(kGeneric), StringView::npos) << exporting->data();
            for (const StringView id : {"play.saveState", "play.loadState", "view.todo", "todo.refresh", "workspace.agents", "view.mcpConnect", "mcpConnect.start"}) {
                const Optional<StringView> reason = FindEditorCommandUnavailableReason(id);
                ASSERT_TRUE(reason.has_value()) << id.data();
                EXPECT_EQ(reason->find(kGeneric), StringView::npos) << id.data() << ": " << reason->data();
            }
        }
    }

    TEST(EditorHostTest, APackageThatExportsByItselfOffersExportWithNoScriptAndNothingElseThatNeedsOne) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(false);
        const ScopedExportPackage package(true);
        EXPECT_TRUE(IsEditorCommandAvailable("view.export"));
        EXPECT_TRUE(IsEditorCommandAvailable("export.start"));
        EXPECT_FALSE(IsEditorCommandAvailable("artgen.service"));
    }

    TEST(EditorHostTest, TheBuildsPageIsOfferedOnlyWhereTheProgramThatSendsIs) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(true);
        {
            const ScopedBagiCi bagiCi(true);
            EXPECT_TRUE(IsEditorCommandAvailable("export.openPage"));
            EXPECT_TRUE(IsEditorCommandAvailable("export.upload"));
        }
        EXPECT_FALSE(IsEditorCommandAvailable("export.upload"));
        EXPECT_FALSE(IsEditorCommandAvailable("export.uploadAnyway"));
        EXPECT_TRUE(IsEditorCommandAvailable("export.start"));
        const Optional<StringView> reason = FindEditorCommandUnavailableReason("export.openPage");
        ASSERT_TRUE(reason.has_value());
        EXPECT_NE(reason->find("bagi-ci"), StringView::npos) << reason->data();
    }

    TEST(EditorHostTest, GenerateNeedsNoScriptOnADesktopThatCanReachAGpuMachine) {
        for (const bool shipped : {false, true}) {
            const ScopedEngineTools tools(shipped);
            for (const EditorHostKind kind : {EditorHostKind::Desktop, EditorHostKind::Browser, EditorHostKind::Phone}) {
                const ScopedEditorHost host(kind);
                const bool desktop = kind == EditorHostKind::Desktop;
                for (const StringView id : {"view.generate", "artgen.run", "artgen.accept", "artgen.preset", "artgen.pasteToken", "artgen.signOut", "view.artInbox", "artInbox.choose",
                                            "view.artSources", "artSources.use"}) {
                    EXPECT_EQ(IsEditorCommandAvailable(id), desktop && (shipped || BE_WITH_REMOTE_CONTROL)) << id.data() << shipped << static_cast<int>(desktop);
                }
                for (const StringView id : {"artgen.service", "artgen.setup"}) {
                    EXPECT_EQ(IsEditorCommandAvailable(id), desktop && shipped) << id.data() << shipped << static_cast<int>(desktop);
                }
            }
        }
    }

    TEST(EditorHostTest, TheEnginesCheckoutHasTheScriptsOfExportAndGenerate) {
        EngineEnvironment::EnsureCoreServices();
        const ScopedEditorHost host(EditorHostKind::Desktop);

        EXPECT_TRUE(IsEditorCommandAvailable("view.export"));
        EXPECT_TRUE(IsEditorCommandAvailable("view.generate"));
    }

    TEST(EditorHostTest, TheEditLayerCommandIsInTheTableAndOnlyABrowserOffersIt) {
        ASSERT_NE(FindEditorCommand(EditorCommandIds::kEditLayerDiscard), nullptr);
        ASSERT_NE(FindEditorCommand(EditorCommandIds::kEditLayerExport), nullptr);
        {
            const ScopedEditorHost host(EditorHostKind::Browser);
            EXPECT_TRUE(IsEditorCommandAvailable("editLayer.discard"));
            EXPECT_TRUE(IsEditorCommandAvailable("editLayer.export"));
            EXPECT_TRUE(Offers(FilterCommands("discard", GetEditorCommands()), "editLayer.discard"));
            EXPECT_TRUE(Offers(FilterCommands("export changes", GetEditorCommands()), "editLayer.export"));
        }
        const ScopedEditorHost host(EditorHostKind::Desktop);
        EXPECT_FALSE(IsEditorCommandAvailable("editLayer.discard"));
        EXPECT_FALSE(IsEditorCommandAvailable("editLayer.export"));
        EXPECT_FALSE(Offers(FilterCommands("discard", GetEditorCommands()), "editLayer.discard"));
        EXPECT_FALSE(Offers(FilterCommands("export changes", GetEditorCommands()), "editLayer.export"));
    }

    TEST(EditorHostTest, TheNoticeSaysWhatIsKeptOnlyWhenTheEditsAreKept) {
        const ReloadNoticeContent kept = ReloadNoticeText(EditLayerState::Persistent);
        const ReloadNoticeContent lost = ReloadNoticeText(EditLayerState::NotRemembered);

        EXPECT_NE(kept.text, lost.text);
        EXPECT_NE(kept.title, lost.title);
        EXPECT_EQ(kept.text.find("Nothing"), StringView::npos) << "the edits are kept, the notice must not say they are not";
        EXPECT_NE(kept.text.find("Discard My Edits"), StringView::npos);
        EXPECT_NE(kept.text.find("Export Changes"), StringView::npos);
        EXPECT_NE(lost.text.find("Nothing you change here is kept"), StringView::npos);
        EXPECT_EQ(lost.text.find("Export Changes"), StringView::npos) << "a page that could not be named refuses the export";
        EXPECT_NE(kept.text.find("layouts are kept too"), StringView::npos);
        EXPECT_NE(lost.text.find("layouts start over"), StringView::npos);
        EXPECT_NE(kept.text.find("asks before it closes"), StringView::npos);
        EXPECT_NE(lost.text.find("asks before it closes"), StringView::npos);
        // A desktop test with the browser host has no page layer: it reads like a page that keeps nothing
        EXPECT_EQ(ReloadNoticeText(EditLayerState::NotApplicable).text, lost.text);
    }

    TEST(EditorHostTest, TheWindowOfTwoBuildsSaysWhatToDoAndNeverClaimsTwoBuildsWhenItCannotTell) {
        const ReloadNoticeContent changed = BaseNoticeText(EditLayerBaseState::Changed);
        const ReloadNoticeContent unknown = BaseNoticeText(EditLayerBaseState::Unknown);
        const ReloadNoticeContent plain = ReloadNoticeText(EditLayerState::Persistent);

        EXPECT_NE(changed.title, unknown.title);
        EXPECT_NE(changed.text, unknown.text);
        EXPECT_NE(changed.title, plain.title);
        EXPECT_NE(unknown.title, plain.title);
        EXPECT_NE(changed.text.find("Export Changes"), StringView::npos);
        EXPECT_NE(changed.text.find("Discard My Edits"), StringView::npos);
        EXPECT_NE(unknown.text.find("cannot tell"), StringView::npos);
        EXPECT_EQ(unknown.text.find("other commits"), StringView::npos) << "an unknown base is not known to be another build";
        // Nothing to warn about: the states that never open the window read as the plain notice
        EXPECT_EQ(BaseNoticeText(EditLayerBaseState::None).text, plain.text);
        EXPECT_EQ(BaseNoticeText(EditLayerBaseState::Same).text, plain.text);
    }

    TEST(EditorHostTest, APhonesNoticesSpeakOfThePhoneAndOfferNoExport) {
        const ReloadNoticeContent browserKept = ReloadNoticeText(EditLayerState::Persistent);
        const ScopedEditorHost host(EditorHostKind::Phone);
        const ReloadNoticeContent kept = ReloadNoticeText(EditLayerState::Persistent);
        const ReloadNoticeContent changed = BaseNoticeText(EditLayerBaseState::Changed);
        const ReloadNoticeContent unknown = BaseNoticeText(EditLayerBaseState::Unknown);

        EXPECT_NE(kept.text, browserKept.text);
        EXPECT_NE(changed.text, unknown.text);
        for (const ReloadNoticeContent& notice : {kept, changed, unknown}) {
            EXPECT_EQ(notice.text.find("Export"), StringView::npos) << notice.text.data();
            EXPECT_EQ(notice.text.find("page"), StringView::npos) << notice.text.data();
            EXPECT_NE(notice.text.find("Discard My Edits"), StringView::npos) << notice.text.data();
        }
    }

    TEST(EditorHostTest, APhoneHasANoticeOnceAndOnlyWithAnEditLayer) {
        ReloadNotice notice;
        EXPECT_FALSE(notice.Take(EditorHostKind::Phone));
        SetFolderEditLayer(TestTempDirectory("editor_host_layer"), "stamp");
        EXPECT_TRUE(notice.Take(EditorHostKind::Phone));
        EXPECT_FALSE(notice.Take(EditorHostKind::Phone));
        SetFolderEditLayer({}, {});
    }

    TEST(EditorHostTest, ThePaletteAndTheHotkeyRowsSkipWhatTheHostDoesNotOffer) {
        const ScopedEditorHost host(EditorHostKind::Browser);
        for (const StringView query : {"", "generate", "file changes", "trace"}) {
            const Vector<const EditorCommand*> found = FilterCommands(query, GetEditorCommands());
            EXPECT_FALSE(Offers(found, "view.generate")) << query.data();
            EXPECT_FALSE(Offers(found, "view.fileChanges")) << query.data();
            EXPECT_FALSE(Offers(found, "profiler.trace")) << query.data();
        }
        EXPECT_TRUE(Offers(FilterCommands("save scene", GetEditorCommands()), "scene.save"));

        PreferencesHotkeys hotkeys;
        hotkeys.Rebuild(HotkeyMap{});
        EXPECT_FALSE(HasRow(hotkeys.GetRows(), "view.generate"));
        EXPECT_FALSE(HasRow(hotkeys.GetRows(), "fileChanges.rescan"));
        EXPECT_TRUE(HasRow(hotkeys.GetRows(), "scene.save"));
    }

    TEST(EditorHostTest, TheNoticeIsDueOnceAndADesktopNeverTakesIt) {
        ReloadNotice notice;
        EXPECT_FALSE(notice.Take(EditorHostKind::Desktop));
        EXPECT_TRUE(notice.Take(EditorHostKind::Browser));
        EXPECT_FALSE(notice.Take(EditorHostKind::Browser));
    }

    /// An `AssetPanelWidget` in an ImGui context with no backend, reading a config folder of its own
    class EditorHostPanelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CountingPanelModel::Reset();
            _dir = TestTempDirectory("editor_host");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / "HostPanel.xml", kUnofferedPanel);
            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(1280.0f, 900.0f);
            io.IniFilename = nullptr;
            io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
            _fonts = LoadImGuiFonts(io, _buffers);
            SetActiveImGuiFonts(_fonts);
            ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
        }

        void TearDown() override {
            _widget.Reset();
            ImGui::DestroyContext();
            SetActiveImGuiFonts({});
            RemoveDirectory(_dir);
        }

        void Start() {
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
            _widget = New<AssetPanelWidget>();
            _widget->SetConfigManager(_manager);
            _widget->SetAsset(kConfigName);
            const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(kConfigName);
            ASSERT_TRUE(deserializer);
            ASSERT_TRUE(_widget->Initialize(*deserializer));
            Frame();
        }

        void Frame() {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            _widget->Update();
            ImGui::Render();
        }

        static bool IsWindowDrawn() {
            const ImGuiWindow* window = ImGui::FindWindowByName("###HostPanel");
            return window != nullptr && window->Active;
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ImGuiFontBuffers _buffers;
        ImGuiFonts _fonts;
        IntrusivePtr<AssetPanelWidget> _widget;
    };

    TEST_F(EditorHostPanelTest, APanelWhoseCommandTheHostDoesNotOfferStaysClosedAndMakesNoModel) {
        const ScopedEditorHost host(EditorHostKind::Browser);
        ASSERT_NO_FATAL_FAILURE(Start());

        EditorCommandEvent::Emit("view.fileChanges"_intern);
        Frame();

        EXPECT_FALSE(_widget->IsOpen());
        EXPECT_FALSE(IsWindowDrawn());
        EXPECT_EQ(CountingPanelModel::created, 0);
    }

    TEST_F(EditorHostPanelTest, TheSamePanelIsHostedOnADesktop) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_TRUE(_widget->IsOpen());
        EXPECT_TRUE(IsWindowDrawn());
        EXPECT_EQ(CountingPanelModel::created, 1);
    }

}  // namespace BECore::Tests
