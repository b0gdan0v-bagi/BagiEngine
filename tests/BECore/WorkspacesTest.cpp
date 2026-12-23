#include <BECore/WorkspaceEntries.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/Workspaces.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace EditorPanelIds;

        // The id of the Terminal panel that chat windows replaced
        constexpr auto kRemovedTerminal = "Terminal"_intern;
        constexpr auto kLab = "Lab"_intern;
        constexpr auto kExperiment = "Experiment"_intern;
        constexpr StringView kShownScene = "[Docking][Data]\n; the Scene screen\n";
        constexpr StringView kShownUI = "[Docking][Data]\n; the UI screen\n";

        WorkspaceState Shown(StringView layout, PoolString panel, bool open) {
            WorkspaceState state{String(layout), {}};
            state.open[panel] = open;
            return state;
        }

        /// The engine's workspaces and an app's `Lab`, which docks its own panel beside the Viewport
        WorkspaceCatalog LabCatalog() {
            WorkspaceCatalog catalog;
            catalog.Add(MakeWorkspaceEntry("Lab", {{"Experiment", "Left"}, {"Viewport", "Center"}}));
            return catalog;
        }

        /// The flag @p state lists for @p panel; nothing when it does not list it
        Optional<bool> Flag(const WorkspaceState& state, PoolString panel) {
            const auto found = state.open.find(panel);
            return found != state.open.end() ? Optional<bool>(found->second) : std::nullopt;
        }

    }  // namespace

    class WorkspacesTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _directory = TestTempDirectory("Workspaces");
            MakeEmptyDirectory(_directory);
        }

        void TearDown() override {
            RemoveDirectory(_directory);
        }

        [[nodiscard]] Path File() const {
            return _directory / kWorkspacesFileName;
        }

        [[nodiscard]] Path Copy() const {
            return _directory / "workspaces.json.bak";
        }

        Path _directory;
    };

    TEST_F(WorkspacesTest, WithNoFileTheSceneWorkspaceHasNothingStoredAndLoadWritesNone) {
        Workspaces model(_directory);
        model.Load();

        EXPECT_EQ(model.GetActive(), EditorWorkspace::Scene);
        EXPECT_FALSE(model.IsPending());
        EXPECT_EQ(model.FindStored(EditorWorkspace::Scene), nullptr);
        EXPECT_FALSE(GetFileInfo(File()));
    }

    TEST_F(WorkspacesTest, ASwitchStoresTheScreenIntoTheWorkspaceLeftAndTheWayBackAnswersIt) {
        Workspaces model(_directory);
        const WorkspaceState shown = Shown(kShownScene, kConsole, true);

        const Optional<WorkspaceState> ui = model.SwitchTo(EditorWorkspace::UI, &shown);
        ASSERT_TRUE(ui);
        EXPECT_TRUE(ui->layout.empty()) << "a workspace never left gets its ready layout";
        EXPECT_EQ(Flag(*ui, kAssetBrowser), true);
        EXPECT_EQ(Flag(*ui, kConsole), false);
        EXPECT_TRUE(model.IsPending());
        model.MarkApplied();

        const WorkspaceState uiShown = Shown(kShownUI, kConsole, false);
        const Optional<WorkspaceState> scene = model.SwitchTo(EditorWorkspace::Scene, &uiShown);
        ASSERT_TRUE(scene);
        EXPECT_EQ(StringView(scene->layout), kShownScene);
        EXPECT_EQ(Flag(*scene, kConsole), true);
        EXPECT_EQ(Flag(*scene, kViewport), std::nullopt) << "the stored map says nothing about a panel it does not list";
    }

    TEST_F(WorkspacesTest, WhileAnAnswerWaitsAFurtherSwitchOnlyRetargetsAndStoresNothing) {
        Workspaces model(_directory);
        const WorkspaceState shown = Shown(kShownScene, kConsole, true);
        ASSERT_TRUE(model.SwitchTo(EditorWorkspace::UI, &shown));

        // The screen still shows Scene, so none of this is the UI's
        const WorkspaceState stale = Shown(kShownUI, kConsole, false);
        ASSERT_TRUE(model.SwitchTo(EditorWorkspace::Profiling, &stale));
        model.StoreLayout(kShownUI);
        EXPECT_FALSE(model.NoteOpen(kConsole, false));

        EXPECT_EQ(model.GetActive(), EditorWorkspace::Profiling);
        EXPECT_EQ(model.FindStored(EditorWorkspace::UI), nullptr);
        EXPECT_EQ(model.FindStored(EditorWorkspace::Profiling), nullptr);
        ASSERT_NE(model.FindStored(EditorWorkspace::Scene), nullptr);
        EXPECT_EQ(StringView(model.FindStored(EditorWorkspace::Scene)->layout), kShownScene);
    }

    TEST_F(WorkspacesTest, ASwitchToTheActiveWorkspaceDoesNothing) {
        Workspaces model(_directory);
        const WorkspaceState shown = Shown(kShownScene, kConsole, true);

        EXPECT_FALSE(model.SwitchTo(EditorWorkspace::Scene, &shown));
        EXPECT_FALSE(model.IsPending());
        EXPECT_EQ(model.FindStored(EditorWorkspace::Scene), nullptr);
    }

    TEST_F(WorkspacesTest, AStoreKeepsWhatItHadOfAPanelThatIsNotAlive) {
        Workspaces model(_directory);
        EXPECT_FALSE(model.NoteOpen(kGenerate, true));
        const WorkspaceState shown = Shown(kShownScene, kConsole, true);
        ASSERT_TRUE(model.SwitchTo(EditorWorkspace::UI, &shown));

        EXPECT_EQ(Flag(*model.FindStored(EditorWorkspace::Scene), kGenerate), true);
    }

    TEST_F(WorkspacesTest, OnlyAChangedFlagIsAChange) {
        Workspaces model(_directory);

        EXPECT_FALSE(model.NoteOpen(kConsole, false)) << "the first note of a panel";
        EXPECT_FALSE(model.NoteOpen(kConsole, false));
        EXPECT_TRUE(model.NoteOpen(kConsole, true));
        EXPECT_EQ(Flag(*model.FindStored(EditorWorkspace::Scene), kConsole), true);
    }

    TEST_F(WorkspacesTest, ResetForgetsTheActiveWorkspaceAloneAndAnswersItsReadyState) {
        Workspaces model(_directory);
        const WorkspaceState shown = Shown(kShownScene, kConsole, true);
        ASSERT_TRUE(model.SwitchTo(EditorWorkspace::UI, &shown));
        model.MarkApplied();
        model.StoreLayout(kShownUI);

        const WorkspaceState ready = model.Reset();

        EXPECT_TRUE(ready.layout.empty());
        EXPECT_EQ(Flag(ready, kAssetBrowser), true);
        EXPECT_EQ(Flag(ready, kProfiler), false);
        EXPECT_TRUE(model.IsPending());
        EXPECT_EQ(model.FindStored(EditorWorkspace::UI), nullptr);
        EXPECT_NE(model.FindStored(EditorWorkspace::Scene), nullptr);
    }

    TEST_F(WorkspacesTest, AStoredTextWithNoDockTreeGivesTheReadyState) {
        Workspaces model(_directory);
        const WorkspaceState shown = Shown("[Window][Viewport]\n", kConsole, true);
        ASSERT_TRUE(model.SwitchTo(EditorWorkspace::UI, &shown));
        model.MarkApplied();

        const Optional<WorkspaceState> scene = model.SwitchTo(EditorWorkspace::Scene, nullptr);

        ASSERT_TRUE(scene);
        EXPECT_TRUE(scene->layout.empty());
        EXPECT_EQ(Flag(*scene, kConsole), false);
    }

    TEST_F(WorkspacesTest, AStoredLayoutGetsTheNewWindowNames) {
        Workspaces model(_directory);
        model.LoadLayout("[Window][Config Editor]\nDockId=0x1,0\n\n[Docking][Data]\n");

        const WorkspaceState state = model.Restore();

        EXPECT_NE(state.layout.find("[Window][ConfigEditor]"), String::npos) << state.layout.c_str();
    }

    TEST_F(WorkspacesTest, TheNextRunReadsTheActiveWorkspaceAndWhatWasStored) {
        {
            Workspaces model(_directory);
            const WorkspaceState shown = Shown(kShownScene, kConsole, true);
            ASSERT_TRUE(model.SwitchTo(EditorWorkspace::Animation, &shown));
            model.MarkApplied();
            EXPECT_FALSE(model.NoteOpen(kProfiler, true));
            ASSERT_TRUE(model.Save());
        }
        Workspaces model(_directory);
        model.Load();

        EXPECT_EQ(model.GetActive(), EditorWorkspace::Animation);
        const WorkspaceState* const scene = model.FindStored(EditorWorkspace::Scene);
        ASSERT_NE(scene, nullptr);
        EXPECT_EQ(StringView(scene->layout), kShownScene);
        EXPECT_EQ(Flag(*scene, kConsole), true);
        // Only flags are stored of the active one: its ready layout stands in, with those flags over the ready ones
        const WorkspaceState animation = model.Restore();
        EXPECT_TRUE(animation.layout.empty());
        EXPECT_EQ(Flag(animation, kProfiler), true);
        EXPECT_EQ(Flag(animation, kAssetBrowser), true);
    }

    TEST_F(WorkspacesTest, TheAgentsWorkspaceIsActiveAndStoredLikeTheOthers) {
        WriteFile(File(), R"({"active": "Agents", "workspaces": {"Agents": {"open": {"Console": true}}}})");
        Workspaces model(_directory);
        model.Load();

        EXPECT_EQ(model.GetActive(), EditorWorkspace::Agents);
        const WorkspaceState* const stored = model.FindStored(EditorWorkspace::Agents);
        ASSERT_NE(stored, nullptr);
        EXPECT_EQ(Flag(*stored, kConsole), true);

        ASSERT_TRUE(model.NoteOpen(kConsole, false));
        ASSERT_TRUE(model.Save());
        const String saved = ReadFile(File());
        EXPECT_NE(saved.find("\"active\": \"Agents\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("\"Agents\": {"), String::npos) << saved.c_str();
    }

    TEST_F(WorkspacesTest, TheChatWorkspaceIsActiveFromTheFileAndItsReadyStateOpensOnlyTheViewport) {
        WriteFile(File(), R"({"active": "Chat"})");
        Workspaces model(_directory);
        model.Load();
        EXPECT_EQ(model.GetActive(), EditorWorkspace::Chat);

        const WorkspaceState ready = MakeReadyState(EditorWorkspace::Chat);
        for (const WorkspacePanel& panel : GetWorkspacePanels()) {
            EXPECT_EQ(Flag(ready, panel.id), panel.id == kViewport) << panel.id.ToStringView().data();
        }
        const ReadyWorkspace& chat = GetReadyWorkspace(EditorWorkspace::Chat);
        ASSERT_TRUE(chat.chatSlot);
        EXPECT_EQ(*chat.chatSlot, WorkspaceSlot::Left);
        EXPECT_FALSE(GetReadyWorkspace(EditorWorkspace::Agents).chatSlot);
    }

    TEST_F(WorkspacesTest, AFileOfABuildBeforeTheAgentsWorkspaceHasNothingStoredForItAndGivesItsReadyState) {
        WriteFile(File(), R"({"active": "Scene", "workspaces": {"Scene": {"open": {"Console": true}}}})");
        Workspaces model(_directory);
        model.Load();

        EXPECT_EQ(model.FindStored(EditorWorkspace::Agents), nullptr);
        const Optional<WorkspaceState> agents = model.SwitchTo(EditorWorkspace::Agents, nullptr);
        ASSERT_TRUE(agents);
        EXPECT_TRUE(agents->layout.empty());
        EXPECT_EQ(Flag(*agents, kTodo), true);
        EXPECT_EQ(Flag(*agents, kViewport), true);
        EXPECT_EQ(Flag(*agents, kRemovedTerminal), std::nullopt) << "the Terminal panel is gone: chat windows are no workspace panels";
    }

    TEST_F(WorkspacesTest, AnOpenFlagOfThePanelThatNoLongerExistsLoadsWithoutAWarningAndIsKeptOnSave) {
        WriteFile(File(), R"({"active": "Agents", "workspaces": {"Agents": {"open": {"Todo": true, "Terminal": true}}}})");
        const LogRecorder log;
        Workspaces model(_directory);
        model.Load();
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Editor settings"}), 0u);

        const WorkspaceState* const stored = model.FindStored(EditorWorkspace::Agents);
        ASSERT_NE(stored, nullptr);
        EXPECT_EQ(Flag(*stored, kTodo), true);
        for (const WorkspacePanel& panel : GetWorkspacePanels()) {
            EXPECT_NE(panel.id.ToStringView(), "Terminal");
        }
        ASSERT_TRUE(model.NoteOpen(kTodo, false));
        ASSERT_TRUE(model.Save());
        EXPECT_NE(ReadFile(File()).find("\"Terminal\": true"), String::npos) << "an id this build does not know is written back";
    }

    TEST_F(WorkspacesTest, AFirstStartShowsTheWorkspaceTheProductAsksForAndAStoredChoiceWins) {
        Workspaces fresh(_directory);
        fresh.Load(EditorWorkspace::Agents);
        EXPECT_EQ(fresh.GetActive(), EditorWorkspace::Agents) << "no file";
        EXPECT_FALSE(PathExists(File())) << "Load never writes";

        WriteFile(File(), R"({"workspaces": {"Scene": {"open": {"Console": true}}}})");
        Workspaces noActive(_directory);
        noActive.Load(EditorWorkspace::Agents);
        EXPECT_EQ(noActive.GetActive(), EditorWorkspace::Agents) << "a file with no active";

        WriteFile(File(), R"({"active": "Profiling"})");
        Workspaces stored(_directory);
        stored.Load(EditorWorkspace::Agents);
        EXPECT_EQ(stored.GetActive(), EditorWorkspace::Profiling);
    }

    TEST_F(WorkspacesTest, WhatThisBuildDoesNotKnowSurvivesASaveAndAReset) {
        WriteFile(File(), R"({"active": "Scene", "later": [1, 2], "workspaces": {
            "Scene": {"open": {"Plugin": true}, "pinned": "yes"},
            "Debugging": {"layout": "x"}}})");
        Workspaces model(_directory);
        model.Load();
        static_cast<void>(model.Reset());
        ASSERT_TRUE(model.Save());

        const String saved = ReadFile(File());
        EXPECT_NE(saved.find("\"later\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("\"pinned\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("\"Debugging\""), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find("\"Plugin\""), String::npos) << "the reset forgets the open flags";
    }

    TEST_F(WorkspacesTest, AnUnknownPanelOfTheFileIsKept) {
        WriteFile(File(), R"({"workspaces": {"Scene": {"open": {"Plugin": true}}}})");
        Workspaces model(_directory);
        model.Load();
        ASSERT_TRUE(model.Save());

        Workspaces again(_directory);
        again.Load();
        ASSERT_NE(again.FindStored(EditorWorkspace::Scene), nullptr);
        EXPECT_EQ(Flag(*again.FindStored(EditorWorkspace::Scene), "Plugin"_intern), true);
    }

    TEST_F(WorkspacesTest, AFileThatDoesNotParseGivesTheDefaultsAndTheFirstSaveKeepsIt) {
        WriteFile(File(), "{ not json");
        Workspaces model(_directory);
        model.Load();

        EXPECT_EQ(model.GetActive(), EditorWorkspace::Scene);
        EXPECT_EQ(ReadFile(File()), "{ not json") << "Load never writes";
        ASSERT_TRUE(model.Save());
        EXPECT_EQ(ReadFile(_directory / "workspaces.json.bad"), "{ not json");
        model.LoadLayout(kShownUI);
        ASSERT_TRUE(model.Save());
        EXPECT_FALSE(PathExists(Copy()));
    }

    TEST_F(WorkspacesTest, AValueOfAWrongTypeGivesItsDefault) {
        WriteFile(File(), R"({"active": 3, "workspaces": {"Scene": {"layout": 7, "open": {"Console": "yes", "Profiler": true}}, "UI": []}})");
        Workspaces model(_directory);
        model.Load();

        EXPECT_EQ(model.GetActive(), EditorWorkspace::Scene);
        EXPECT_EQ(model.FindStored(EditorWorkspace::UI), nullptr);
        const WorkspaceState* const scene = model.FindStored(EditorWorkspace::Scene);
        ASSERT_NE(scene, nullptr);
        EXPECT_TRUE(scene->layout.empty());
        EXPECT_EQ(Flag(*scene, kConsole), std::nullopt);
        EXPECT_EQ(Flag(*scene, kProfiler), true);
    }

    TEST_F(WorkspacesTest, TheCopyHoldsTheFileAsTheInstanceFoundItThroughLaterSaves) {
        constexpr StringView kFound = R"({"version":1,"active":"UI","workspaces":{}})";
        WriteFile(File(), kFound);
        Workspaces model(_directory);
        model.Load();

        model.LoadLayout(kShownScene);
        ASSERT_TRUE(model.Save());
        const String first = ReadFile(File());
        model.LoadLayout(kShownUI);
        ASSERT_TRUE(model.Save());

        ASSERT_NE(ReadFile(File()), first);
        EXPECT_EQ(ReadFile(Copy()), kFound);
    }

    TEST_F(WorkspacesTest, ASaveThatChangesNothingMakesNoCopyAndLeavesItDue) {
        {
            Workspaces first(_directory);
            first.LoadLayout(kShownScene);
            ASSERT_TRUE(first.Save());
            first.LoadLayout(kShownUI);
            ASSERT_TRUE(first.Save());
        }
        // A file the instance made itself is nothing it found
        EXPECT_FALSE(PathExists(Copy()));
        const String found = ReadFile(File());

        Workspaces model(_directory);
        model.Load();
        ASSERT_TRUE(model.Save());
        EXPECT_FALSE(PathExists(Copy()));
        model.LoadLayout(kShownScene);
        ASSERT_TRUE(model.Save());
        EXPECT_EQ(ReadFile(Copy()), found);
    }

    TEST_F(WorkspacesTest, WithoutAFolderItWorksInMemory) {
        Workspaces model{Path()};
        model.Load();
        const WorkspaceState shown = Shown(kShownScene, kConsole, true);
        ASSERT_TRUE(model.SwitchTo(EditorWorkspace::UI, &shown));
        model.MarkApplied();

        EXPECT_FALSE(model.Save());
        const Optional<WorkspaceState> scene = model.SwitchTo(EditorWorkspace::Scene, nullptr);
        ASSERT_TRUE(scene);
        EXPECT_EQ(StringView(scene->layout), kShownScene);
    }

    TEST_F(WorkspacesTest, AnAppsWorkspaceIsStoredByItsNameAndTheNextRunShowsIt) {
        {
            Workspaces model(_directory, LabCatalog());
            model.Load();
            const WorkspaceState shown = Shown(kShownScene, kConsole, true);
            const Optional<WorkspaceState> lab = model.SwitchTo(WorkspaceId(kLab), &shown);
            ASSERT_TRUE(lab);
            EXPECT_EQ(Flag(*lab, kExperiment), true);
            EXPECT_EQ(Flag(*lab, kConsole), false);
            model.MarkApplied();
            model.StoreLayout(kShownUI);
            static_cast<void>(model.NoteOpen(kExperiment, false));
            ASSERT_TRUE(model.Save());
        }

        Workspaces model(_directory, LabCatalog());
        model.Load();

        EXPECT_EQ(model.GetActive(), WorkspaceId(kLab));
        const WorkspaceState* const stored = model.FindStored(WorkspaceId(kLab));
        ASSERT_NE(stored, nullptr);
        EXPECT_EQ(StringView(stored->layout), kShownUI);
        EXPECT_EQ(Flag(*stored, kExperiment), false);

        const WorkspaceState ready = model.Reset();
        EXPECT_EQ(Flag(ready, kExperiment), true);
        EXPECT_EQ(Flag(ready, kConsole), false);
        EXPECT_EQ(model.FindStored(WorkspaceId(kLab)), nullptr);
    }

    TEST_F(WorkspacesTest, AWorkspaceTheAppNoLongerDeclaresIsKeptInTheFile) {
        WriteFile(File(), R"({"active": "Lab", "workspaces": {"Lab": {"open": {"Experiment": false}}}})");
        Workspaces without(_directory);
        without.Load();

        EXPECT_EQ(without.GetActive(), EditorWorkspace::Scene);
        EXPECT_FALSE(without.SwitchTo(WorkspaceId(kLab), nullptr)) << "no workspace of this editor";
        ASSERT_TRUE(without.Save());

        Workspaces declared(_directory, LabCatalog());
        declared.Load();
        const WorkspaceState* const stored = declared.FindStored(WorkspaceId(kLab));
        ASSERT_NE(stored, nullptr);
        EXPECT_EQ(Flag(*stored, kExperiment), false);
    }

    TEST_F(WorkspacesTest, EveryPanelAReadyDefinitionOpensHasADockSlotAndAWindowName) {
        for (const EditorWorkspace workspace : EnumUtils<EditorWorkspace>::Values()) {
            const WorkspaceState state = MakeReadyState(workspace);
            EXPECT_EQ(state.open.size(), GetWorkspacePanels().size()) << "a ready definition docks only panels of the table";
            EXPECT_EQ(Flag(state, kViewport), true);
            size_t open = 0;
            for (const auto& [panel, isOpen] : state.open) {
                open += isOpen ? 1 : 0;
            }
            EXPECT_EQ(open, GetReadyWorkspace(workspace).docks.size()) << "one dock slot per open panel";
        }
    }

}  // namespace BECore::Tests
