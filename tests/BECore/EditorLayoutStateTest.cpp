#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/ScopedEditorVariable.h>
#include <Common/EngineEnvironment.h>
#include <Common/ImGuiHarness.h>
#include <Common/LockedFile.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/ToastRecorder.h>
#include <Events/RenderEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/EditorLayoutWidget.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/LayoutStore.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        struct StateAsset {
            const char* id;
            const char* attributes;
        };

        constexpr StateAsset kAssets[] = {
            {"Console", R"(tab="Console" command="view.console" icon="terminal" place="Bottom")"},
            {"Profiler", R"(tab="Profiler" command="view.profiler" icon="gauge" place="Bottom")"},
            {"History", R"(tab="History" command="view.history" icon="history" window="Floating")"},
            {"Todo", R"(tab="Todo" command="view.todo" icon="list-todo" place="Left")"},
        };

        class ViewportFlag : public IEditorPanel {
        public:
            ViewportFlag() : _handle(EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kViewport, *this)) {}

            [[nodiscard]] bool IsOpen() const override {
                return _open;
            }
            void SetOpen(bool open) override {
                _open = open;
            }

        private:
            bool _open = true;
            EditorPanelHandle _handle;
        };

    }  // namespace

    /// The state of the panels beside the windows of the real layout widget: what a saved layout carries, and what the folder of an older build is told
    class EditorLayoutStateTest : public ::testing::Test, public ImGuiHarness {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("EditorLayoutState");
            MakeEmptyDirectory(_directory);
            MakeEmptyDirectory(_directory / "config");
            for (const StateAsset& asset : kAssets) {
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
            Stop();
            EngineEnvironment::UseSceneManager({});
            SetDefaultEditorLayout(_defaultLayout);
            SetActiveEditorLayout(_defaultLayout);
            _variable.reset();
            RemoveDirectory(_directory);
        }

        void Start(const char* iniFile = nullptr) {
            StartImGui({.displaySize = ImVec2(1280.0f, 720.0f), .configFlags = ImGuiConfigFlags_DockingEnable, .itemIndex = false, .iniFile = iniFile});
            _widget = New<EditorLayoutWidget>();
            XmlDeserializer deserializer;
            ASSERT_TRUE(_widget->Initialize(deserializer));
            _viewport.emplace();
            for (const StateAsset& asset : kAssets) {
                IntrusivePtr<AssetPanelWidget> panel = New<AssetPanelWidget>();
                panel->SetConfigManager(_configs);
                panel->SetAsset(asset.id);
                panel->Connect();
                _panels.push_back(std::move(panel));
            }
            Settle();
        }

        void Stop() {
            _panels.clear();
            _viewport.reset();
            _widget.Reset();
            StopImGui();
        }

        void OnBeforeNewFrame() override {
            RenderEvents::ImGuiNewFrameEvent::Emit();
        }

        void OnDraw() override {
            _widget->Update();
            for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
                panel->Update();
            }
        }

        void Run(PoolString command) {
            EditorCommandEvent::Emit(command);
            Settle();
        }

        [[nodiscard]] bool IsOpen(StringView id) const {
            for (const IntrusivePtr<AssetPanelWidget>& panel : _panels) {
                if (StringView(panel->GetPanelId()) == id) {
                    return panel->IsOpen();
                }
            }
            ADD_FAILURE() << "no panel " << String(id).c_str();
            return false;
        }

        [[nodiscard]] static bool IsInFront(const char* window) {
            const ImGuiWindow* const found = ImGui::FindWindowByName(window);
            return found != nullptr && found->DockNode != nullptr && found->DockNode->VisibleWindow == found;
        }

        Path _directory;
        FileSystem _fileSystem;
        ConfigManager _configs{_fileSystem};
        Optional<ScopedEditorVariable> _variable;
        const ScopedEditorHost _host{EditorHostKind::Desktop};
        const ScopedEngineTools _tools{true};
        EditorLayoutKind _defaultLayout = EditorLayoutKind::Desktop;
        IntrusivePtr<EditorLayoutWidget> _widget;
        Optional<ViewportFlag> _viewport;
        Vector<IntrusivePtr<AssetPanelWidget>> _panels;
    };

    TEST_F(EditorLayoutStateTest, AnImGuiIniThatCannotBeReadIsNotGivenToImGuiForTheSession) {
        const Path ini = _directory / "imgui.ini";
        const String stored("[Window][Kept]\n");
        WriteFile(ini, stored);
        LockedFile lock(ini);
        if (!lock.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }
        ToastRecorder toasts;

        ASSERT_NO_FATAL_FAILURE(Start(ini.CStr()));
        lock.Unlock();

        EXPECT_EQ(ImGui::GetIO().IniFilename, nullptr);
        const auto aboutIni = [](const RecordedToast& toast) { return toast.text.find("imgui.ini") != String::npos; };
        const auto found = eastl::find_if(toasts.recorded.begin(), toasts.recorded.end(), aboutIni);
        EXPECT_EQ(eastl::count_if(toasts.recorded.begin(), toasts.recorded.end(), aboutIni), 1);
        ASSERT_NE(found, toasts.recorded.end());
        EXPECT_EQ(found->level, ToastLevel::Warning);
        Stop();
        EXPECT_EQ(ReadFile(ini), stored);
    }

    TEST_F(EditorLayoutStateTest, ALoadedLayoutOpensAndClosesThePanelsAsTheyWereWhenItWasSaved) {
        ASSERT_NO_FATAL_FAILURE(Start());
        Run(EditorCommandIds::kWorkspaceProfiling);
        Run(EditorCommandIds::kViewHistory);
        // The covered tab of the two comes forward and is the one the layout keeps selected
        Run(EditorCommandIds::kViewConsole);
        ASSERT_TRUE(IsOpen("Console"));
        ASSERT_TRUE(IsOpen("Profiler"));
        ASSERT_TRUE(IsInFront("Console###Console"));
        ASSERT_TRUE(_widget->SaveCurrentLayoutAs("mine"));

        Run(EditorCommandIds::kViewResetLayout);
        ASSERT_FALSE(IsOpen("Console"));
        ASSERT_FALSE(IsOpen("History"));

        _widget->LoadLayout("mine");
        Settle();

        EXPECT_TRUE(IsOpen("Console"));
        EXPECT_TRUE(IsOpen("Profiler"));
        EXPECT_TRUE(IsOpen("History"));
        EXPECT_TRUE(IsInFront("Console###Console"));
        EXPECT_EQ(_widget->GetActiveWorkspace(), Optional<WorkspaceId>(EditorWorkspace::Profiling));
    }

    TEST_F(EditorLayoutStateTest, ALayoutOfAnOlderBuildIsRefusedWithOneWordAndTheScreenStays) {
        ASSERT_NO_FATAL_FAILURE(Start());
        Run(EditorCommandIds::kViewConsole);
        // What an older build wrote: ImGui's text alone
        const String old(ImGui::SaveIniSettingsToMemory());
        ASSERT_TRUE(LooksLikeLayoutText(StringView(old)));
        ASSERT_TRUE(_widget->GetLayouts()->Save("old", StringView(old)));
        Run(EditorCommandIds::kViewConsole);
        Run(EditorCommandIds::kViewProfiler);
        const String screen(ImGui::SaveIniSettingsToMemory());
        LogRecorder log;
        ToastRecorder toasts;

        _widget->LoadLayout("old");
        Settle();
        LogEvent::Flush();

        EXPECT_EQ(String(ImGui::SaveIniSettingsToMemory()), screen);
        EXPECT_FALSE(IsOpen("Console"));
        EXPECT_TRUE(IsOpen("Profiler"));
        EXPECT_EQ(toasts.recorded.size(), 1u);
        EXPECT_EQ(toasts.Count(ToastLevel::Warning), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"'old'", "before panels moved to tabs"}), 1u);
    }

    TEST_F(EditorLayoutStateTest, TheFolderOfAnOlderBuildsWorkspacesIsToldOnceAndKeepsTheFile) {
        // In Phone nothing else would write panels.json, which is what keeps the word from coming back
        SetDefaultEditorLayout(EditorLayoutKind::Phone);
        WriteFile(_directory / "workspaces.json", "{}");
        ToastRecorder toasts;

        ASSERT_NO_FATAL_FAILURE(Start());
        EXPECT_EQ(toasts.recorded.size(), 1u);
        EXPECT_EQ(toasts.Count(ToastLevel::Info), 1u);
        Stop();
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(toasts.recorded.size(), 1u);
        EXPECT_EQ(toasts.Count(ToastLevel::Info), 1u);
        EXPECT_TRUE(IsFile(_directory / kPanelsFileName));
        EXPECT_EQ(ReadFile(_directory / "workspaces.json"), "{}");
    }

    TEST_F(EditorLayoutStateTest, AFirstStartInPhoneAfterAnOlderBuildLeavesTheConfiguredWorkspaceToTheFirstDesktopStart) {
        const Path product = TestTempDirectory("EditorLayoutStateProduct");
        MakeEmptyDirectory(product);
        WriteFile(product / "EditorConfig.xml", R"(<?xml version="1.0"?><root workspace="Agents" />)");
        // Open by its asset, as the Config Editor of the engine is
        WriteFile(_directory / "config" / "Console.xml", R"(<PanelAsset id="Console" title="Console" command="view.console" place="Bottom" open="true"><elements/></PanelAsset>)");
        WriteFile(_directory / "workspaces.json", "{}");
        {
            const ScopedShippedConfig config(product);
            SetDefaultEditorLayout(EditorLayoutKind::Phone);
            ASSERT_NO_FATAL_FAILURE(Start());
            Stop();
            SetDefaultEditorLayout(EditorLayoutKind::Desktop);
            ASSERT_NO_FATAL_FAILURE(Start());
        }
        RemoveDirectory(product);

        EXPECT_TRUE(IsOpen("Todo"));
        EXPECT_FALSE(IsOpen("Console"));
        EXPECT_FALSE(IsOpen("Profiler"));
        EXPECT_FALSE(IsOpen("History"));
    }

}  // namespace BECore::Tests
