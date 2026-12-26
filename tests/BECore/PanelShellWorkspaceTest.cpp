// How the panel model takes a workspace an app declares: its places and open panels, the tabs in front and pinned, the chat column and the sizes.

#include <BECore/PanelShellScreen.h>
#include <BECore/WorkspaceEntries.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr auto kScene = "SceneEditor"_intern;
        constexpr auto kFiles = "AssetBrowser"_intern;
        constexpr auto kConsole = "Console"_intern;
        constexpr auto kProfiler = "Profiler"_intern;
        constexpr auto kHistory = "History"_intern;
        constexpr auto kNotes = "Notes"_intern;  // a document's
        constexpr auto kCards = "Cards"_intern;  // a document's
        constexpr auto kLab = "Lab"_intern;

        const Vector<PanelCatalogEntry>& Panels() {
            static const Vector<PanelCatalogEntry> panels = {
                Listed(kScene, PanelPlace::Left, 1),      Listed(kFiles, PanelPlace::Left, 2),  Listed(kConsole, PanelPlace::Bottom, 3),
                Listed(kProfiler, PanelPlace::Bottom, 0), Listed(kHistory, PanelPlace::Window),
            };
            return panels;
        }

        Vector<PanelCatalogEntry> WithDocuments() {
            Vector<PanelCatalogEntry> panels = Panels();
            panels.push_back(Listed(kNotes, PanelPlace::Left));
            panels.push_back(Listed(kCards, PanelPlace::Left));
            return panels;
        }

        EditorWorkspaceEntry Lab() {
            return MakeWorkspaceEntry("Lab", {{"SceneEditor", "Left"}, {"AssetBrowser", "Left"}, {"Viewport", "Center"}, {"Console", "CenterBottom"}, {"Profiler", "CenterBottom", false}});
        }

        WorkspaceCatalog CatalogOf(const EditorWorkspaceEntry& entry) {
            WorkspaceCatalog catalog;
            EXPECT_TRUE(catalog.Add(entry));
            return catalog;
        }

        void SetPins(EditorWorkspaceEntry& entry, std::initializer_list<StringView> panels) {
            Vector<EditorWorkspacePinEntry>& pins = entry.pins.emplace();
            for (const StringView panel : panels) {
                pins.emplace_back().panel = PoolString::Intern(panel);
            }
        }

        void Take(PanelShellModel& model, Screen& screen, const WorkspaceCatalog& catalog, WorkspaceId workspace) {
            model.ApplyPreset(catalog, workspace);
            screen.Dock(model);
            (void)screen.Step(model);
            (void)screen.Step(model);
        }

        bool Holds(const Vector<PoolString>& list, PoolString id) {
            return eastl::find(list.begin(), list.end(), id) != list.end();
        }

    }  // namespace

    class PanelShellWorkspaceTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _directory = TestTempDirectory("PanelShellWorkspace");
            MakeEmptyDirectory(_directory);
        }

        void TearDown() override {
            RemoveDirectory(_directory);
        }

        /// The model of @p panels with what the folder stores
        [[nodiscard]] PanelShellModel MakeModel(const Vector<PanelCatalogEntry>& panels = Panels()) const {
            PanelShellModel model(_directory);
            (void)model.Load();
            model.SetPanels(AsSpan(panels));
            return model;
        }

        Path _directory;
    };

    TEST_F(PanelShellWorkspaceTest, TwoLeftPanelsTakeTheColumnInTurnAndTheClosedOnesArePinned) {
        const WorkspaceCatalog catalog = CatalogOf(Lab());
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        ASSERT_TRUE(model.Unpin(kFiles));

        Take(model, screen, catalog, WorkspaceId(kLab));
        EXPECT_TRUE(screen.IsOpen(kScene));
        EXPECT_FALSE(screen.IsOpen(kFiles));
        EXPECT_EQ(model.GetPlace(kFiles), PanelPlace::Left);
        EXPECT_TRUE(model.IsPinned(kFiles)) << "a closed panel is reached by its tab, so the person's unpin of it is cleared";
        EXPECT_TRUE(model.IsPinned(kProfiler));
        EXPECT_EQ(Rail(model), (Vector<PoolString>{kScene, kFiles, kConsole, kProfiler}));

        ASSERT_EQ(model.Press(kFiles), Optional<PanelPress>(PanelPress::Open));
        screen.Open(model, kFiles);
        (void)screen.Step(model);
        EXPECT_TRUE(screen.IsOpen(kFiles));
        EXPECT_FALSE(screen.IsOpen(kScene));

        ASSERT_TRUE(model.Unpin(kProfiler));
        EXPECT_FALSE(model.IsPinned(kProfiler)) << "the workspace's own pin is the person's to take away";
        ASSERT_TRUE(model.Pin(kProfiler));
        EXPECT_EQ(Rail(model).back(), kProfiler);
    }

    TEST_F(PanelShellWorkspaceTest, AListOfPinsIsEveryTabInItsOrderThenTheClosedPanels) {
        EditorWorkspaceEntry entry = Lab();
        SetPins(entry, {"Console", "History", "Notes"});
        const WorkspaceCatalog catalog = CatalogOf(entry);
        Screen screen(Panels());
        {
            PanelShellModel model = MakeModel();
            ASSERT_TRUE(model.Pin(kHistory));

            Take(model, screen, catalog, WorkspaceId(kLab));

            // The open ones without a pin follow the pinned
            EXPECT_EQ(Rail(model), (Vector<PoolString>{kConsole, kHistory, kFiles, kProfiler, kScene}));
            EXPECT_EQ(model.GetPinnedCount(), 4u);
            ASSERT_TRUE(model.Save());
        }

        // A panel the run gets later takes the workspace's word too
        PanelShellModel model = MakeModel(WithDocuments());
        EXPECT_EQ(Rail(model), (Vector<PoolString>{kConsole, kHistory, kNotes, kFiles, kProfiler, kScene}));
        EXPECT_FALSE(model.IsPinned(kCards));
    }

    TEST_F(PanelShellWorkspaceTest, AnEngineWorkspaceGivesBackTheAssetsPinsAndKeepsThePersonsUnlessAListReplacedThem) {
        const WorkspaceCatalog plain = CatalogOf(Lab());
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        ASSERT_TRUE(model.Unpin(kScene));
        ASSERT_TRUE(model.Pin(kHistory));
        Take(model, screen, plain, WorkspaceId(kLab));
        EXPECT_TRUE(model.IsPinned(kProfiler));

        Take(model, screen, plain, EditorWorkspace::Scene);
        EXPECT_FALSE(model.IsPinned(kProfiler));
        EXPECT_FALSE(model.IsPinned(kScene)) << "the person's unpin stays";
        EXPECT_TRUE(model.IsPinned(kHistory));
        EXPECT_TRUE(model.IsPinned(kFiles));

        EditorWorkspaceEntry listed = Lab();
        SetPins(listed, {});
        const WorkspaceCatalog empty = CatalogOf(listed);
        Take(model, screen, empty, WorkspaceId(kLab));
        EXPECT_FALSE(model.IsPinned(kConsole));
        EXPECT_FALSE(model.IsPinned(kHistory));

        Take(model, screen, empty, EditorWorkspace::Scene);
        EXPECT_TRUE(model.IsPinned(kScene));
        EXPECT_TRUE(model.IsPinned(kConsole));
        EXPECT_FALSE(model.IsPinned(kHistory));
    }

    TEST_F(PanelShellWorkspaceTest, ALoadedLayoutBringsItsWorkspacesPinsAndTheStartLayoutDropsThem) {
        EditorWorkspaceEntry entry = Lab();
        SetPins(entry, {"History"});
        const WorkspaceCatalog catalog = CatalogOf(entry);
        PanelShellModel model = MakeModel();
        const String before = model.AppendLayoutState("");
        model.ApplyPreset(catalog, WorkspaceId(kLab));
        const String inLab = model.AppendLayoutState("");

        ASSERT_TRUE(model.TakeLayoutState(StringView(before)));
        EXPECT_FALSE(model.IsPinned(kHistory));
        EXPECT_TRUE(model.IsPinned(kScene));

        ASSERT_TRUE(model.TakeLayoutState(StringView(inLab)));
        EXPECT_TRUE(model.IsPinned(kHistory));
        EXPECT_FALSE(model.IsPinned(kScene));

        model.ResetToStart(catalog);
        EXPECT_FALSE(model.IsPinned(kHistory));
        EXPECT_TRUE(model.IsPinned(kScene));
        EXPECT_FALSE(model.IsPinned(kProfiler));
    }

    TEST_F(PanelShellWorkspaceTest, ADeclaredWorkspaceSetsTheChatColumnAndTheSizesItSaysAndAnEnginesNone) {
        EditorWorkspaceEntry entry = Lab();
        entry.chat = false;
        entry.leftWidth = 0.4f;
        entry.centerBottomHeight = 0.5f;
        entry.rightBottomHeight = 0.6f;
        const WorkspaceCatalog catalog = CatalogOf(entry);
        PanelShellModel model = MakeModel();
        model.SetChatWidth(0.35f);

        model.ApplyPreset(catalog, WorkspaceId(kLab));
        EXPECT_FALSE(model.IsChatShown());
        EXPECT_FLOAT_EQ(model.GetLeftWidth(), 0.4f);
        EXPECT_FLOAT_EQ(model.GetBottomHeight(), 0.5f);
        EXPECT_FLOAT_EQ(model.GetRightBottomHeight(), 0.6f);
        EXPECT_FLOAT_EQ(model.GetChatWidth(), 0.35f) << "not said, so it stays the person's";

        model.SetLeftWidth(0.15f);
        model.SetChatShown(true);
        model.ApplyPreset(catalog, EditorWorkspace::Scene);
        EXPECT_TRUE(model.IsChatShown());
        EXPECT_FLOAT_EQ(model.GetLeftWidth(), 0.15f);

        EditorWorkspaceEntry shown = Lab();
        shown.chat = true;
        shown.rightWidth = 0.3f;
        model.SetChatShown(false);
        model.ApplyPreset(CatalogOf(shown), WorkspaceId(kLab));
        EXPECT_TRUE(model.IsChatShown());
        EXPECT_FLOAT_EQ(model.GetChatWidth(), 0.3f);

        model.ResetToStart(WorkspaceCatalog());
        EXPECT_FLOAT_EQ(model.GetRightBottomHeight(), kDockRightBottomHeight);
    }

    TEST_F(PanelShellWorkspaceTest, PanelsTakeTheRightColumnInTurnAndTheLeftOneStaysAsItIsAlsoAfterARestart) {
        const WorkspaceCatalog catalog = CatalogOf(MakeWorkspaceEntry("Lab", {{"SceneEditor", "Left"}, {"Viewport", "Center"}, {"History", "Right"}, {"Profiler", "Right"}}));
        {
            PanelShellModel model = MakeModel();
            Screen screen(Panels());
            Take(model, screen, catalog, WorkspaceId(kLab));
            EXPECT_TRUE(screen.IsOpen(kScene));
            EXPECT_TRUE(screen.IsOpen(kHistory));
            EXPECT_FALSE(screen.IsOpen(kProfiler));
            EXPECT_EQ(model.GetPlace(kProfiler), PanelPlace::Right);

            screen.Open(model, kProfiler);
            (void)screen.Step(model);
            EXPECT_TRUE(screen.IsOpen(kProfiler));
            EXPECT_FALSE(screen.IsOpen(kHistory));
            EXPECT_TRUE(screen.IsOpen(kScene));

            ASSERT_TRUE(model.Move(kFiles, PanelPlace::Right));
            screen.Dock(model);
            (void)screen.Step(model);
            EXPECT_TRUE(screen.IsOpen(kFiles));
            EXPECT_FALSE(screen.IsOpen(kProfiler));
            EXPECT_TRUE(screen.IsOpen(kScene)) << "a move to the right closes nothing on the left";

            // The person drags the right one over to the left, once its window has been seen on the right
            (void)screen.Step(model);
            screen.At(kFiles).place = PanelPlace::Left;
            (void)screen.Step(model);
            (void)screen.Step(model);
            EXPECT_EQ(model.GetPlace(kFiles), PanelPlace::Left);
            EXPECT_FALSE(screen.IsOpen(kScene));

            screen.Open(model, kHistory);
            (void)screen.Step(model);
            model.SetRightBottomHeight(0.7f);
            ASSERT_TRUE(model.Save());
        }

        PanelShellModel model = MakeModel();
        EXPECT_EQ(model.GetPlace(kHistory), PanelPlace::Right);
        EXPECT_EQ(model.FindOpen(kHistory), Optional<bool>(true));
        EXPECT_EQ(model.FindOpen(kFiles), Optional<bool>(true));
        EXPECT_FLOAT_EQ(model.GetRightBottomHeight(), 0.7f);
    }

    TEST_F(PanelShellWorkspaceTest, ProfilingKeepsTheProfilerUnderTheViewport) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());

        Take(model, screen, WorkspaceCatalog(), EditorWorkspace::Profiling);

        EXPECT_TRUE(screen.IsOpen(kProfiler));
        EXPECT_EQ(model.GetPlace(kProfiler), PanelPlace::Bottom);
    }

    TEST_F(PanelShellWorkspaceTest, APanelInFrontIsBroughtForwardOnceAfterTheWindowsBesideItAreThere) {
        const WorkspaceCatalog catalog =
            CatalogOf(MakeWorkspaceEntry("Lab", {{"Console", "CenterBottom", std::nullopt, true}, {"Profiler", "CenterBottom"}, {"History", "Window", std::nullopt, true}}));
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        screen.Open(model, kConsole);
        screen.At(kConsole).covered = true;

        model.ApplyPreset(catalog, WorkspaceId(kLab));
        screen.Dock(model);
        const PanelOrders first = screen.Step(model);
        ASSERT_TRUE(Holds(first.open, kProfiler));
        EXPECT_FALSE(Holds(first.front, kConsole)) << "a window that appears after would take the tab";

        const PanelOrders second = screen.Step(model);
        EXPECT_TRUE(Holds(second.front, kConsole));
        EXPECT_TRUE(Holds(second.front, kHistory));
        EXPECT_TRUE(screen.Step(model).front.empty());
    }

    TEST_F(PanelShellWorkspaceTest, ATabOwedToAPanelThatComesAfterARestartIsBroughtForwardThen) {
        const WorkspaceCatalog catalog = CatalogOf(MakeWorkspaceEntry("Lab", {{"Notes", "CenterBottom", std::nullopt, true}}));
        {
            PanelShellModel model = MakeModel();
            Screen screen(Panels());
            Take(model, screen, catalog, WorkspaceId(kLab));
            ASSERT_TRUE(model.Save());
        }
        {
            PanelShellModel model = MakeModel(WithDocuments());
            Screen screen(WithDocuments());
            const PanelOrders first = screen.Step(model);
            EXPECT_FALSE(Holds(first.front, kNotes));
            EXPECT_TRUE(Holds(screen.Step(model).front, kNotes));
            ASSERT_TRUE(model.IsChanged());
            ASSERT_TRUE(model.Save());
        }

        PanelShellModel model = MakeModel(WithDocuments());
        Screen screen(WithDocuments());
        (void)screen.Step(model);
        EXPECT_TRUE(screen.Step(model).front.empty());
    }

    TEST_F(PanelShellWorkspaceTest, ThePersonsMoveCloseUnpinAndResizeAreKeptOverARestartAndOtherDefaultsChangeNothingStored) {
        const WorkspaceCatalog catalog = CatalogOf(Lab());
        {
            PanelShellModel model = MakeModel();
            Screen screen(Panels());
            Take(model, screen, catalog, WorkspaceId(kLab));
            screen.At(kConsole).place = PanelPlace::Window;
            (void)screen.Step(model);
            screen.At(kScene).open = false;
            (void)screen.Step(model);
            ASSERT_TRUE(model.Unpin(kProfiler));
            model.SetLeftWidth(0.4f);
            ASSERT_TRUE(model.Save());
        }

        Vector<PanelCatalogEntry> changed = Panels();
        for (PanelCatalogEntry& entry : changed) {
            entry.place = PanelPlace::Bottom;
            entry.pin = 9;
        }
        PanelShellModel model = MakeModel(changed);
        Screen screen(changed);
        (void)screen.Step(model);
        (void)screen.Step(model);

        EXPECT_FALSE(model.IsChanged());
        EXPECT_EQ(model.GetPlace(kConsole), PanelPlace::Window);
        EXPECT_EQ(model.GetPlace(kFiles), PanelPlace::Left);
        EXPECT_TRUE(screen.IsOpen(kConsole));
        EXPECT_FALSE(screen.IsOpen(kScene));
        EXPECT_FALSE(model.IsPinned(kProfiler));
        EXPECT_FLOAT_EQ(model.GetLeftWidth(), 0.4f);
    }

    TEST_F(PanelShellWorkspaceTest, BackInAnEngineWorkspaceTheClosedDocumentsPanelsOpenButNoneOnAColumnAPanelHolds) {
        WorkspaceCatalog catalog = CatalogOf(MakeWorkspaceEntry("Lab", {{"SceneEditor", "Left"}, {"Notes", "Left", false}, {"Cards", "Left", false}}));
        const Array<PoolString, 2> documents = {kNotes, kCards};
        catalog.SetDocumentPanels({documents.data(), documents.size()});
        const Vector<PanelCatalogEntry> panels = WithDocuments();
        PanelShellModel model = MakeModel(panels);
        Screen screen(panels);
        Take(model, screen, catalog, WorkspaceId(kLab));
        ASSERT_FALSE(screen.IsOpen(kNotes));

        // Scene docks the Scene Editor on the left
        Take(model, screen, catalog, EditorWorkspace::Scene);
        EXPECT_TRUE(screen.IsOpen(kScene));
        EXPECT_FALSE(screen.IsOpen(kNotes));
        EXPECT_FALSE(screen.IsOpen(kCards));

        // Chat docks no panel there
        Take(model, screen, catalog, WorkspaceId(kLab));
        Take(model, screen, catalog, EditorWorkspace::Chat);
        EXPECT_TRUE(screen.IsOpen(kNotes));
        EXPECT_FALSE(screen.IsOpen(kCards));
        EXPECT_FALSE(screen.IsOpen(kScene));
    }

}  // namespace BECore::Tests
