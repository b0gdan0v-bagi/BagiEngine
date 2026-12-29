#include <BECore/PanelShellScreen.h>
#include <BECore/WorkspaceEntries.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr auto kScene = "SceneEditor"_intern;
        constexpr auto kFiles = "AssetBrowser"_intern;
        constexpr auto kConsole = "Console"_intern;
        constexpr auto kProfiler = "Profiler"_intern;
        constexpr auto kHistory = "History"_intern;
        constexpr auto kTodo = "Todo"_intern;
        constexpr auto kOwn = "Experiment"_intern;  // a panel of an app that no workspace names

        const Vector<PanelCatalogEntry>& Panels() {
            static const Vector<PanelCatalogEntry> panels = {
                Listed(kConsole, PanelPlace::Bottom, 5), Listed(kScene, PanelPlace::Left, 1), Listed(kFiles, PanelPlace::Left, 2), Listed(kProfiler, PanelPlace::Bottom),
                Listed(kHistory, PanelPlace::Window),    Listed(kTodo, PanelPlace::Left, 7),  Listed(kOwn, PanelPlace::Bottom),
            };
            return panels;
        }

    }  // namespace

    class PanelShellModelTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _directory = TestTempDirectory("PanelShellModel");
            MakeEmptyDirectory(_directory);
        }

        void TearDown() override {
            RemoveDirectory(_directory);
        }

        /// A model that has its panels and nothing stored
        [[nodiscard]] static PanelShellModel MakeModel(Path directory = {}) {
            PanelShellModel model(std::move(directory));
            (void)model.Load();
            model.SetPanels(AsSpan(Panels()));
            return model;
        }

        [[nodiscard]] Path File() const {
            return _directory / kPanelsFileName;
        }

        Path _directory;
    };

    TEST_F(PanelShellModelTest, APanelThatTurnsOpenOnTheLeftClosesTheOtherLeftOneAndNoOther) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        screen.Open(model, kConsole);
        screen.Open(model, kScene);

        screen.Open(model, kFiles);

        EXPECT_TRUE(screen.IsOpen(kFiles));
        EXPECT_FALSE(screen.IsOpen(kScene));
        EXPECT_TRUE(screen.IsOpen(kConsole));
        EXPECT_EQ(model.FindOpen(kScene), Optional<bool>(false));

        screen.Open(model, kScene);
        EXPECT_TRUE(screen.IsOpen(kScene));
        EXPECT_FALSE(screen.IsOpen(kFiles));
    }

    TEST_F(PanelShellModelTest, AWindowThePersonDragsElsewhereIsRememberedThereAndTakesTheLeftColumnFromItsPanel) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        screen.Open(model, kScene);
        screen.Open(model, kConsole);

        screen.At(kConsole).place = PanelPlace::Left;
        (void)screen.Step(model);

        EXPECT_EQ(model.GetPlace(kConsole), PanelPlace::Left);
        EXPECT_FALSE(screen.IsOpen(kScene));

        screen.At(kConsole).place = PanelPlace::Window;
        (void)screen.Step(model);
        screen.At(kConsole).open = false;
        (void)screen.Step(model);
        EXPECT_EQ(model.GetPlace(kConsole), PanelPlace::Window);
    }

    TEST_F(PanelShellModelTest, APanelThatOpensUnderTheViewportComesToTheFrontButNoneAtTheFirstLook) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        screen.At(kConsole).open = true;
        EXPECT_TRUE(screen.Step(model).front.empty());

        screen.At(kProfiler).open = true;
        screen.At(kProfiler).covered = true;
        const PanelOrders orders = screen.Step(model);

        ASSERT_EQ(orders.front.size(), 1u);
        EXPECT_EQ(orders.front[0], kProfiler);
    }

    TEST_F(PanelShellModelTest, APressOpensAClosedPanelBringsACoveredOneForwardAndClosesTheOneInFront) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        (void)screen.Step(model);
        EXPECT_EQ(model.Press(kConsole), Optional<PanelPress>(PanelPress::Open));

        screen.Open(model, kConsole);
        EXPECT_EQ(model.Press(kConsole), Optional<PanelPress>(PanelPress::Close));

        screen.At(kConsole).covered = true;
        (void)screen.Step(model);
        EXPECT_EQ(model.Press(kConsole), Optional<PanelPress>(PanelPress::Front));

        screen.Open(model, kHistory);
        screen.At(kHistory).covered = true;
        (void)screen.Step(model);
        EXPECT_EQ(model.Press(kHistory), Optional<PanelPress>(PanelPress::Close)) << "a window of its own has no tab over it";

        EXPECT_FALSE(model.Press("Nobody"_intern));
    }

    TEST_F(PanelShellModelTest, TheRailHasThePinnedPanelsOfThisRunByPinAndThenTheOpenOnesInTheOrderTheyOpened) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        const Vector<PoolString> pinned = {kScene, kFiles, kConsole, kTodo};
        EXPECT_EQ(Rail(model), pinned);

        screen.Open(model, kProfiler);
        screen.Open(model, kConsole);
        screen.Open(model, kHistory);
        EXPECT_EQ(Rail(model), (Vector<PoolString>{kScene, kFiles, kConsole, kTodo, kProfiler, kHistory}));

        screen.At(kProfiler).open = false;
        (void)screen.Step(model);
        screen.Open(model, kProfiler);
        EXPECT_EQ(Rail(model), (Vector<PoolString>{kScene, kFiles, kConsole, kTodo, kHistory, kProfiler}));

        const Vector<PanelCatalogEntry> browser = {Listed(kScene, PanelPlace::Left, 1), Listed(kConsole, PanelPlace::Bottom, 5)};
        model.SetPanels(AsSpan(browser));
        EXPECT_EQ(Rail(model), (Vector<PoolString>{kScene, kConsole}));
    }

    TEST_F(PanelShellModelTest, ARestartBringsBackPlacesOpenPanelsTheirOrderTheSizesAndTheChatColumn) {
        {
            PanelShellModel model = MakeModel(_directory);
            Screen screen(Panels());
            screen.Open(model, kHistory);
            screen.Open(model, kProfiler);
            screen.At(kProfiler).place = PanelPlace::Left;
            (void)screen.Step(model);
            model.SetLeftWidth(0.4f);
            model.SetBottomHeight(0.5f);
            model.SetChatWidth(0.35f);
            model.SetChatShown(false);
            EXPECT_TRUE(model.IsChanged());
            ASSERT_TRUE(model.Save());
            EXPECT_FALSE(model.IsChanged());
        }

        PanelShellModel model(_directory);
        ASSERT_TRUE(model.Load());
        model.SetPanels(AsSpan(Panels()));
        Screen screen(Panels());
        screen.At(kScene).open = true;  // as its asset says, while nothing is stored of it
        (void)screen.Step(model);

        EXPECT_TRUE(screen.IsOpen(kHistory));
        EXPECT_TRUE(screen.IsOpen(kProfiler));
        EXPECT_EQ(screen.At(kProfiler).place, PanelPlace::Left);
        EXPECT_FALSE(screen.IsOpen(kScene)) << "stored as closed";
        EXPECT_EQ(Rail(model), (Vector<PoolString>{kScene, kFiles, kConsole, kTodo, kHistory, kProfiler}));
        EXPECT_FLOAT_EQ(model.GetLeftWidth(), 0.4f);
        EXPECT_FLOAT_EQ(model.GetBottomHeight(), 0.5f);
        EXPECT_FLOAT_EQ(model.GetChatWidth(), 0.35f);
        EXPECT_FALSE(model.IsChatShown());
    }

    TEST_F(PanelShellModelTest, LoadWithNoFileIsAFirstStartThatWritesNoneAndASteadyScreenChangesNothing) {
        PanelShellModel model(_directory);
        EXPECT_FALSE(model.Load());
        model.SetPanels(AsSpan(Panels()));
        Screen screen(Panels());
        screen.At(kScene).open = true;
        (void)screen.Step(model);
        (void)screen.Step(model);

        EXPECT_FALSE(model.IsChanged());
        EXPECT_FALSE(GetFileInfo(File()));

        PanelShellModel memory = MakeModel();
        EXPECT_FALSE(memory.Save());
    }

    TEST_F(PanelShellModelTest, UnknownKeysAreKeptAndAValueOfAWrongTypeGivesTheDefault) {
        WriteFile(File(), R"({"future": 1, "chat": "yes", "leftWidth": "wide", "bottomHeight": 7, "chatWidth": 1e999, "panels": {
            "Console": {"open": "yes", "place": "Default", "pin": -1, "colour": "red"}, "Later": {"open": true}, "Broken": 3}})");

        PanelShellModel model(_directory);
        ASSERT_TRUE(model.Load());
        model.SetPanels(AsSpan(Panels()));

        EXPECT_TRUE(model.IsChatShown());
        EXPECT_FLOAT_EQ(model.GetLeftWidth(), kDockLeftWidth);
        EXPECT_FLOAT_EQ(model.GetBottomHeight(), kMaxDockShare);
        EXPECT_FLOAT_EQ(model.GetChatWidth(), kMaxDockShare);
        EXPECT_FALSE(model.FindOpen(kConsole));
        EXPECT_EQ(model.GetPlace(kConsole), PanelPlace::Bottom);
        EXPECT_EQ(Rail(model), (Vector<PoolString>{kScene, kFiles, kConsole, kTodo}));

        ASSERT_TRUE(model.Save());
        const String saved = ReadFile(File());
        EXPECT_NE(saved.find("\"future\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("\"colour\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("\"Later\""), String::npos) << saved.c_str();
    }

    TEST_F(PanelShellModelTest, AFileThatDoesNotParseGivesAFirstStartAndTheFirstSaveKeepsItAside) {
        WriteFile(File(), "{ not json");

        PanelShellModel model(_directory);
        EXPECT_FALSE(model.Load());
        ASSERT_TRUE(model.Save());

        EXPECT_EQ(ReadFile(_directory / "panels.json.bad"), "{ not json");
    }

    TEST_F(PanelShellModelTest, APanelThisRunDoesNotHaveKeepsItsStoredState) {
        WriteFile(File(), R"({"order": ["Todo"], "panels": {"Todo": {"open": true, "place": "Window"}}})");
        const Vector<PanelCatalogEntry> browser = {Listed(kConsole, PanelPlace::Bottom, 5)};

        PanelShellModel model(_directory);
        ASSERT_TRUE(model.Load());
        model.SetPanels(AsSpan(browser));
        Screen screen(browser);
        screen.Open(model, kConsole);
        ASSERT_TRUE(model.Save());

        PanelShellModel desktop(_directory);
        ASSERT_TRUE(desktop.Load());
        desktop.SetPanels(AsSpan(Panels()));
        EXPECT_EQ(desktop.FindOpen(kTodo), Optional<bool>(true));
        EXPECT_EQ(desktop.GetPlace(kTodo), PanelPlace::Window);
    }

    TEST_F(PanelShellModelTest, WhatAFileStoresOfARetiredPanelIsDroppedAndAskedForOnce) {
        WriteFile(File(), R"({"order": ["ConfigEditor"], "panels": {"ConfigEditor": {"open": true, "place": "Left", "pin": 3}}})");
        PanelShellModel model(_directory);
        ASSERT_TRUE(model.Load());
        model.SetPanels(AsSpan(Panels()));

        EXPECT_FALSE(model.FindOpen("ConfigEditor"_intern).has_value());
        EXPECT_TRUE(model.TakeRetiredNotice().has_value());
        EXPECT_FALSE(model.TakeRetiredNotice().has_value());
        EXPECT_TRUE(model.IsChanged()) << "the file is to be written without it";
        ASSERT_TRUE(model.Save());
        EXPECT_EQ(ReadFile(File()).find("ConfigEditor"), String::npos);

        PanelShellModel again(_directory);
        ASSERT_TRUE(again.Load());
        EXPECT_FALSE(again.TakeRetiredNotice().has_value());
    }

    TEST_F(PanelShellModelTest, ALayoutThatNamesARetiredPanelIsTakenWithoutIt) {
        PanelShellModel model = MakeModel(_directory);
        EXPECT_FALSE(model.TakeRetiredNotice().has_value());

        ASSERT_TRUE(model.TakeLayoutState("[PanelShell][State]\nState={\"panels\":{\"ConfigEditor\":{\"open\":true}},\"front\":[\"ConfigEditor\"]}\n"));

        EXPECT_TRUE(model.TakeRetiredNotice().has_value());
        EXPECT_FALSE(model.FindOpen("ConfigEditor"_intern).has_value());
        const String saved = model.AppendLayoutState("");
        EXPECT_EQ(saved.find("ConfigEditor"), String::npos) << saved.c_str();
    }

    TEST_F(PanelShellModelTest, APresetGivesEveryPanelItsPlaceAndClosesWhatItsReadyStateListsAsClosed) {
        WorkspaceCatalog catalog;
        ASSERT_TRUE(catalog.Add(MakeWorkspaceEntry("Lab", {{"SceneEditor", "Left"}, {"Todo", "Left"}, {"Viewport", "Center"}, {"History", "CenterBottom"}, {"Profiler", "Window"}})));
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        screen.Open(model, kOwn);
        screen.Open(model, kConsole);

        model.ApplyPreset(catalog, WorkspaceId("Lab"_intern));
        screen.Dock(model);
        (void)screen.Step(model);

        EXPECT_TRUE(screen.IsOpen(kScene));
        EXPECT_EQ(model.GetPlace(kScene), PanelPlace::Left);
        EXPECT_FALSE(screen.IsOpen(kTodo));
        EXPECT_EQ(model.GetPlace(kTodo), PanelPlace::Left);
        EXPECT_TRUE(screen.IsOpen(kHistory));
        EXPECT_EQ(model.GetPlace(kHistory), PanelPlace::Bottom);
        EXPECT_TRUE(screen.IsOpen(kProfiler));
        EXPECT_EQ(model.GetPlace(kProfiler), PanelPlace::Window);
        EXPECT_FALSE(screen.IsOpen(kConsole));
        EXPECT_TRUE(screen.IsOpen(kOwn)) << "a panel no ready state lists stays";
        EXPECT_EQ(model.GetPreset(), "Lab"_intern);
    }

    TEST_F(PanelShellModelTest, APresetWithALeftPanelClosesTheOtherPanelThatStandsThere) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        screen.Open(model, kOwn);
        screen.At(kOwn).place = PanelPlace::Left;
        (void)screen.Step(model);

        model.ApplyPreset(WorkspaceCatalog(), EditorWorkspace::Agents);
        (void)screen.Step(model);
        (void)screen.Step(model);

        EXPECT_TRUE(screen.IsOpen(kTodo));
        EXPECT_FALSE(screen.IsOpen(kOwn));
    }

    TEST_F(PanelShellModelTest, TheStartLayoutClosesTheEnginePanelsForgetsPlacesAndSizesAndNamesNoPreset) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        screen.Open(model, kOwn);
        screen.Open(model, kConsole);
        screen.At(kConsole).place = PanelPlace::Window;
        (void)screen.Step(model);
        model.SetLeftWidth(0.5f);
        model.SetChatShown(false);

        model.ResetToStart(WorkspaceCatalog());
        (void)screen.Step(model);

        EXPECT_FALSE(screen.IsOpen(kConsole));
        EXPECT_TRUE(screen.IsOpen(kOwn));
        EXPECT_EQ(model.GetPlace(kConsole), PanelPlace::Bottom);
        EXPECT_FLOAT_EQ(model.GetLeftWidth(), kDockLeftWidth);
        EXPECT_TRUE(model.IsChatShown());
        EXPECT_TRUE(model.GetPreset().Empty());
    }

    TEST_F(PanelShellModelTest, TheStartLayoutClosesTheWindowsOfTheirOwnThatAPersonOpenedToo) {
        Vector<PanelCatalogEntry> panels = Panels();
        for (PanelCatalogEntry& entry : panels) {
            if (entry.id == kHistory) {
                entry.command = "view.history";
            }
        }
        PanelShellModel model(_directory);
        model.SetPanels(AsSpan(panels));
        Screen screen(panels);
        screen.Open(model, kHistory);
        screen.Open(model, kOwn);

        model.ResetToStart(WorkspaceCatalog());
        (void)screen.Step(model);

        EXPECT_FALSE(screen.IsOpen(kHistory));
        EXPECT_TRUE(screen.IsOpen(kOwn)) << "a document's panel comes and goes with its document";
    }

    TEST_F(PanelShellModelTest, TheChatPresetShowsAHiddenChatColumnAndAnotherPresetLeavesIt) {
        PanelShellModel model = MakeModel();
        model.SetChatShown(false);

        model.ApplyPreset(WorkspaceCatalog(), EditorWorkspace::Agents);
        EXPECT_FALSE(model.IsChatShown());

        model.ApplyPreset(WorkspaceCatalog(), EditorWorkspace::Chat);
        EXPECT_TRUE(model.IsChatShown());
    }

    TEST_F(PanelShellModelTest, APanelThatComesAndGoesByItselfKeepsItsOwnOpenFlag) {
        WriteFile(File(), R"({"panels": {"Experiment": {"open": false}}})");
        PanelShellModel model = MakeModel(_directory);
        Screen screen(Panels());
        screen.At(kOwn).kept = false;
        screen.At(kOwn).open = true;

        (void)screen.Step(model);

        EXPECT_TRUE(screen.IsOpen(kOwn));
        EXPECT_EQ(model.FindOpen(kOwn), Optional<bool>(true));
    }

    TEST_F(PanelShellModelTest, ANewPinGoesAfterTheLastOneAndAPinOfTheAssetTakesItsOwnOrderBack) {
        {
            PanelShellModel model = MakeModel(_directory);
            EXPECT_TRUE(model.Unpin(kScene));
            EXPECT_TRUE(model.Pin(kProfiler));
            EXPECT_TRUE(model.Pin(kOwn));
            EXPECT_EQ(Rail(model), (Vector<PoolString>{kFiles, kConsole, kTodo, kProfiler, kOwn}));

            EXPECT_TRUE(model.Pin(kScene));
            EXPECT_EQ(Rail(model), (Vector<PoolString>{kScene, kFiles, kConsole, kTodo, kProfiler, kOwn}));
            EXPECT_TRUE(model.Unpin(kFiles));
            EXPECT_FALSE(model.IsPinned(kFiles));
            EXPECT_FALSE(model.Pin("Gone"_intern));
            EXPECT_FALSE(model.Unpin("Gone"_intern));
            EXPECT_TRUE(model.Save());
        }

        const PanelShellModel model = MakeModel(_directory);
        EXPECT_EQ(Rail(model), (Vector<PoolString>{kScene, kConsole, kTodo, kProfiler, kOwn}));
        EXPECT_EQ(model.GetPinnedCount(), 5u);
    }

    TEST_F(PanelShellModelTest, AnUnpinnedPanelThatIsOpenKeepsItsTabUntilItCloses) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        (void)screen.Step(model);
        screen.Open(model, kScene);

        EXPECT_TRUE(model.Unpin(kScene));
        EXPECT_EQ(Rail(model).back(), kScene);

        screen.At(kScene).open = false;
        (void)screen.Step(model);
        EXPECT_EQ(eastl::count(model.GetRail().begin(), model.GetRail().end(), kScene), 0);
    }

    TEST_F(PanelShellModelTest, AMoveStoresThePlaceOpensThePanelAndOnTheLeftClosesTheOtherOne) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        (void)screen.Step(model);
        screen.Open(model, kFiles);
        screen.Open(model, kConsole);

        // Open under the viewport; the window is put on the left by the dock before the next Note
        ASSERT_TRUE(model.Move(kConsole, PanelPlace::Left));
        screen.At(kConsole).place = PanelPlace::Left;
        (void)screen.Step(model);
        EXPECT_EQ(model.GetPlace(kConsole), PanelPlace::Left);
        EXPECT_FALSE(screen.IsOpen(kFiles));
        EXPECT_TRUE(screen.IsOpen(kConsole));

        // A closed one opens, and the dock has not moved it yet: that is no move of the person back
        ASSERT_TRUE(model.Move(kFiles, PanelPlace::Window));
        (void)screen.Step(model);
        EXPECT_EQ(model.GetPlace(kFiles), PanelPlace::Window);
        EXPECT_TRUE(screen.IsOpen(kFiles));
        EXPECT_TRUE(screen.IsOpen(kConsole));

        ASSERT_TRUE(model.Move(kConsole, PanelPlace::Bottom));
        EXPECT_EQ(screen.At(kConsole).place, PanelPlace::Left);
        const PanelOrders orders = screen.Step(model);
        EXPECT_EQ(model.GetPlace(kConsole), PanelPlace::Bottom);
        EXPECT_EQ(eastl::count(orders.front.begin(), orders.front.end(), kConsole), 1);
        EXPECT_FALSE(model.Move("Gone"_intern, PanelPlace::Left));
    }

    TEST_F(PanelShellModelTest, AMoveOpensAPanelThatKeepsItsOwnOpenFlagAndItTakesTheLeftColumnToo) {
        PanelShellModel model = MakeModel();
        Screen screen(Panels());
        screen.At(kOwn).kept = false;
        (void)screen.Step(model);
        screen.Open(model, kScene);

        ASSERT_TRUE(model.Move(kOwn, PanelPlace::Left));
        (void)screen.Step(model);

        EXPECT_TRUE(screen.IsOpen(kOwn));
        EXPECT_FALSE(screen.IsOpen(kScene));
    }

    TEST_F(PanelShellModelTest, TheStartLayoutDropsThePinsAndThePlacesOfThePerson) {
        PanelShellModel model = MakeModel();
        const WorkspaceCatalog catalog;
        ASSERT_TRUE(model.Pin(kProfiler));
        ASSERT_TRUE(model.Unpin(kScene));
        ASSERT_TRUE(model.Move(kConsole, PanelPlace::Window));

        model.ResetToStart(catalog);

        EXPECT_FALSE(model.IsPinned(kProfiler));
        EXPECT_TRUE(model.IsPinned(kScene));
        EXPECT_EQ(model.GetPlace(kConsole), PanelPlace::Bottom);
    }

    // ---- Two editors that run at once over one folder

    TEST_F(PanelShellModelTest, TwoEditorsKeepEachOthersPinsPlacesOpenPanelsAndSizes) {
        PanelShellModel first = MakeModel(_directory);
        PanelShellModel second = MakeModel(_directory);
        Screen firstScreen(Panels());
        Screen secondScreen(Panels());
        (void)firstScreen.Step(first);
        (void)secondScreen.Step(second);

        ASSERT_TRUE(first.Pin(kProfiler));
        first.SetLeftWidth(0.4f);
        ASSERT_TRUE(first.Save());

        secondScreen.Open(second, kHistory);
        ASSERT_TRUE(second.Move(kConsole, PanelPlace::Window));
        (void)secondScreen.Step(second);
        second.SetChatWidth(0.35f);
        ASSERT_TRUE(second.Save());

        const PanelShellModel reader = MakeModel(_directory);
        EXPECT_TRUE(reader.IsPinned(kProfiler));
        EXPECT_FLOAT_EQ(reader.GetLeftWidth(), 0.4f);
        EXPECT_FLOAT_EQ(reader.GetChatWidth(), 0.35f);
        EXPECT_EQ(reader.GetPlace(kConsole), PanelPlace::Window);
        EXPECT_EQ(reader.FindOpen(kHistory), Optional<bool>(true));
    }

    TEST_F(PanelShellModelTest, WhatTheOtherEditorOpenedStaysOpenAndInItsOrderThroughAFirstLookAndASave) {
        PanelShellModel first = MakeModel(_directory);
        PanelShellModel second = MakeModel(_directory);
        Screen firstScreen(Panels());
        (void)firstScreen.Step(first);
        firstScreen.Open(first, kHistory);
        firstScreen.Open(first, kProfiler);
        first.SetLeftWidth(0.4f);
        ASSERT_TRUE(first.Save());

        // The second editor's screen has its own idea of what is open, which nothing it did: a panel open as its asset says, the rest closed
        Screen secondScreen(Panels());
        secondScreen.At(kScene).open = true;
        (void)secondScreen.Step(second);
        second.SetChatShown(false);
        ASSERT_TRUE(second.Save());

        PanelShellModel reader = MakeModel(_directory);
        EXPECT_EQ(reader.FindOpen(kHistory), Optional<bool>(true));
        EXPECT_EQ(reader.FindOpen(kProfiler), Optional<bool>(true));
        EXPECT_FALSE(reader.IsChatShown());
        Screen screen(Panels());
        (void)screen.Step(reader);
        EXPECT_EQ(Rail(reader), (Vector<PoolString>{kScene, kFiles, kConsole, kTodo, kHistory, kProfiler}));
    }

    TEST_F(PanelShellModelTest, APanelTheSecondEditorOpensAndClosesItselfIsStoredAsItsChoice) {
        PanelShellModel first = MakeModel(_directory);
        PanelShellModel second = MakeModel(_directory);
        Screen firstScreen(Panels());
        Screen secondScreen(Panels());
        (void)firstScreen.Step(first);
        (void)secondScreen.Step(second);
        firstScreen.Open(first, kProfiler);
        first.SetLeftWidth(0.4f);
        ASSERT_TRUE(first.Save());

        secondScreen.Open(second, kProfiler);
        secondScreen.At(kProfiler).open = false;
        (void)secondScreen.Step(second);
        ASSERT_TRUE(second.Save());

        const PanelShellModel reader = MakeModel(_directory);
        EXPECT_EQ(reader.FindOpen(kProfiler), Optional<bool>(false));
        EXPECT_FLOAT_EQ(reader.GetLeftWidth(), 0.4f);
    }

    TEST_F(PanelShellModelTest, AResetInOneEditorErasesOnlyWhatItKnew) {
        const WorkspaceCatalog catalog;
        {
            PanelShellModel seed = MakeModel(_directory);
            ASSERT_TRUE(seed.Pin(kProfiler));
            ASSERT_TRUE(seed.Move(kConsole, PanelPlace::Window));
            ASSERT_TRUE(seed.Save());
        }
        PanelShellModel first = MakeModel(_directory);
        PanelShellModel second = MakeModel(_directory);
        ASSERT_TRUE(second.Pin(kHistory));
        ASSERT_TRUE(second.Save());

        first.ResetToStart(catalog);
        ASSERT_TRUE(first.Save());

        const PanelShellModel reader = MakeModel(_directory);
        EXPECT_FALSE(reader.IsPinned(kProfiler));
        EXPECT_EQ(reader.GetPlace(kConsole), PanelPlace::Bottom);
        EXPECT_TRUE(reader.IsPinned(kHistory));
    }

}  // namespace BECore::Tests
