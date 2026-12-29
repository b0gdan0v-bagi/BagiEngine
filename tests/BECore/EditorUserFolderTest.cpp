#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/MainWindowManager.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/ScopedEditorVariable.h>
#include <BECore/Utils/ScopeGuard.h>
#include <Common/EngineEnvironment.h>
#include <Common/MachineProbes.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRendererBackend.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/LayoutStore.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <Widgets/ImGuiWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kSeededPreferences = R"({"version":1,"fontScale":1.75})";
        constexpr StringView kSeededHotkeys = R"({"version":1,"bindings":{}})";
        constexpr StringView kSeededPanels = R"({"version":1,"preset":"Animation"})";

        /// An ImGui context with no ini file, which the editor's layout widget needs
        class ScopedImGuiContext {
        public:
            ScopedImGuiContext() {
                ImGui::CreateContext();
                ImGui::GetIO().IniFilename = nullptr;
            }

            ~ScopedImGuiContext() {
                ImGui::DestroyContext();
            }

            ScopedImGuiContext(const ScopedImGuiContext&) = delete;
            ScopedImGuiContext& operator=(const ScopedImGuiContext&) = delete;
        };

        /// A window with the flags of a start and no SDL window behind it: the flags are all the folder rule asks
        IntrusivePtr<SDLMainWindow> MakeWindow(bool headless, bool hidden) {
            IntrusivePtr<SDLMainWindow> window = New<SDLMainWindow>();
            window->SetHeadless(headless);
            window->SetStartOptions(hidden, RenderBackendChoice::Auto);
            return window;
        }

        /// Every entry below @p folder with the bytes of the files, sorted
        Vector<String> Snapshot(const Path& folder) {
            Vector<String> entries;
            const auto walked = WalkDirectory(folder, WalkMode::Tree, [&](StringView relative, FileKind kind) {
                entries.push_back(kind == FileKind::File ? Format("{}={}", relative, ReadFile(folder / relative)) : String(relative));
                return true;
            });
            EXPECT_TRUE(walked.has_value()) << (walked ? "" : walked.error().c_str());
            std::sort(entries.begin(), entries.end());
            return entries;
        }

    }  // namespace

    /// The person's folder is replaced by a temporary one before anything else and for the whole case, so that no case can reach a real folder
    class EditorUserFolderTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _person = TestTempDirectory("EditorUserFolderPerson");
            SetEditorPersonDirectory(_person);
            MakeEmptyDirectory(_person);
            EngineEnvironment::EnsureCoreServices();
            _previousWindow = CoreManager::GetMainWindow();
            _variable.emplace();
        }

        void TearDown() override {
            SetWebEditorFilesDirectoryHandler({});
            RemoveEditorRunDirectory();
            CoreManager::GetMainWindowManager().SetMainWindow(_previousWindow);
            _variable.reset();
            RemoveDirectory(_person);
            SetEditorPersonDirectory({});
        }

        static void UseWindow(IntrusivePtr<IMainWindow> window) {
            CoreManager::GetMainWindowManager().SetMainWindow(std::move(window));
        }

        void SeedPersonFolder() {
            WriteFile(_person / kPreferencesFileName, kSeededPreferences);
            WriteFile(_person / kHotkeysFileName, kSeededHotkeys);
            WriteFile(_person / kPanelsFileName, kSeededPanels);
            WriteFile(_person / kLayoutsFolderName / "Mine.ini", kProbeLayoutText);
        }

        /// To be passed before a case writes into @p folder: a temporary one that is not the person's
        void CheckRunFolder(const Path& folder) const {
            ASSERT_FALSE(folder.Empty());
            ASSERT_TRUE(folder.IsUnder(SystemTempDirectory())) << folder.CStr();
            ASSERT_NE(folder, _person);
            ASSERT_FALSE(folder.IsUnder(_person)) << folder.CStr();
        }

        Path _person;
        IntrusivePtr<IMainWindow> _previousWindow;
        Optional<ScopedEditorVariable> _variable;
    };

    TEST_F(EditorUserFolderTest, TheEditorOfAHeadlessRunLeavesThePersonsFolderAlone) {
        SeedPersonFolder();
        const Vector<String> before = Snapshot(_person);
        UseWindow(MakeWindow(true, false));
        const Path run = EditorUserDirectory();
        ASSERT_NO_FATAL_FAILURE(CheckRunFolder(run));

        {
            const ScopedImGuiContext context;
            const IntrusivePtr<EditorLayoutWidget> widget = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(widget->Initialize(deserializer));
            ASSERT_NE(widget->GetSettings(), nullptr);
            // Nothing of the seed was read
            EXPECT_EQ(widget->GetSettings()->GetPreferences(), EditorPreferences{});
            EXPECT_EQ(widget->GetActiveWorkspace(), Optional<WorkspaceId>(WorkspaceId(PoolString())));
            ConsoleCommandSubmittedEvent::Emit(String("help"));
            ViewportPreviewChangedEvent::Emit(PreviewSettings{});
            EditorCommandEvent::Emit(EditorCommandIds::kWorkspaceUI);
        }
        LayoutStore layouts(EditorUserDirectory());
        ASSERT_TRUE(layouts.Save("Run", kProbeLayoutText).has_value());

        EXPECT_EQ(Snapshot(_person), before);
        EXPECT_TRUE(IsFile(run / kPreferencesFileName));
        EXPECT_TRUE(IsFile(run / kPanelsFileName));
        EXPECT_TRUE(IsFile(run / kLayoutsFolderName / "Run.ini"));
    }

    TEST_F(EditorUserFolderTest, AHiddenWindowGetsTheRunsOwnFolderToo) {
        const IntrusivePtr<SDLMainWindow> window = MakeWindow(false, true);
        ASSERT_FALSE(window->IsHeadless());
        UseWindow(window);
        const Path run = EditorUserDirectory();
        ASSERT_NO_FATAL_FAILURE(CheckRunFolder(run));
        EXPECT_TRUE(IsFolder(run));
        // A mode switch makes the editor again and must find what it stored
        EXPECT_EQ(EditorUserDirectory(), run);
    }

    TEST_F(EditorUserFolderTest, AWindowOnTheScreenAndNoWindowGetThePersonsFolder) {
        UseWindow(MakeWindow(false, false));
        EXPECT_EQ(EditorUserDirectory(), _person);
        UseWindow({});
        EXPECT_EQ(EditorUserDirectory(), _person);
    }

    TEST_F(EditorUserFolderTest, TheEnvironmentVariableWinsOverAnUnattendedWindow) {
        const Path chosen = TestTempDirectory("EditorUserFolderChosen");
        ScopedEditorVariable::Set(chosen.CStr());
        UseWindow(MakeWindow(true, false));
        EXPECT_EQ(EditorUserDirectory(), chosen);
    }

    TEST_F(EditorUserFolderTest, TheFolderOfABrowserPageStandsForThePersons) {
        SeedPersonFolder();
        const Vector<String> before = Snapshot(_person);
        const Path page = TestTempDirectory("EditorUserFolderPage");
        MakeEmptyDirectory(page);
        SetWebEditorFilesDirectoryHandler([page] { return page / "editor"; });
        UseWindow(MakeWindow(false, false));
        ASSERT_EQ(EditorUserDirectory(), page / "editor");

        // The page does not make the folder, the first save does, and the next load reads it
        EditorSettings saved(EditorUserDirectory());
        EditorPreferences preferences;
        preferences.fontScale = 1.25f;
        saved.SetPreferences(preferences);
        ASSERT_TRUE(saved.SavePreferences()) << saved.GetLastSaveError().c_str();
        EditorSettings loaded(EditorUserDirectory());
        loaded.Load();
        EXPECT_EQ(loaded.GetPreferences(), preferences);
        EXPECT_EQ(Snapshot(_person), before);

        const Path chosen = TestTempDirectory("EditorUserFolderChosen");
        ScopedEditorVariable::Set(chosen.CStr());
        EXPECT_EQ(EditorUserDirectory(), chosen);
        ScopedEditorVariable::Set(nullptr);

        // A page with no folder of its own
        SetWebEditorFilesDirectoryHandler([] { return Path(); });
        EXPECT_EQ(EditorUserDirectory(), _person);
        RemoveDirectory(page);
    }

    TEST_F(EditorUserFolderTest, TheImGuiOfAHeadlessRunHasNoIniFile) {
        if (!HasDummyVideoDriver()) {
            GTEST_SKIP() << kNoDummyVideoDriverSkip;
        }
        if (!HasSoftwareRenderDriver()) {
            GTEST_SKIP() << kNoSoftwareRenderDriverSkip;
        }
        const IntrusivePtr<SDLMainWindow> window = MakeWindow(true, false);
        ASSERT_TRUE(window->Initialize("config/SDLWindowConfig.xml")) << SDL_GetError();
        const ScopeGuard destroyWindow([&window] { window->Destroy(); });
        const IntrusivePtr<SDLRendererBackend> renderer = New<SDLRendererBackend>();
        ASSERT_TRUE(renderer->Initialize(*window)) << SDL_GetError();
        const IntrusivePtr<IRenderer> previousRenderer = CoreManager::GetRenderer();
        UseWindow(window);
        CoreManager::GetRendererManager().SetRenderer(renderer);
        const ScopeGuard destroyRenderer([&renderer, &previousRenderer] {
            CoreManager::GetRendererManager().SetRenderer(previousRenderer);
            renderer->Destroy();
        });

        const IntrusivePtr<ImGuiWidget> widget = New<ImGuiWidget>();
        XmlDeserializer deserializer;
        ASSERT_TRUE(widget->Initialize(deserializer));
        const char* const iniFile = ImGui::GetIO().IniFilename;
        // Before anything can end the case: a context that has a file writes it when the widget dies
        ImGui::GetIO().IniFilename = nullptr;
        EXPECT_EQ(iniFile, nullptr) << iniFile;
    }

    TEST_F(EditorUserFolderTest, TheReleaseRemovesOnlyTheFolderTheRunMade) {
        SeedPersonFolder();
        const Vector<String> before = Snapshot(_person);
        UseWindow(MakeWindow(true, false));
        const Path run = EditorUserDirectory();
        ASSERT_NO_FATAL_FAILURE(CheckRunFolder(run));
        WriteFile(run / kLayoutsFolderName / "Run.ini", kProbeLayoutText);

        RemoveEditorRunDirectory();
        EXPECT_FALSE(PathExists(run));
        EXPECT_EQ(Snapshot(_person), before);

        const Path chosen = TestTempDirectory("EditorUserFolderChosen");
        MakeEmptyDirectory(chosen);
        ScopedEditorVariable::Set(chosen.CStr());
        EXPECT_EQ(EditorUserDirectory(), chosen);
        RemoveEditorRunDirectory();
        EXPECT_TRUE(IsFolder(chosen));
        RemoveDirectory(chosen);

        ScopedEditorVariable::Set(nullptr);
        UseWindow(MakeWindow(false, false));
        EXPECT_EQ(EditorUserDirectory(), _person);
        RemoveEditorRunDirectory();
        EXPECT_EQ(Snapshot(_person), before);
    }

}  // namespace BECore::Tests
