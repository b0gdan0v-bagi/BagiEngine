#include <BECore/AssetInspectorProbe.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorHost.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The host over two content roots on disk, a watcher on a fake backend whose clock the test moves, and a registry of its own, whose types take
    /// the textures and the UI documents
    class AssetInspectorHostTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _dir = TestTempDirectory("assetinspectorhost");
            MakeEmptyDirectory(_dir);
            Write("assets/board.png");
            Write("assets/notes.json");
            Write("assets/readme.txt");
            Write("config/SceneConfig.xml", "<root/>");
            Write("lower/assets/shared.png");
            _fileSystem.AddContentRoot(_dir / "lower");
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();
            _registry.RegisterKind("probe"_intern, AssetKind::Texture, _probes.Factory());
            _registry.RegisterKind("probe"_intern, AssetKind::UiDocument, _probes.Factory());
            _backend = New<FakeFileWatchBackend>();
            _watcher.Start(_backend);
            _host.SetFileSystem(_fileSystem);
            _host.SetRegistry(_registry);
            _host.SetWatcher(_watcher);
            _host.SetEviction([this](StringView path) { _evicted.push_back(String(path)); });
            _host.SetModelReload([this](PoolString path) { _reloaded.push_back(String(path.ToStringView())); });
            _host.Watch();
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        void Write(StringView file, StringView text = "x") {
            WriteFile(_dir / file, text);
        }

        void Remove(StringView file) {
            RemoveFileIfPresent(_dir / file);
        }

        /// Reports @p paths as the platform does and lets the watcher's settle window pass; the host has not looked yet
        void Notify(std::initializer_list<StringView> paths) {
            for (const StringView path : paths) {
                _backend->Emit(_dir / path);
            }
            _watcher.Update(_now);
            _now += 2.0 * kFileWatchSettleSeconds;
            _watcher.Update(_now);
        }

        AssetInspectorWindow& Opened(StringView path) {
            const AssetOpenResult result = _host.Open(path);
            EXPECT_EQ(result.outcome, AssetOpenOutcome::Opened) << result.refusal.c_str();
            return Require(result.window);
        }

        Path _dir;
        FileSystem _fileSystem;
        InspectorProbes _probes;
        AssetInspectorRegistry _registry;
        FileWatcher _watcher{_fileSystem};
        IntrusivePtr<FakeFileWatchBackend> _backend;
        Vector<String> _evicted;
        Vector<String> _reloaded;
        double _now = 1.0;
        AssetInspectorHost _host;
    };

    TEST_F(AssetInspectorHostTest, AWindowKeepsTheAssetTheInspectorOfItsTypeAndTheRealFile) {
        const AssetInspectorWindow& window = Opened("assets/board.png");

        EXPECT_EQ(window.path.ToStringView(), "assets/board.png");
        EXPECT_EQ(window.kind, AssetKind::Texture);
        EXPECT_EQ(window.inspectorId, "probe"_intern);
        EXPECT_EQ(window.title, "board.png###AssetInspector/assets/board.png");
        EXPECT_EQ(window.file, _fileSystem.ResolvePath("assets/board.png"));
        EXPECT_TRUE(window.focusRequested);
        ASSERT_EQ(_probes.made, 1);
        EXPECT_NE(_probes.Find("assets/board.png"), nullptr);
    }

    TEST_F(AssetInspectorHostTest, AFileNoTypeTakesGetsAWindowWithTheCommonPartAlone) {
        const AssetInspectorWindow& window = Opened("assets/notes.json");

        EXPECT_TRUE(window.inspectorId.Empty());
        EXPECT_FALSE(window.inspector);
        EXPECT_EQ(_probes.made, 0);
    }

    TEST_F(AssetInspectorHostTest, ASecondOpenAsksForTheFocusOfTheWindowThatIsOpen) {
        AssetInspectorWindow& window = Opened("assets/board.png");
        window.focusRequested = false;

        const AssetOpenResult again = _host.Open("assets/board.png");

        EXPECT_EQ(again.outcome, AssetOpenOutcome::Raised);
        EXPECT_EQ(again.window, &window);
        EXPECT_TRUE(window.focusRequested);
        EXPECT_EQ(_host.GetWindows().size(), 1u);
        EXPECT_EQ(_probes.made, 1);
    }

    TEST_F(AssetInspectorHostTest, AWindowThatStaysForAGoneFileIsRaisedByItsPath) {
        AssetInspectorWindow& window = Opened("assets/board.png");
        ProbeInspector* const board = _probes.Find("assets/board.png");
        ASSERT_NE(board, nullptr);
        board->unsaved = true;
        Remove("assets/board.png");
        _host.CheckFiles();
        _host.ApplyPending();
        window.focusRequested = false;

        const AssetOpenResult again = _host.Open("assets/board.png");

        EXPECT_EQ(again.outcome, AssetOpenOutcome::Raised) << again.refusal.c_str();
        EXPECT_EQ(again.window, &window);
        EXPECT_TRUE(window.focusRequested);
        AssetInspectorHost::Close(window);
        EXPECT_EQ(_host.Open("assets/board.png").outcome, AssetOpenOutcome::Refused) << "a closed one is not brought back for a file that is gone";
    }

    TEST_F(AssetInspectorHostTest, AFileItsInspectorWroteIsLookedAtAgainWithNoNotice) {
        AssetInspectorWindow& window = Opened("assets/board.png");
        ProbeInspector* const board = _probes.Find("assets/board.png");
        ASSERT_NE(board, nullptr);
        board->unsaved = true;
        Remove("assets/board.png");
        _host.CheckFiles();
        _host.ApplyPending();
        ASSERT_TRUE(window.missing);

        Write("assets/board.png");
        board->unsaved = false;
        board->written = true;
        _host.ApplyPending();
        _host.ApplyPending();

        EXPECT_FALSE(window.missing);
        EXPECT_EQ(board->changes, 1);
    }

    TEST_F(AssetInspectorHostTest, ASceneFileGetsNoWindow) {
        const AssetOpenResult result = _host.Open("config/SceneConfig.xml");

        EXPECT_EQ(result.outcome, AssetOpenOutcome::Scene);
        EXPECT_EQ(result.window, nullptr);
        EXPECT_TRUE(_host.GetWindows().empty());
    }

    TEST_F(AssetInspectorHostTest, OnlyAPathTheCatalogListsIsOpenedAndARefusedOneIsNeverInterned) {
        const String unknown = Format("assets/{}.png", FreshText("nosuchasset"));
        for (const StringView path : {StringView(unknown), StringView("assets/readme.txt"), StringView("assets/../assets/board.png"), StringView("board.png"), StringView("assets"), StringView()}) {
            const AssetOpenResult result = _host.Open(path);
            EXPECT_EQ(result.outcome, AssetOpenOutcome::Refused) << String(path).c_str();
            EXPECT_FALSE(result.refusal.empty()) << String(path).c_str();
        }
        EXPECT_TRUE(_host.GetWindows().empty());
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value());
    }

    TEST_F(AssetInspectorHostTest, AFileMadeAfterAnEarlierOpenIsListed) {
        Opened("assets/board.png");
        Write("assets/late.png");

        EXPECT_EQ(_host.Open("assets/late.png").outcome, AssetOpenOutcome::Opened);
    }

    TEST_F(AssetInspectorHostTest, TheUsersAreReadOnOpenAndOnAskingOnly) {
        AssetInspectorWindow& window = Opened("assets/board.png");
        ASSERT_TRUE(window.references.uses.empty());
        Write("config/GameConfig.xml", "<GameConfig texture=\"assets/board.png\"/>");

        EXPECT_EQ(_host.Open("assets/board.png").outcome, AssetOpenOutcome::Raised);
        EXPECT_TRUE(window.references.uses.empty()) << "raising reads nothing";

        _host.CheckReferences(window);
        ASSERT_EQ(window.references.uses.size(), 1u);
        EXPECT_EQ(At(window.references.uses, 0).file, "config/GameConfig.xml");
    }

    TEST_F(AssetInspectorHostTest, AScriptThatNamesTheFileIsAmongTheUsers) {
        Write("assets/spawn.luau", "-- a spawner\nlocal icon = \"assets/board.png\"\n");

        const AssetInspectorWindow& window = Opened("assets/board.png");

        ASSERT_EQ(window.references.uses.size(), 1u);
        EXPECT_EQ(At(window.references.uses, 0).file, "assets/spawn.luau");
        EXPECT_EQ(At(window.references.uses, 0).line, 2u);
    }

    TEST_F(AssetInspectorHostTest, AClosedWindowIsDestroyedOnlyWhenThePendingWorkIsApplied) {
        Opened("assets/board.png");
        AssetInspectorWindow& notes = Opened("assets/notes.json");
        AssetInspectorHost::Close(Require(_host.Find("assets/board.png")));

        EXPECT_EQ(_probes.destroyed, 0) << "the frame that closed it may still name what it drew";
        EXPECT_EQ(_host.GetWindows().size(), 2u);

        _host.ApplyPending();

        EXPECT_EQ(_probes.destroyed, 1);
        EXPECT_EQ(_host.Find("assets/board.png"), nullptr);
        EXPECT_EQ(_host.Find("assets/notes.json"), &notes);
    }

    TEST_F(AssetInspectorHostTest, AWindowOpenedAgainBeforeItWasDestroyedKeepsItsInspector) {
        AssetInspectorWindow& window = Opened("assets/board.png");
        AssetInspectorHost::Close(window);

        const AssetOpenResult again = _host.Open("assets/board.png");
        _host.ApplyPending();

        EXPECT_EQ(again.outcome, AssetOpenOutcome::Opened);
        EXPECT_EQ(_host.Find("assets/board.png"), &window);
        EXPECT_EQ(_probes.made, 1);
        EXPECT_EQ(_probes.destroyed, 0);
    }

    TEST_F(AssetInspectorHostTest, ANoticeOnlyMarksAndTheNextApplyReadsTheFileAndItsUsersAgain) {
        const AssetInspectorWindow& window = Opened("assets/board.png");
        const ProbeInspector* const board = _probes.Find("assets/board.png");
        ASSERT_NE(board, nullptr);
        Write("config/GameConfig.xml", "<GameConfig texture=\"assets/board.png\"/>");
        Write("assets/board.png", "another picture");

        Notify({"assets/board.png"});

        EXPECT_EQ(board->changes, 0);
        EXPECT_TRUE(_evicted.empty());

        _host.ApplyPending();
        _host.ApplyPending();

        EXPECT_EQ(board->changes, 1);
        EXPECT_EQ(_evicted, (Vector<String>{"assets/board.png"}));
        EXPECT_EQ(window.references.uses.size(), 1u);
    }

    TEST_F(AssetInspectorHostTest, AChangedMaterialFileStaysInTheResourceCache) {
        Write("assets/stone.material.xml", "<Material/>");
        Opened("assets/stone.material.xml");
        Opened("assets/board.png");

        Write("assets/stone.material.xml", "<Material cull=\"None\"/>");
        Notify({"assets/stone.material.xml", "assets/board.png"});
        _host.ApplyPending();

        EXPECT_EQ(_evicted, (Vector<String>{"assets/board.png"}));
    }

    TEST_F(AssetInspectorHostTest, AChangedModelFileIsReloadedAndNotEvicted) {
        Write("assets/crate.glb");
        Opened("assets/crate.glb");

        Write("assets/crate.glb", "another model");
        Notify({"assets/crate.glb"});
        _host.ApplyPending();

        EXPECT_EQ(_reloaded, (Vector<String>{"assets/crate.glb"}));
        EXPECT_TRUE(_evicted.empty());
    }

    TEST_F(AssetInspectorHostTest, AFileThatIsGoneClosesItsWindow) {
        Opened("assets/board.png");
        Remove("assets/board.png");

        Notify({"assets/board.png"});
        _host.ApplyPending();

        EXPECT_TRUE(_host.GetWindows().empty());
        EXPECT_EQ(_probes.destroyed, 1);
        EXPECT_EQ(_evicted, (Vector<String>{"assets/board.png"}));
    }

    TEST_F(AssetInspectorHostTest, AFileThatIsGoneKeepsAWindowWithUnsavedEditsUntilItIsBack) {
        const AssetInspectorWindow& window = Opened("assets/board.png");
        ProbeInspector* const board = _probes.Find("assets/board.png");
        ASSERT_NE(board, nullptr);
        board->unsaved = true;
        Remove("assets/board.png");

        Notify({"assets/board.png"});
        _host.ApplyPending();

        ASSERT_EQ(_host.GetWindows().size(), 1u);
        EXPECT_TRUE(window.missing);
        EXPECT_EQ(board->changes, 0);

        Write("assets/board.png");
        Notify({"assets/board.png"});
        _host.ApplyPending();

        EXPECT_FALSE(window.missing);
        EXPECT_EQ(board->changes, 1);
    }

    TEST_F(AssetInspectorHostTest, AnOpenOfAFileThatCameBackBeforeItsNoticeTellsTheWindowThatStayed) {
        const AssetInspectorWindow& window = Opened("assets/board.png");
        ProbeInspector* const board = _probes.Find("assets/board.png");
        ASSERT_NE(board, nullptr);
        board->unsaved = true;
        Remove("assets/board.png");
        Notify({"assets/board.png"});
        _host.ApplyPending();
        Write("assets/board.png");

        EXPECT_EQ(_host.Open("assets/board.png").outcome, AssetOpenOutcome::Raised);
        _host.ApplyPending();

        EXPECT_FALSE(window.missing);
        EXPECT_EQ(board->changes, 1);
    }

    TEST_F(AssetInspectorHostTest, AFolderReportedAsItselfConcernsTheWindowsBelowItAlone) {
        Write("assets/pieces/rook.png");
        Opened("assets/pieces/rook.png");
        Opened("assets/board.png");

        Notify({"assets/pieces"});
        _host.ApplyPending();

        EXPECT_EQ(_evicted, (Vector<String>{"assets/pieces/rook.png"}));
    }

    TEST_F(AssetInspectorHostTest, AChangedStyleSheetCountsForEveryOpenHtmlDocument) {
        Write("assets/menu.ui.html", "<html/>");
        Write("assets/looks/menu.css", "");
        Write("assets/looks/other.rcss", "");
        Opened("assets/menu.ui.html");
        Opened("assets/board.png");

        Notify({"assets/looks/menu.css"});
        _host.ApplyPending();
        Notify({"assets/looks/other.rcss"});
        _host.ApplyPending();

        EXPECT_EQ(_evicted, (Vector<String>{"assets/menu.ui.html", "assets/menu.ui.html"}));
    }

    TEST_F(AssetInspectorHostTest, ARenamedAssetGetsANewWindowThatTakesThePlaceOfTheOld) {
        const String oldTitle = Opened("assets/board.png").title;
        Remove("assets/board.png");
        Write("assets/table.png");

        _host.Move("assets/board.png", "assets/table.png");

        const AssetInspectorWindow* const table = _host.Find("assets/table.png");
        ASSERT_NE(table, nullptr);
        EXPECT_EQ(table->placeLike, oldTitle);
        _host.ApplyPending();
        EXPECT_EQ(_host.GetWindows().size(), 1u);
        EXPECT_EQ(_probes.destroyed, 1);
    }

    TEST_F(AssetInspectorHostTest, AWindowWithUnsavedEditsStaysAtThePathOfARenamedFile) {
        const AssetInspectorWindow& window = Opened("assets/board.png");
        ProbeInspector* const board = _probes.Find("assets/board.png");
        ASSERT_NE(board, nullptr);
        board->unsaved = true;
        Remove("assets/board.png");
        Write("assets/table.png");

        _host.Move("assets/board.png", "assets/table.png");
        _host.ApplyPending();

        ASSERT_EQ(_host.GetWindows().size(), 1u);
        EXPECT_EQ(window.path.ToStringView(), "assets/board.png");
        EXPECT_TRUE(window.missing);
    }

    TEST_F(AssetInspectorHostTest, ADeletedAssetClosesItsWindow) {
        Opened("assets/board.png");
        Remove("assets/board.png");

        _host.Move("assets/board.png", "");
        _host.ApplyPending();

        EXPECT_TRUE(_host.GetWindows().empty());
    }

    TEST_F(AssetInspectorHostTest, ADeletedAssetThatALowerLayerShowsKeepsItsWindowAsChanged) {
        Write("assets/shared.png");
        const AssetInspectorWindow& window = Opened("assets/shared.png");
        const ProbeInspector* const shared = _probes.Find("assets/shared.png");
        ASSERT_NE(shared, nullptr);
        Remove("assets/shared.png");

        _host.Move("assets/shared.png", "");
        _host.ApplyPending();

        ASSERT_EQ(_host.GetWindows().size(), 1u);
        EXPECT_FALSE(window.missing);
        EXPECT_EQ(shared->changes, 1);
        EXPECT_EQ(window.file, _fileSystem.ResolvePath("assets/shared.png"));
        EXPECT_NE(window.file.View().find("lower"), StringView::npos);
    }

    TEST_F(AssetInspectorHostTest, ACheckOfTheFilesLooksAtEveryWindowWithNoNotice) {
        _watcher.Stop();
        Write("assets/pieces/rook.png");
        Opened("assets/board.png");
        Opened("assets/pieces/rook.png");
        const ProbeInspector* const rook = _probes.Find("assets/pieces/rook.png");
        ASSERT_NE(rook, nullptr);
        Remove("assets/board.png");

        _host.CheckFiles();
        _host.ApplyPending();

        ASSERT_EQ(_host.GetWindows().size(), 1u);
        EXPECT_EQ(rook->changes, 1);
        EXPECT_EQ(_evicted, (Vector<String>{"assets/board.png", "assets/pieces/rook.png"}));
    }

}  // namespace BECore::Tests
