#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/Find/FindModel.h>
#include <Widgets/EditorLayout/HotkeyMap.h>
#include <Widgets/EditorLayout/PhonePanelTable.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kScenes = R"(<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes><node name="Board"><children><node name="Cell"/><node name="Cell"><children><node name="Gem"/></children></node></children></node></nodes></scene>
  <scene type="Scene" name="Menu"><nodes><node name="Title"/></nodes></scene>
</scenes></SceneManager>)";

        constexpr size_t kManyFiles = 2000;

        PanelListRow MakePanel(PoolString id, StringView tab, StringView command, StringView line) {
            PanelListRow row;
            row.id = id;
            row.title = String(tab);
            row.command = String(command);
            row.line = String(line);
            return row;
        }

        /// The id of the panel the Phone layout hides under @p title
        PoolString HiddenPanel(StringView title) {
            for (const PhonePanelRow& row : GetPhonePanelTable()) {
                if (row.policy == PhonePolicy::Hidden && row.title == title) {
                    return row.id;
                }
            }
            ADD_FAILURE() << "the Phone layout hides no " << String(title).c_str();
            return {};
        }

        class FindModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _dir = TestTempDirectory("findmodel");
                MakeEmptyDirectory(_dir);
                Write("assets/board.png");
                Write("assets/sounds/click.wav");
                Write("config/GameConfig.xml", "<GameConfig/>");
                _fileSystem.AddContentRoot(_dir);
                _fileSystem.Initialize();
                _backend = New<FakeFileWatchBackend>();
                _watcher.Start(_backend);
                _model.SetFileSystem(_fileSystem);
                _model.SetWatcher(_watcher);

                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScenes));
                _scenes = New<SceneManager>();
                _scenes->Deserialize(deserializer);
                _scenes->Initialize();
                _scenes->SetActiveScene("Main"_intern);

                _panels.push_back(MakePanel("SceneEditor"_intern, "Hierarchy", "view.sceneEditor", "The hierarchy of the scene and the inspector of the selected node"));
                _panels.push_back(MakePanel(HiddenPanel("Export"), "Export", "view.export", "Builds the app"));
                for (const EditorCommand& command : GetEditorCommands()) {
                    _commands.push_back(command);
                }
                _sources.commands = {_commands.data(), _commands.size()};
                _sources.hotkeys = &_hotkeys;
                _sources.scenes = _scenes.Get();
            }

            void TearDown() override {
                _scenes.Reset();
                RemoveDirectory(_dir);
            }

            void Write(StringView file, StringView text = "x") {
                WriteFile(_dir / file, text);
            }

            void Open() {
                _sources.panels = {_panels.data(), _panels.size()};
                _model.Open(_sources);
            }

            /// Reports @p path as the platform does and lets the watcher's settle window pass; the model is not updated
            void Notify(StringView path) {
                _backend->Emit(_dir / path);
                _watcher.Update(_now);
                _now += 2.0 * kFileWatchSettleSeconds;
                _watcher.Update(_now);
            }

            /// The titles of the rows of @p kind for @p query, joined by `|`
            String Titles(StringView query, FindKind kind) {
                _model.Update(query);
                String titles;
                for (const FindRow& row : _model.GetRows()) {
                    if (row.key.kind != kind) {
                        continue;
                    }
                    if (!titles.empty()) {
                        titles += "|";
                    }
                    titles.append(row.title.data(), row.title.size());
                }
                return titles;
            }

            /// The first row titled @p title for @p query
            const FindRow* Row(StringView query, StringView title) {
                _model.Update(query);
                for (const FindRow& row : _model.GetRows()) {
                    if (row.title == title) {
                        return &row;
                    }
                }
                ADD_FAILURE() << "no row " << String(title).c_str();
                return nullptr;
            }

            /// Whether the rows of @p query hold the command @p id
            bool ListsCommand(StringView query, PoolString id) {
                _model.Update(query);
                return eastl::any_of(_model.GetRows().begin(), _model.GetRows().end(), [id](const FindRow& row) { return row.key.kind == FindKind::Command && row.key.name == id; });
            }

            void Choose(StringView query, StringView title) {
                if (const FindRow* const row = Row(query, title)) {
                    _model.NoteChosen(*row);
                }
            }

            /// The titles of the first @p count rows of an empty query
            String Head(size_t count) {
                _model.Update("");
                String titles;
                for (const FindRow& row : _model.GetRows().subspan(0, eastl::min(count, _model.GetRows().size()))) {
                    if (!titles.empty()) {
                        titles += "|";
                    }
                    titles.append(row.title.data(), row.title.size());
                }
                return titles;
            }

            Path _dir;
            FileSystem _fileSystem;
            IntrusivePtr<FakeFileWatchBackend> _backend;
            FileWatcher _watcher{_fileSystem};
            double _now = 1.0;
            IntrusivePtr<SceneManager> _scenes;
            Vector<PanelListRow> _panels;
            Vector<EditorCommand> _commands;
            HotkeyMap _hotkeys;
            FindSources _sources;
            FindModel _model;
        };

    }  // namespace

    TEST_F(FindModelTest, EachKindIsFoundByItsName) {
        Open();
        EXPECT_EQ(Titles("export", FindKind::Panel), "Export");
        EXPECT_EQ(Titles("menu", FindKind::Scene), "Menu");
        EXPECT_EQ(Titles("save all", FindKind::Command).find("Save All"), 0u) << "before what only matches letter by letter";
        EXPECT_EQ(Titles("gem", FindKind::Node), "Gem");
        EXPECT_EQ(Titles("click", FindKind::File), "click.wav");

        const FindRow* const file = Row("click", "click.wav");
        ASSERT_NE(file, nullptr);
        EXPECT_EQ(file->detail, "assets/sounds");
        EXPECT_EQ(file->key.name.ToStringView(), "assets/sounds/click.wav");
        const FindRow* const node = Row("gem", "Gem");
        ASSERT_NE(node, nullptr);
        EXPECT_EQ(node->detail, "Board/Cell[1]") << "the path of the parent";
    }

    TEST_F(FindModelTest, APanelIsTitledByItsCommandAndFoundByItsTabAndLineAndTheCommandIsNotListedAgain) {
        Open();
        for (const StringView query : {"scene editor", "hierarchy", "inspector"}) {
            EXPECT_EQ(Titles(query, FindKind::Panel), "Scene Editor") << String(query).c_str();
            EXPECT_FALSE(ListsCommand(query, "view.sceneEditor"_intern)) << String(query).c_str();
        }
    }

    TEST_F(FindModelTest, APagedLayoutLeavesOutThePanelItHidesAndItsCommand) {
        _sources.paged = true;
        Open();
        EXPECT_EQ(Titles("export", FindKind::Panel), "");
        EXPECT_FALSE(ListsCommand("export", "view.export"_intern));
        EXPECT_EQ(Titles("scene editor", FindKind::Panel), "Scene Editor");
    }

    TEST_F(FindModelTest, APlaySessionLeavesOutTheScenesAndAnAttachedProgramTheNodesToo) {
        _sources.playing = true;
        Open();
        EXPECT_EQ(Titles("menu", FindKind::Scene), "");
        EXPECT_EQ(Titles("gem", FindKind::Node), "Gem");

        _sources.playing = false;
        _sources.remote = true;
        Open();
        EXPECT_EQ(Titles("menu", FindKind::Scene), "");
        EXPECT_EQ(Titles("gem", FindKind::Node), "");
    }

    TEST_F(FindModelTest, ThousandsOfFilesAreListedOnceAndTheRowsAreNotMadeAgainForTheSameQuery) {
        for (size_t i = 0; i < kManyFiles; ++i) {
            Write(Format("assets/tiles/tile_{}.png", i));
        }
        Open();
        ASSERT_TRUE(_model.Update("tile_"));
        EXPECT_EQ(_model.GetRows().size(), FindModel::kMaxFilesShown);
        EXPECT_EQ(_model.GetLeftOver(FindKind::File), kManyFiles - FindModel::kMaxFilesShown);
        EXPECT_EQ(_model.GetRows().front().title, "tile_0.png") << "the best of all, not of the first ones listed";

        const uint32_t listed = _model.GetCatalogRevision();
        Open();
        EXPECT_EQ(_model.GetCatalogRevision(), listed) << "nothing changed on disk";

        ASSERT_TRUE(_model.Update("tile_"));
        const uint32_t made = _model.GetRevision();
        ExpectNoAllocations([this] { EXPECT_FALSE(_model.Update("tile_")); });
        EXPECT_EQ(_model.GetRevision(), made);
    }

    TEST_F(FindModelTest, ANoticeOfTheWatchAndARenameListTheFilesAgain) {
        Open();
        EXPECT_EQ(Titles("late", FindKind::File), "");

        Write("assets/late.png");
        Notify("assets/late.png");
        EXPECT_EQ(Titles("late", FindKind::File), "late.png") << "while the search is open";

        RemoveFileIfPresent(_dir / "assets/late.png");
        Write("assets/later.png");
        AssetMovedEvent::Emit("assets/late.png"_intern, "assets/later.png"_intern);
        EXPECT_EQ(Titles("late", FindKind::File), "later.png");
    }

    TEST_F(FindModelTest, WithNoWatchTheFilesAreListedAtEachOpen) {
        _watcher.Stop();
        Open();
        Write("assets/late.png");
        Open();
        EXPECT_EQ(Titles("late", FindKind::File), "late.png");
    }

    TEST_F(FindModelTest, AnEmptyQueryListsTheChosenThenTheRecentFilesThenTheScenesThenTheCommands) {
        const Vector<String> recent{String("assets/board.png"), String("assets/gone.png"), String("assets/sounds/click.wav")};
        _sources.recentFiles = {recent.data(), recent.size()};
        Open();
        EXPECT_EQ(Head(5).find("board.png|click.wav|Main|Menu|"), 0u) << Head(5).c_str();

        Choose("gem", "Gem");
        Choose("click", "click.wav");
        Open();
        EXPECT_EQ(Head(5), "click.wav|Gem|board.png|Main|Menu");

        // Gem goes with the node above it
        SceneNode& root = _scenes->GetActiveScene()->GetRootNode();
        root.RemoveChild(root.GetChildren().front().Get());
        Open();
        EXPECT_EQ(Head(4), "click.wav|board.png|Main|Menu");
    }

    TEST_F(FindModelTest, ARowThatEndsTheSessionStandsLastAndIsNeverRecent) {
        Open();
        const FindRow* const quit = Row("quit", "Quit");
        ASSERT_NE(quit, nullptr);
        EXPECT_TRUE(quit->ending);
        _model.NoteChosen(*quit);

        _model.Update("");
        const Span<const FindRow> rows = _model.GetRows();
        ASSERT_FALSE(rows.empty());
        EXPECT_FALSE(rows.front().ending);
        EXPECT_TRUE(rows.back().ending);
        const auto firstEnding = eastl::find_if(rows.begin(), rows.end(), [](const FindRow& row) { return row.ending; });
        EXPECT_TRUE(eastl::all_of(firstEnding, rows.end(), [](const FindRow& row) { return row.ending; }));
    }

    TEST_F(FindModelTest, OnlyTheLastChosenAreKept) {
        Vector<String> names;
        for (size_t i = 0; i <= FindModel::kMaxChosenKept; ++i) {
            names.push_back(Format("pick{}.png", i));
            Write(Format("assets/{}", names.back()));
        }
        Open();
        for (const String& name : names) {
            Choose(StringView(name), StringView(name));
        }
        _model.Update("");
        const Span<const FindRow> rows = _model.GetRows();
        ASSERT_GT(rows.size(), FindModel::kMaxChosenKept);
        EXPECT_EQ(rows.front().title, StringView(names.back()));
        const bool oldestListed = eastl::any_of(rows.begin(), rows.end(), [&names](const FindRow& row) { return row.title == StringView(names.front()); });
        EXPECT_FALSE(oldestListed);
    }

}  // namespace BECore::Tests
