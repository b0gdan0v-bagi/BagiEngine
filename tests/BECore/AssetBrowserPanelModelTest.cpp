#include <BECore/AssetInspectorProbe.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlFileTouches.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Material/MaterialDocumentSource.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/XmlShape.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/algorithm.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetBrowserPanelModel.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/TextureEditor/SpriteDetail.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The last list of recent files the model told
    class RecentFilesProbe : public SubscriptionHolder {
    public:
        RecentFilesProbe() {
            Subscribe<RecentFilesChangedEvent, &RecentFilesProbe::OnChanged>(this);
        }

        Vector<String> paths;

    private:
        void OnChanged(const RecentFilesChangedEvent& event) {
            paths = event.paths;
        }
    };

    namespace {

        /// The window of the Files panel as the registry sees it
        class FilesPanelProbe : public IEditorPanel {
        public:
            [[nodiscard]] bool IsOpen() const override {
                return open;
            }

            void SetOpen(bool value) override {
                open = value;
            }

            bool open = false;
        };

        /// The sprite editor as Files sees it: only the library file it names
        class FakeSpriteDetail : public ISpriteDetail {
        public:
            bool DrawSprites(PoolString /*picture*/) override {
                return true;
            }

            void FocusSprites() override {}

            void HideSprites() override {}

            String GetLibraryFile() const override {
                return libraryFile;
            }

            String libraryFile;
        };

    }  // namespace

    /// The Asset Browser's model over a content root on disk and a watcher on a fake backend, whose clock the test moves
    class AssetBrowserPanelModelTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _dir = TestTempDirectory("assetbrowser");
            MakeEmptyDirectory(_dir);
            Write("assets/board.png");
            Write("assets/click.wav");
            Write("assets/pieces/rook.png");
            Write("config/GameConfig.xml", "<GameConfig/>");
            // The engine's layer below the game's, empty unless a test writes into it
            MakeDirectory(_dir / "engine" / "assets");
            MakeDirectory(_dir / "engine" / "config");
            _fileSystem.AddContentRoot(_dir / "engine");
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();
            _backend = New<FakeFileWatchBackend>();
            _watcher.Start(_backend);
            _model.SetFileSystem(_fileSystem);
            _model.SetWatcher(_watcher);
            _model.SetEviction([this](StringView path) { _evicted.push_back(String(path)); });
            _documentSource = _documents.Add([this](Vector<EditorDocumentState>& out) {
                EditorDocumentState scene;
                scene.id = "scene:Main";
                scene.dirty = _sceneDirty;
                out.push_back(std::move(scene));
            });
            _model.SetKeepPoint([this](StringView label, const Path& file) -> std::expected<void, String> {
                _kept.push_back(Format("{}{}", label, PathExists(file) ? "" : " (gone)"));
                if (_keepRefusal.empty()) {
                    return {};
                }
                return std::unexpected(_keepRefusal);
            });
            _model.SetDocuments(_documents);
            _model.SetContentDocuments(_contentDocuments);
            _service.RegisterHandler("write", [this](ControlCall& call) {
                _service.ReportFileTouch(GetParamString(call.Params(), "path").value_or(String{}));
                call.ReplyEmpty();
            });
            _model.SetFileTouches(_service.FileTouches());
            _model.SetNodeTouches(_service.Touches());
            _model.SetTextureLibrary(_library, []() { return true; });
        }

        void TearDown() override {
            if (!_engineLayers.empty()) {
                FileSystem& engine = CoreManager::GetFileSystem();
                engine.Unmount(MountPoints::assets);
                for (const Path& layer : _engineLayers) {
                    engine.Mount(MountPoints::assets, layer);
                }
            }
            RemoveDirectory(_dir);
        }

        /// Lets the resource loaders find the files of the test's `assets`. Use through ASSERT_NO_FATAL_FAILURE
        void MountForLoaders() {
            EngineEnvironment::EnsureCoreServices();
            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _dir / "assets"));
        }

        /// Picks the row of the Kind combo with @p label, as a click in it does, and lets the model show its fields
        void PickKind(StringView label) {
            const Vector<AssetMakeRow>& rows = View().make.kinds;
            const auto found = eastl::find_if(rows.begin(), rows.end(), [label](const AssetMakeRow& row) { return StringView(row.label) == label; });
            ASSERT_NE(found, rows.end()) << String(label).c_str();
            View().make.kind = static_cast<int32_t>(found - rows.begin());
            _model.Update();
        }

        /// A write of @p path by a client of the control API, as a method that writes a content file reports it
        void WriteByClient(StringView path) {
            _service.Post(MakeRequestText(1, "write", Format(R"({{"path":"{}"}})", path)), [](const String&) {}, _agent);
            _service.Drain();
        }

        /// The files of one section of the tree's rows
        [[nodiscard]] Vector<String> ListedIn(AssetTreeSection section) const {
            Vector<String> paths;
            for (const AssetTreeRow& row : _model.GetTree().GetRows()) {
                if (row.kind == AssetTreeRowKind::File && row.section == section) {
                    paths.push_back(String(AssetTree::GetPath(_model.GetCatalog(), row).ToStringView()));
                }
            }
            return paths;
        }

        /// What the widget does with a model it has made: `Initialize`, then the first frame
        void Open() {
            _model.Initialize();
            _model.Update();
        }

        void Write(StringView file, StringView text = "x") {
            WriteFile(_dir / file, text);
        }

        /// Reports @p paths as the platform does and lets the watcher's settle window pass; the model is not updated
        void Notify(std::initializer_list<StringView> paths) {
            for (const StringView path : paths) {
                _backend->Emit(_dir / path);
            }
            _watcher.Update(_now);
            _now += 2.0 * kFileWatchSettleSeconds;
            _watcher.Update(_now);
        }

        AssetBrowserView& View() {
            return const_cast<AssetBrowserView&>(_model.GetView());
        }

        /// The files of the tree's rows, in their order
        [[nodiscard]] Vector<String> Listed() const {
            Vector<String> paths;
            for (const AssetTreeRow& row : _model.GetTree().GetRows()) {
                if (row.kind == AssetTreeRowKind::File) {
                    paths.push_back(String(AssetTree::GetPath(_model.GetCatalog(), row).ToStringView()));
                }
            }
            return paths;
        }

        void ClickFolder(PoolString folder) {
            _model.NoteFolderClick(folder);
            _model.EndUpdate();
        }

        void ClickFile(PoolString path, bool onRecentRow = false) {
            _model.NoteAssetClick(path, onRecentRow);
            _model.EndUpdate();
        }

        bool Command(PoolString command, StringView argument = {}) {
            return _model.RunCommand(command.ToStringView(), argument);
        }

        [[nodiscard]] Vector<String> Users() const {
            Vector<String> lines;
            for (const AssetUseRow& row : _model.GetView().change.users) {
                lines.push_back(row.text);
            }
            return lines;
        }

        [[nodiscard]] bool OnDisk(StringView file) const {
            return IsFile(_dir / file);
        }

        Path _dir;
        EditorDocuments _documents;
        EditorDocumentsHandle _documentSource;
        bool _sceneDirty = false;
        FileSystem _fileSystem;
        FileWatcher _watcher{_fileSystem};
        IntrusivePtr<FakeFileWatchBackend> _backend;
        Vector<String> _evicted;
        /// What the model asked a point for, and why none holds the file when not empty
        Vector<String> _kept;
        String _keepRefusal;
        TextureLibrary _library;
        ContentDocuments _contentDocuments;
        Vector<Path> _engineLayers;
        ControlService _service;
        IntrusivePtr<ControlClient> _agent = _service.OpenLocalClient("agent");
        AssetBrowserPanelModel _model;
        double _now = 1.0;
    };

    TEST_F(AssetBrowserPanelModelTest, ItStartsWithTheMountsOpenAndTheFoldersBelowClosed) {
        Open();

        EXPECT_EQ(Listed(), (Vector<String>{"assets/board.png", "assets/click.wav", "config/GameConfig.xml"}));
        EXPECT_FALSE(View().showEmpty);
        EXPECT_FALSE(View().hasSelection);
    }

    TEST_F(AssetBrowserPanelModelTest, TheRowsFollowTheSearchTheFilterAndTheFoldersWithoutListingTheFilesAgain) {
        Open();
        const uint32_t revision = _model.GetCatalogRevision();

        View().search = "rook";
        _model.Update();
        EXPECT_EQ(Listed(), Vector<String>{"assets/pieces/rook.png"});
        View().typeFilter = AssetTypeFilter::Sound;
        _model.Update();
        EXPECT_TRUE(Listed().empty());
        EXPECT_TRUE(View().showEmpty);

        View().search.clear();
        _model.Update();
        EXPECT_EQ(Listed(), Vector<String>{"assets/click.wav"});
        EXPECT_FALSE(View().showEmpty);

        View().typeFilter = AssetTypeFilter::All;
        _model.Update();
        ClickFolder("assets/pieces"_intern);
        EXPECT_EQ(Listed(), (Vector<String>{"assets/pieces/rook.png", "assets/board.png", "assets/click.wav", "config/GameConfig.xml"}));
        ClickFolder("assets/pieces"_intern);
        EXPECT_EQ(Listed().size(), 3u);
        EXPECT_EQ(_model.GetCatalogRevision(), revision);
    }

    TEST_F(AssetBrowserPanelModelTest, RevealClearsTheSearchAndTheFilterAndSelectsTheFileInItsOpenedFolder) {
        Open();
        View().search = "click";
        View().typeFilter = AssetTypeFilter::Sound;
        _model.Update();

        EXPECT_FALSE(_model.Reveal("assets/pieces/pawn.png"));
        EXPECT_EQ(View().search, "click");
        EXPECT_FALSE(_model.TakeRevealRequest().has_value());

        EXPECT_TRUE(_model.Reveal("assets/pieces/rook.png"));
        EXPECT_TRUE(View().search.empty());
        EXPECT_EQ(View().typeFilter, AssetTypeFilter::All);
        EXPECT_EQ(View().selectedPath, "assets/pieces/rook.png");
        EXPECT_EQ(Listed().front(), "assets/pieces/rook.png");
        EXPECT_EQ(_model.TakeRevealRequest(), Optional<PoolString>("assets/pieces/rook.png"_intern));
    }

    TEST_F(AssetBrowserPanelModelTest, ARenamedFileOfAClosedFolderIsRevealed) {
        Open();
        _model.SelectAsset("assets/pieces/rook.png");
        Command(EditorCommandIds::kAssetBrowserRename);
        View().change.newName = "tower";
        _model.Update();

        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_EQ(View().selectedPath, "assets/pieces/tower.png");
        EXPECT_EQ(Listed().front(), "assets/pieces/tower.png");
        EXPECT_EQ(_model.TakeRevealRequest(), Optional<PoolString>("assets/pieces/tower.png"_intern));
    }

    TEST_F(AssetBrowserPanelModelTest, AClickOnAFolderDuringASearchLeavesTheSearchForTheFolder) {
        Open();
        View().search = "rook";
        _model.Update();

        ClickFolder("assets/pieces"_intern);

        EXPECT_TRUE(View().search.empty());
        EXPECT_EQ(Listed(), (Vector<String>{"assets/pieces/rook.png", "assets/board.png", "assets/click.wav", "config/GameConfig.xml"}));
        EXPECT_EQ(_model.TakeRevealRequest(), Optional<PoolString>("assets/pieces"_intern));
    }

    TEST_F(AssetBrowserPanelModelTest, TheRevealCommandShowsAListedPathAndSaysSoForAnyOther) {
        Open();
        const String unknown = FreshText("assets/pieces/pawn");

        EXPECT_TRUE(Command(EditorCommandIds::kAssetBrowserReveal, unknown));
        EXPECT_FALSE(View().message.empty());
        EXPECT_FALSE(_model.TakeRevealRequest().has_value());
        EXPECT_EQ(Listed().size(), 3u);
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value()) << "a text from a client is interned only once it matched";

        Command(EditorCommandIds::kAssetBrowserReveal, "assets/pieces");
        EXPECT_TRUE(View().message.empty());
        EXPECT_FALSE(View().hasSelection);
        EXPECT_EQ(Listed().front(), "assets/pieces/rook.png");

        Command(EditorCommandIds::kAssetBrowserReveal, "assets/pieces/rook.png");
        EXPECT_EQ(View().selectedPath, "assets/pieces/rook.png");
    }

    TEST_F(AssetBrowserPanelModelTest, TheFilterCommandTakesTheNameOfAKind) {
        Open();

        Command(EditorCommandIds::kAssetBrowserFilter, "Sound");
        EXPECT_EQ(Listed(), Vector<String>{"assets/click.wav"});

        Command(EditorCommandIds::kAssetBrowserFilter, "Sounds");
        EXPECT_FALSE(View().message.empty());
        EXPECT_EQ(View().typeFilter, AssetTypeFilter::Sound);

        Command(EditorCommandIds::kAssetBrowserFilter, "All");
        EXPECT_TRUE(View().message.empty());
        EXPECT_EQ(Listed().size(), 3u);
    }

    TEST_F(AssetBrowserPanelModelTest, CollapseAllClosesTheMountsAndDropsTheSearch) {
        Open();
        View().search = "rook";
        _model.Update();

        Command(EditorCommandIds::kAssetBrowserCollapseAll);

        EXPECT_TRUE(View().search.empty());
        EXPECT_TRUE(Listed().empty());
        EXPECT_FALSE(View().showEmpty) << "the closed mounts are still rows";
        EXPECT_TRUE(_model.TakeScrollTopRequest());
    }

    TEST_F(AssetBrowserPanelModelTest, TheGridIsSwitchedOnlyWhileTheFilterIsTexture) {
        Open();

        Command(EditorCommandIds::kAssetBrowserToggleGrid);
        EXPECT_FALSE(View().grid);

        Command(EditorCommandIds::kAssetBrowserFilter, "Texture");
        Command(EditorCommandIds::kAssetBrowserToggleGrid);
        EXPECT_TRUE(View().grid);
        Command(EditorCommandIds::kAssetBrowserToggleGrid);
        EXPECT_FALSE(View().grid);
    }

    TEST_F(AssetBrowserPanelModelTest, AChosenFileIsFirstAmongTheRecentAndAChoiceOnARecentRowKeepsTheirOrder) {
        Open();
        const RecentFilesProbe recent;

        ClickFile("assets/board.png"_intern);
        ClickFile("assets/click.wav"_intern);
        EXPECT_EQ(recent.paths, (Vector<String>{"assets/click.wav", "assets/board.png"}));
        EXPECT_EQ(At(Listed(), 0), "assets/click.wav");
        EXPECT_EQ(At(Listed(), 1), "assets/board.png");

        ClickFile("assets/board.png"_intern, true);
        EXPECT_EQ(View().selectedPath, "assets/board.png");
        EXPECT_EQ(At(Listed(), 0), "assets/click.wav");

        _model.Reveal("assets/board.png");
        EXPECT_EQ(recent.paths, (Vector<String>{"assets/board.png", "assets/click.wav"}));
    }

    TEST_F(AssetBrowserPanelModelTest, ARenamedRecentFileKeepsItsPlaceUnderItsNewName) {
        Open();
        const RecentFilesProbe recent;
        ClickFile("assets/board.png"_intern);
        ClickFile("assets/click.wav"_intern);
        _model.SelectAsset("assets/board.png");

        Command(EditorCommandIds::kAssetBrowserRename);
        View().change.newName = "table";
        _model.Update();
        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_EQ(recent.paths, (Vector<String>{"assets/click.wav", "assets/table.png"}));
    }

    TEST_F(AssetBrowserPanelModelTest, TheStoredRecentFilesComeBackAndOneNotListedIsKeptUnseen) {
        Open();
        EditorPreferencesChangedEvent stored;
        stored.recentFiles = {"assets/gone.png", "assets/pieces/rook.png"};
        const RecentFilesProbe recent;

        EditorPreferencesChangedEvent::Emit(stored);
        _model.Update();
        EXPECT_EQ(At(Listed(), 0), "assets/pieces/rook.png");

        ClickFile("assets/board.png"_intern);
        EXPECT_EQ(recent.paths, (Vector<String>{"assets/board.png", "assets/gone.png", "assets/pieces/rook.png"}));
    }

    TEST_F(AssetBrowserPanelModelTest, TheListedFilesAClientWroteStandFirstAndAreMarked) {
        WriteByClient("assets/click.wav");
        Open();
        EXPECT_EQ(ListedIn(AssetTreeSection::Changed), Vector<String>{"assets/click.wav"});

        WriteByClient("assets/board.png");
        WriteByClient("scripts/unlisted.luau");
        WriteByClient("assets/added.png");
        _model.Update();
        EXPECT_EQ(ListedIn(AssetTreeSection::Changed), (Vector<String>{"assets/board.png", "assets/click.wav"}));
        EXPECT_TRUE(_model.IsChanged("assets/board.png"_intern));
        EXPECT_FALSE(_model.IsChanged("config/GameConfig.xml"_intern));

        // The file a client made is listed once the catalog has it
        Write("assets/added.png");
        Notify({"assets/added.png"});
        _model.Update();
        EXPECT_EQ(ListedIn(AssetTreeSection::Changed), (Vector<String>{"assets/added.png", "assets/board.png", "assets/click.wav"}));
    }

    TEST_F(AssetBrowserPanelModelTest, TheSectionOfChangedFilesShowsTheNewestAndEveryOneIsMarked) {
        for (size_t i = 0; i <= AssetBrowserPanelModel::kShownChanged; ++i) {
            Write("assets/many_{:02}.png"_format(i));
        }
        Open();

        for (size_t i = 0; i <= AssetBrowserPanelModel::kShownChanged; ++i) {
            WriteByClient("assets/many_{:02}.png"_format(i));
        }
        _model.Update();

        const Vector<String> shown = ListedIn(AssetTreeSection::Changed);
        ASSERT_EQ(shown.size(), AssetBrowserPanelModel::kShownChanged);
        EXPECT_EQ(shown.front(), "assets/many_16.png");
        EXPECT_TRUE(_model.IsChanged("assets/many_00.png"_intern));
    }

    TEST_F(AssetBrowserPanelModelTest, AFileThePersonDecidedOnLeavesTheSectionUntilItIsTouchedAgain) {
        Open();
        WriteByClient("assets/board.png");
        _model.Update();
        ASSERT_EQ(ListedIn(AssetTreeSection::Changed), Vector<String>{"assets/board.png"});

        ASSERT_TRUE(_service.FileTouches().Settle(_service.FileTouches().At(0).sequence));
        _model.Update();
        EXPECT_TRUE(ListedIn(AssetTreeSection::Changed).empty());
        EXPECT_FALSE(_model.IsChanged("assets/board.png"_intern));

        WriteByClient("assets/board.png");
        _model.Update();
        EXPECT_EQ(ListedIn(AssetTreeSection::Changed), Vector<String>{"assets/board.png"});
    }

    TEST_F(AssetBrowserPanelModelTest, OnlyAListedFileCanBeSelected) {
        Open();

        _model.SelectAsset("config/GameConfig.xml");
        EXPECT_TRUE(View().hasSelection);
        EXPECT_EQ(View().selectedPath, "config/GameConfig.xml");
        EXPECT_EQ(View().selectedKind, AssetKind::Config);

        _model.SelectAsset("assets/pieces");
        EXPECT_FALSE(View().hasSelection);
        EXPECT_TRUE(View().selectedPath.empty());
        EXPECT_EQ(View().selectedKind, AssetKind::None);
    }

    TEST_F(AssetBrowserPanelModelTest, ManyNoticesListTheFilesOnceAndOnlyInTheNextUpdate) {
        Open();
        const uint32_t revision = _model.GetCatalogRevision();

        Write("assets/added.png");
        Write("assets/also.ttf");
        Notify({"assets/added.png", "assets/also.ttf"});
        EXPECT_EQ(_model.GetCatalogRevision(), revision);

        _model.Update();
        EXPECT_EQ(_model.GetCatalogRevision(), revision + 1);
        EXPECT_EQ(Listed(), (Vector<String>{"assets/added.png", "assets/also.ttf", "assets/board.png", "assets/click.wav", "config/GameConfig.xml"}));
    }

    TEST_F(AssetBrowserPanelModelTest, ARemovedSelectionIsDroppedWithItsFolder) {
        Open();
        _model.Reveal("assets/pieces/rook.png");

        RemoveFileIfPresent(_dir / "assets/pieces/rook.png");
        Notify({"assets/pieces/rook.png"});
        _model.Update();

        EXPECT_FALSE(View().hasSelection);
        EXPECT_TRUE(View().selectedPath.empty());
        EXPECT_EQ(Listed(), (Vector<String>{"assets/board.png", "assets/click.wav", "config/GameConfig.xml"}));
    }

    TEST_F(AssetBrowserPanelModelTest, ASelectedFileThatChangesItsKindStaysSelected) {
        Open();
        _model.SelectAsset("config/GameConfig.xml");

        Write("config/GameConfig.xml", "<node name=\"Hud\"/>");
        Notify({"config/GameConfig.xml"});
        _model.Update();

        EXPECT_EQ(View().selectedPath, "config/GameConfig.xml");
        EXPECT_EQ(View().selectedKind, AssetKind::Node);
    }

    TEST_F(AssetBrowserPanelModelTest, AChangedOrRemovedTextureIsEvictedAtOnceAndNothingElseIs) {
        Open();

        Write("assets/board.png", "changed");
        Write("assets/click.wav", "changed");
        Write("config/GameConfig.xml", "<GameConfig changed=\"1\"/>");
        RemoveFileIfPresent(_dir / "assets/pieces/rook.png");
        Notify({"assets/board.png", "assets/click.wav", "config/GameConfig.xml", "assets/pieces/rook.png"});

        EXPECT_EQ(_evicted, (Vector<String>{"assets/board.png", "assets/pieces/rook.png"}));
    }

    TEST_F(AssetBrowserPanelModelTest, AFileTheCatalogDoesNotListChangesNothing) {
        Open();
        const uint32_t revision = _model.GetCatalogRevision();

        Write("config/imgui.ini");
        Write("assets/board.png.tmp");
        Notify({"config/imgui.ini", "assets/board.png.tmp", "assets/gone.tmp"});
        _model.Update();

        EXPECT_EQ(_model.GetCatalogRevision(), revision);
        EXPECT_TRUE(_evicted.empty());
    }

    TEST_F(AssetBrowserPanelModelTest, AFolderThatWentAwayAndIsReportedAsItselfEvictsItsTextures) {
        Open();

        RemoveDirectory(_dir / "assets/pieces");
        Notify({"assets/pieces"});
        _model.Update();

        EXPECT_EQ(_evicted, Vector<String>{"assets/pieces/rook.png"});
        EXPECT_FALSE(_model.GetCatalog().HasFolder("assets/pieces"));
    }

    TEST_F(AssetBrowserPanelModelTest, AFolderThatAppearedAndIsReportedAsItselfIsListed) {
        Open();

        Write("assets/moved/queen.png");
        Notify({"assets/moved"});
        _model.Update();

        EXPECT_NE(_model.GetCatalog().Find("assets/moved/queen.png"), nullptr);
    }

    TEST_F(AssetBrowserPanelModelTest, WithoutAWatcherOnlyRescanSeesAChange) {
        _watcher.Stop();
        Open();
        Write("assets/added.png");
        _model.Update();
        EXPECT_EQ(_model.GetCatalog().Find("assets/added.png"), nullptr);

        EXPECT_TRUE(_model.RunCommand("assetBrowser.rescan", ""));

        EXPECT_NE(_model.GetCatalog().Find("assets/added.png"), nullptr);
        EXPECT_EQ(Listed().size(), 4u);
        EXPECT_FALSE(_model.RunCommand("fileChanges.rescan", ""));
    }

    TEST_F(AssetBrowserPanelModelTest, TheButtonsAreOffWhileADocumentIsUnsaved) {
        Open();
        _sceneDirty = true;
        _model.SelectAsset("assets/board.png");

        EXPECT_FALSE(View().canChange);
        EXPECT_NE(View().deleteHint.find("scene:Main"), String::npos) << View().deleteHint.c_str();
        Command(EditorCommandIds::kAssetBrowserDelete);
        EXPECT_FALSE(View().change.deleteOpen);
        EXPECT_FALSE(View().message.empty());

        // A save by a hotkey: the command reaches the model, which looks again in its next update
        _sceneDirty = false;
        Command(EditorCommandIds::kSceneSave);
        _model.Update();
        EXPECT_TRUE(View().canChange);

        // And a save with no command is seen when the pointer comes back to the panel
        _sceneDirty = true;
        _model.NotePointerOver(true);
        _model.Update();
        EXPECT_FALSE(View().canChange);
    }

    TEST_F(AssetBrowserPanelModelTest, AConfigIsOfferedNoDelete) {
        Open();
        _model.SelectAsset("config/GameConfig.xml");

        EXPECT_FALSE(View().canChange);
        Command(EditorCommandIds::kAssetBrowserDelete);
        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_FALSE(View().change.deleteOpen);
        EXPECT_TRUE(OnDisk("config/GameConfig.xml"));
    }

    TEST_F(AssetBrowserPanelModelTest, TheDialogListsTheUsersAndCancelChangesNothing) {
        Write("config/GameConfig.xml", "<GameConfig\n  icon=\"assets/board.png\"/>");
        Open();
        _model.SelectAsset("assets/board.png");

        Command(EditorCommandIds::kAssetBrowserDelete);

        EXPECT_TRUE(View().change.deleteOpen);
        EXPECT_TRUE(View().change.inUse);
        EXPECT_FALSE(View().change.unused);
        EXPECT_EQ(Users(), (Vector<String>{"config/GameConfig.xml, line 2"}));

        Command(EditorCommandIds::kAssetBrowserCancel);
        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_FALSE(View().change.deleteOpen);
        EXPECT_TRUE(OnDisk("assets/board.png"));
        EXPECT_TRUE(_evicted.empty());
    }

    TEST_F(AssetBrowserPanelModelTest, AScriptThatNamesAFileIsAmongItsUsers) {
        Write("assets/spawn.luau", "local icon = \"assets/board.png\"\n");
        Open();
        _model.SelectAsset("assets/board.png");

        Command(EditorCommandIds::kAssetBrowserDelete);

        EXPECT_TRUE(View().change.inUse);
        EXPECT_FALSE(View().change.unused);
        EXPECT_EQ(Users(), (Vector<String>{"assets/spawn.luau, line 1"}));
    }

    TEST_F(AssetBrowserPanelModelTest, AConfirmedDeleteRemovesTheFileFromTheDiskAndTheList) {
        Open();
        _model.SelectAsset("assets/board.png");

        Command(EditorCommandIds::kAssetBrowserDelete);
        ASSERT_TRUE(View().change.unused);
        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_FALSE(OnDisk("assets/board.png"));
        EXPECT_FALSE(View().change.deleteOpen);
        EXPECT_FALSE(View().hasSelection);
        EXPECT_TRUE(View().message.empty());
        EXPECT_EQ(_evicted, (Vector<String>{"assets/board.png"}));
        EXPECT_EQ(Listed(), (Vector<String>{"assets/click.wav", "config/GameConfig.xml"}));
    }

    TEST_F(AssetBrowserPanelModelTest, AConfirmedDeleteAndRenameKeepTheFileInAPointFirst) {
        Open();
        _model.SelectAsset("assets/board.png");
        Command(EditorCommandIds::kAssetBrowserDelete);
        _sceneDirty = true;
        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_EQ(_kept, Vector<String>()) << "a refused confirm changes nothing, so it keeps nothing";
        _sceneDirty = false;
        Command(EditorCommandIds::kAssetBrowserConfirm);
        ASSERT_FALSE(OnDisk("assets/board.png"));

        _model.SelectAsset("assets/click.wav");
        Command(EditorCommandIds::kAssetBrowserRename);
        View().change.newName = "tap";
        _model.Update();
        Command(EditorCommandIds::kAssetBrowserConfirm);
        ASSERT_TRUE(OnDisk("assets/tap.wav"));

        EXPECT_EQ(_kept, (Vector<String>{"Before deleting assets/board.png", "Before renaming assets/click.wav"}));
    }

    TEST_F(AssetBrowserPanelModelTest, AFileNoPointHoldsGoesOnlyOnASecondConfirm) {
        Open();
        _model.SelectAsset("assets/board.png");
        _keepRefusal = "no room";

        Command(EditorCommandIds::kAssetBrowserDelete);
        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_TRUE(OnDisk("assets/board.png"));
        EXPECT_TRUE(View().change.deleteOpen);
        EXPECT_NE(View().change.problem.find("no room"), String::npos) << View().change.problem.c_str();

        // A dialog opened again asks again
        Command(EditorCommandIds::kAssetBrowserCancel);
        Command(EditorCommandIds::kAssetBrowserDelete);
        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_TRUE(OnDisk("assets/board.png"));

        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_FALSE(OnDisk("assets/board.png"));
    }

    TEST_F(AssetBrowserPanelModelTest, TheDialogAndTheLineTellACookedFormThatStaysFromALowerLayer) {
        Write("config/nodes/Hud.xml", "<node name=\"Hud\"/>");
        Write("config/nodes/Hud.bin");
        Write("config/nodes/Score.xml", "<node name=\"Score\"/>");
        Write("engine/config/nodes/Score.xml", "<node name=\"Score\"/>");
        Open();

        _model.SelectAsset("config/nodes/Hud.xml");
        Command(EditorCommandIds::kAssetBrowserDelete);
        EXPECT_TRUE(View().change.cookedFormStays);
        EXPECT_FALSE(View().change.lowerLayerShows);
        Command(EditorCommandIds::kAssetBrowserConfirm);
        ASSERT_FALSE(OnDisk("config/nodes/Hud.xml"));
        EXPECT_NE(View().message.find("cooked form"), String::npos) << View().message.c_str();

        _model.SelectAsset("config/nodes/Score.xml");
        Command(EditorCommandIds::kAssetBrowserRename);
        EXPECT_FALSE(View().change.cookedFormStays);
        EXPECT_TRUE(View().change.lowerLayerShows);
        View().change.newName = "Points";
        _model.Update();
        Command(EditorCommandIds::kAssetBrowserConfirm);
        ASSERT_TRUE(OnDisk("config/nodes/Points.xml"));
        EXPECT_NE(View().message.find("lower layer"), String::npos) << View().message.c_str();
    }

    TEST_F(AssetBrowserPanelModelTest, AConfirmedRenameSelectsTheRenamedFile) {
        Open();
        _model.SelectAsset("assets/board.png");

        Command(EditorCommandIds::kAssetBrowserRename);
        ASSERT_TRUE(View().change.renameOpen);
        EXPECT_EQ(View().change.newName, "board");
        EXPECT_FALSE(View().change.canConfirm);
        EXPECT_FALSE(View().change.nameRefused);

        View().change.newName = "click.x y";
        _model.Update();
        EXPECT_FALSE(View().change.canConfirm);
        EXPECT_TRUE(View().change.nameRefused);

        View().change.newName = "table";
        _model.Update();
        ASSERT_TRUE(View().change.canConfirm);
        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_FALSE(OnDisk("assets/board.png"));
        EXPECT_TRUE(OnDisk("assets/table.png"));
        EXPECT_FALSE(View().change.renameOpen);
        EXPECT_EQ(View().selectedPath, "assets/table.png");
        EXPECT_EQ(_evicted, (Vector<String>{"assets/board.png"}));
    }

    TEST_F(AssetBrowserPanelModelTest, ANewNameTakesTheLastProblemAway) {
        Open();
        _model.SelectAsset("assets/board.png");
        Command(EditorCommandIds::kAssetBrowserRename);
        View().change.newName = "table";
        _model.Update();
        _sceneDirty = true;
        Command(EditorCommandIds::kAssetBrowserConfirm);
        ASSERT_FALSE(View().change.problem.empty());

        View().change.newName = "desk";
        _model.Update();
        EXPECT_TRUE(View().change.problem.empty());
    }

    TEST_F(AssetBrowserPanelModelTest, AChangeBetweenTheDialogAndTheConfirmIsShownAndNothingHappens) {
        Open();
        _model.SelectAsset("assets/board.png");
        Command(EditorCommandIds::kAssetBrowserDelete);
        ASSERT_TRUE(View().change.unused);

        _sceneDirty = true;
        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_TRUE(View().change.deleteOpen);
        EXPECT_FALSE(View().change.problem.empty());
        EXPECT_TRUE(OnDisk("assets/board.png"));

        // The save that cleared it wrote a use of the file
        _sceneDirty = false;
        Write("config/GameConfig.xml", "<GameConfig icon=\"assets/board.png\"/>");
        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_TRUE(View().change.deleteOpen);
        EXPECT_TRUE(View().change.inUse);
        EXPECT_EQ(Users(), (Vector<String>{"config/GameConfig.xml, line 1"}));
        EXPECT_TRUE(OnDisk("assets/board.png"));

        // The file itself was written over
        Write("assets/board.png", "another picture");
        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_TRUE(OnDisk("assets/board.png"));
        EXPECT_EQ(_kept, Vector<String>()) << "a confirm that only shows the change keeps nothing";

        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_FALSE(OnDisk("assets/board.png"));
    }

    TEST_F(AssetBrowserPanelModelTest, AConfirmedRenameAndDeleteTellWhereTheFileWentAndARefusedOneTellsNothing) {
        const AssetMovedProbe moved;
        Open();
        _model.SelectAsset("assets/board.png");
        Command(EditorCommandIds::kAssetBrowserRename);
        View().change.newName = "table";
        _model.Update();
        _sceneDirty = true;
        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_TRUE(moved.moves.empty());

        _sceneDirty = false;
        Command(EditorCommandIds::kAssetBrowserConfirm);
        Command(EditorCommandIds::kAssetBrowserDelete);
        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_EQ(moved.moves, (Vector<String>{"assets/board.png -> assets/table.png", "assets/table.png -> "}));
    }

    TEST_F(AssetBrowserPanelModelTest, TheSelectedAssetIsToldOncePerChangeAndNotPerFrame) {
        const AssetSelectedProbe selected;
        Open();
        _model.EndUpdate();
        EXPECT_TRUE(selected.paths.empty()) << "nothing was selected, nothing changed";

        _model.NoteAssetClick("assets/board.png"_intern);
        _model.EndUpdate();
        _model.Update();
        _model.EndUpdate();
        _model.NoteAssetClick("assets/board.png"_intern);
        _model.EndUpdate();
        EXPECT_EQ(selected.paths, (Vector<String>{"assets/board.png"})) << "the same tile again is no change";

        _model.NoteAssetClick("assets/click.wav"_intern);
        _model.EndUpdate();
        EXPECT_EQ(selected.paths, (Vector<String>{"assets/board.png", "assets/click.wav"}));
    }

    TEST_F(AssetBrowserPanelModelTest, ARenameIsOneEventWithTheNewPathAndADeleteClearsTheSelection) {
        const AssetSelectedProbe selected;
        Open();
        _model.NoteAssetClick("assets/board.png"_intern);
        _model.EndUpdate();

        Command(EditorCommandIds::kAssetBrowserRename);
        View().change.newName = "table";
        _model.Update();
        Command(EditorCommandIds::kAssetBrowserConfirm);
        _model.EndUpdate();
        EXPECT_EQ(selected.paths, (Vector<String>{"assets/board.png", "assets/table.png"}));

        Command(EditorCommandIds::kAssetBrowserDelete);
        Command(EditorCommandIds::kAssetBrowserConfirm);
        _model.EndUpdate();
        EXPECT_EQ(selected.paths, (Vector<String>{"assets/board.png", "assets/table.png", ""}));
    }

    TEST_F(AssetBrowserPanelModelTest, ClosingThePanelDropsTheQuestion) {
        Open();
        _model.SelectAsset("assets/board.png");
        Command(EditorCommandIds::kAssetBrowserDelete);

        _model.OnOpenChanged(false);
        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_FALSE(View().change.deleteOpen);
        EXPECT_TRUE(OnDisk("assets/board.png"));
    }

    TEST_F(AssetBrowserPanelModelTest, CreateMakesAShapeOrASoundAndSelectsItWhateverTheSearchHid) {
        Open();
        View().search = "rook";
        View().typeFilter = AssetTypeFilter::Sound;
        ASSERT_TRUE(Command(EditorCommandIds::kAssetBrowserMake));
        ASSERT_TRUE(View().make.open);
        View().make.name = "ball";
        View().make.sprite = "ball";

        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_FALSE(View().make.open);
        EXPECT_TRUE(OnDisk("assets/textures/ball.png"));
        EXPECT_EQ(View().selectedPath, "assets/textures/ball.png");
        EXPECT_TRUE(_model.GetTree().FindRow(_model.GetCatalog(), "assets/textures/ball.png"_intern).has_value()) << "nothing the person searched for hides it";
        EXPECT_NE(_library.GetSprite("ball"_intern), nullptr);

        Command(EditorCommandIds::kAssetBrowserMake);
        EXPECT_TRUE(View().make.name.empty());
        View().make.kind = static_cast<int32_t>(AssetMakeKind::Coin);
        _model.Update();
        EXPECT_TRUE(View().make.isSound);
        EXPECT_FALSE(View().make.isPicture);
        EXPECT_EQ(View().make.pitch, GetDefaultMakePitch(AssetMakeKind::Coin));
        View().make.name = "ding";

        // The color and size of the picture made before are not sent with a sound
        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_FALSE(View().make.open) << View().make.problem.c_str();
        EXPECT_TRUE(OnDisk("assets/sounds/ding.wav"));
        EXPECT_EQ(View().selectedPath, "assets/sounds/ding.wav");
    }

    TEST_F(AssetBrowserPanelModelTest, CreateMakesAHeightMapOfThePickedSide) {
        Open();
        ASSERT_TRUE(Command(EditorCommandIds::kAssetBrowserMake));
        ASSERT_NO_FATAL_FAILURE(PickKind("HeightMap"));
        ASSERT_TRUE(View().make.isHeightMap);
        EXPECT_FALSE(View().make.isPicture);
        EXPECT_FALSE(View().make.isSound);
        const auto shown = static_cast<size_t>(View().make.side);
        ASSERT_LT(shown, View().make.sides.size());
        EXPECT_EQ(View().make.sides[shown], "257");
        EXPECT_EQ(View().make.sides.front(), "3");
        EXPECT_EQ(View().make.sides.back(), "4097");
        View().make.side = static_cast<int32_t>(eastl::find(View().make.sides.begin(), View().make.sides.end(), String("129")) - View().make.sides.begin());
        View().make.name = "ground";

        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_FALSE(View().make.open) << View().make.problem.c_str();
        EXPECT_EQ(View().selectedPath, "assets/terrain/ground.r16");
        EXPECT_EQ(View().selectedKind, AssetKind::HeightMap);
        EXPECT_EQ(ReadFile(_dir / "assets/terrain/ground.r16").size(), size_t{129} * 129 * 2);
    }

    TEST_F(AssetBrowserPanelModelTest, ARefusedCreateStaysOpenWithItsSentence) {
        Open();
        Command(EditorCommandIds::kAssetBrowserMake);
        View().make.folder = "assets";
        View().make.name = "board";

        Command(EditorCommandIds::kAssetBrowserConfirm);

        EXPECT_TRUE(View().make.open);
        EXPECT_FALSE(View().make.problem.empty());
        EXPECT_FALSE(View().make.problem.empty());
        EXPECT_EQ(ReadFile(_dir / "assets/board.png"), "x");

        Command(EditorCommandIds::kAssetBrowserCancel);
        EXPECT_FALSE(View().make.open);
    }

    TEST_F(AssetBrowserPanelModelTest, CreateMakesAContentFileThroughTheContentDocumentsAndAsksForItsWindow) {
        ASSERT_NO_FATAL_FAILURE(MountForLoaders());
        ShaderLibrary shaders;
        CompiledShader shader;
        shader.name = "BrowserProbe";
        shaders.Add(std::move(shader));
        ConfigManager configs{_fileSystem};
        configs.Initialize();
        MaterialDocumentSource materials{_fileSystem, shaders, CoreManager::GetResourceManager()};
        XmlShapeDocumentSource shapes{_fileSystem, XmlShapeRegistry::GetInstance(), [&configs] { return &configs; }};
        const ContentDocumentsHandle materialsHandle = _contentDocuments.Add(materials);
        const ContentDocumentsHandle shapesHandle = _contentDocuments.Add(shapes);
        const OpenRequestProbe opened;
        Open();
        View().search = "rook";

        Command(EditorCommandIds::kAssetBrowserMake);
        ASSERT_NO_FATAL_FAILURE(PickKind("material: assets/[<folder>/]<name>.material.xml"));
        EXPECT_TRUE(View().make.isContent);
        EXPECT_TRUE(View().make.pathEditable);
        const Vector<String>& choices = View().make.choices;
        const auto choice = eastl::find(choices.begin(), choices.end(), String("BrowserProbe"));
        ASSERT_NE(choice, choices.end());
        View().make.choice = static_cast<int32_t>(choice - choices.begin());

        View().make.path = "config/water.material.xml";
        Command(EditorCommandIds::kAssetBrowserConfirm);
        EXPECT_TRUE(View().make.open);
        EXPECT_FALSE(View().make.problem.empty()) << "a material is made under assets/ only";
        EXPECT_FALSE(OnDisk("config/water.material.xml"));

        View().make.path = "assets/materials/water.material.xml";
        Command(EditorCommandIds::kAssetBrowserConfirm);
        _model.EndUpdate();

        EXPECT_FALSE(View().make.open) << View().make.problem.c_str();
        EXPECT_NE(ReadFile(_dir / "assets/materials/water.material.xml").find("BrowserProbe"), String::npos);
        EXPECT_EQ(View().selectedPath, "assets/materials/water.material.xml");
        EXPECT_EQ(opened.paths, (Vector<PoolString>{"assets/materials/water.material.xml"_intern}));

        Command(EditorCommandIds::kAssetBrowserMake);
        ASSERT_NO_FATAL_FAILURE(PickKind("config: config/UIStrings.xml"));
        EXPECT_FALSE(View().make.pathEditable) << "a kind of one file";
        EXPECT_TRUE(View().make.choices.empty());
        Command(EditorCommandIds::kAssetBrowserConfirm);
        _model.EndUpdate();

        EXPECT_FALSE(View().make.open) << View().make.problem.c_str();
        EXPECT_EQ(View().selectedPath, "config/UIStrings.xml");
        EXPECT_EQ(Back(opened.paths).ToStringView(), "config/UIStrings.xml");

        // A file that is there is offered no more
        Command(EditorCommandIds::kAssetBrowserMake);
        const Vector<AssetMakeRow>& rows = View().make.kinds;
        EXPECT_TRUE(eastl::none_of(rows.begin(), rows.end(), [](const AssetMakeRow& row) { return row.label == "config: config/UIStrings.xml"; }));
        CoreManager::GetResourceManager().ClearCache();
    }

    TEST_F(AssetBrowserPanelModelTest, ASteadyUpdateAllocatesNothing) {
        Open();
        View().search = "a name that is longer than any small string buffer";
        _model.Update();

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < 3; ++frame) {
                _model.Update();
            }
        });
    }

    TEST_F(AssetBrowserPanelModelTest, ARevealRequestOpensAClosedPanelAndNeverClosesAnOpenOne) {
        FilesPanelProbe panel;
        const EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kAssetBrowser, panel);
        ProbeEditorLayoutHost host(_dir / "user");
        const EditorLayoutHostHandle hostHandle = EditorLayoutHostRegistry::GetInstance().Register(host);
        _model.Initialize();

        AssetRevealRequestEvent::Emit("assets/pieces/rook.png"_intern);

        EXPECT_TRUE(panel.open);
        EXPECT_EQ(_model.GetSelectedFile(), "assets/pieces/rook.png"_intern);
        EXPECT_EQ(host.phonePages.GetCurrent(), EditorPanelIds::kAssetBrowser);

        AssetRevealRequestEvent::Emit("assets/board.png"_intern);

        EXPECT_TRUE(panel.open);
        EXPECT_EQ(_model.GetSelectedFile(), "assets/board.png"_intern);
    }

    TEST_F(AssetBrowserPanelModelTest, TheConfigsCommandOpensAClosedPanelWithItsChip) {
        FilesPanelProbe panel;
        const EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kAssetBrowser, panel);
        _model.Initialize();

        EditorCommandEvent::Emit(EditorCommandIds::kViewConfigEditor);

        EXPECT_TRUE(panel.open);
        EXPECT_EQ(View().typeFilter, AssetTypeFilter::Config);
    }

    TEST_F(AssetBrowserPanelModelTest, TheSpritesCommandShowsTheLibraryFileAndTheSpritesChipWithoutOne) {
        FilesPanelProbe panel;
        const EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kAssetBrowser, panel);
        _model.Initialize();

        EditorCommandEvent::Emit(EditorCommandIds::kViewSpriteLibrary);

        EXPECT_TRUE(panel.open);
        EXPECT_EQ(View().typeFilter, AssetTypeFilter::Texture);

        FakeSpriteDetail sprites;
        sprites.libraryFile = "config/GameConfig.xml";
        const SpriteDetailHandle registered = SpriteDetailRegistry::GetInstance().Register(sprites);
        EditorCommandEvent::Emit(EditorCommandIds::kViewSpriteLibrary);

        EXPECT_EQ(_model.GetSelectedFile(), "config/GameConfig.xml"_intern);
    }

    TEST_F(AssetBrowserPanelModelTest, ARevealRequestOfAKindSetsTheChipAndOneOfAnUnlistedPathSaysSo) {
        Open();
        View().search = "rook";

        AssetRevealRequestEvent::Emit(AssetTypeFilter::Config);

        EXPECT_EQ(View().typeFilter, AssetTypeFilter::Config);
        EXPECT_TRUE(View().search.empty());
        EXPECT_EQ(Listed(), Vector<String>{"config/GameConfig.xml"});

        AssetRevealRequestEvent::Emit("config/Gone.xml"_intern);

        EXPECT_FALSE(View().message.empty());
        EXPECT_TRUE(_model.GetSelectedFile().Empty());
    }

    TEST_F(AssetBrowserPanelModelTest, AFileIsMarkedUnsavedAfterACauseAndUntilTheReadingThatFollowsItsSave) {
        bool dirty = false;
        const EditorDocumentsHandle source = _documents.Add([&dirty](Vector<EditorDocumentState>& out) {
            EditorDocumentState document;
            document.id = "config:GameConfig";
            document.path = "config/GameConfig.xml";
            document.dirty = dirty;
            out.push_back(std::move(document));
        });
        const PoolString config = "config/GameConfig.xml"_intern;
        const auto frames = [this](uint32_t count) {
            for (uint32_t i = 0; i < count; ++i) {
                _model.Update();
                _model.EndUpdate();
            }
        };
        Open();
        frames(2 * AssetBrowserPanelModel::kUnsavedReadDelay);

        dirty = true;
        frames(AssetBrowserPanelModel::kUnsavedReadDelay);
        EXPECT_FALSE(_model.IsUnsaved(config)) << "nothing happened that could have made an edit, so nothing was asked";
        ExpectNoAllocations([&] { frames(AssetBrowserPanelModel::kUnsavedReadDelay); });

        // A client touched a node: the edit it made is read a few frames later
        _service.ReportTouch(_agent.Get(), 1);
        frames(AssetBrowserPanelModel::kUnsavedReadDelay);
        EXPECT_TRUE(_model.IsUnsaved(config));
        EXPECT_FALSE(_model.IsUnsaved("assets/board.png"_intern));

        // A cause that comes while another is counted down gets a reading of its own, a whole delay later
        _model.NoteUnsavedCause();
        frames(1);
        Command(EditorCommandIds::kAssetBrowserCollapseAll);
        frames(AssetBrowserPanelModel::kUnsavedReadDelay - 1);
        dirty = false;
        frames(AssetBrowserPanelModel::kUnsavedReadDelay);
        EXPECT_FALSE(_model.IsUnsaved(config));
    }

}  // namespace BECore::Tests
