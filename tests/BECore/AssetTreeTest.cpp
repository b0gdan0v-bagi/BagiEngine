#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetBrowser/Tree/AssetTree.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr int kManyFolders = 30;
        constexpr int kFewFolders = 2;
        constexpr int kFilesInFolder = 100;

        Vector<PoolString> Paths(std::initializer_list<StringView> texts) {
            Vector<PoolString> paths;
            for (const StringView text : texts) {
                paths.push_back(PoolString::Intern(text));
            }
            return paths;
        }

    }  // namespace

    /// A tree over a catalog of a content root on disk
    class AssetTreeTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _dir = TestTempDirectory("assettree");
            MakeEmptyDirectory(_dir);
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        void Write(StringView file, StringView text = "x") {
            WriteFile(_dir / file, text);
        }

        void WriteSmallContent() {
            Write("assets/board.png");
            Write("assets/menu.wav");
            Write("assets/pieces/move.wav");
            Write("assets/pieces/rook.png");
            Write("assets/pieces/white/queen.png");
            Write("config/Game.xml", "<Game/>");
            Write("config/levels/world_01/level.xml", "<Level/>");
        }

        void List() {
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();
            _catalog.Rebuild(_fileSystem);
        }

        void Rebuild() {
            _tree.Rebuild(_catalog, {_search, _filter, {_changed.data(), _changed.size()}, {_recent.data(), _recent.size()}});
        }

        /// The rows as text, indented by depth: `[Recent]` for a header, `v name (count)` or `> name (count)` for a folder, the name for a file
        Vector<String> Rows() {
            Rebuild();
            Vector<String> lines;
            for (const AssetTreeRow& row : _tree.GetRows()) {
                if (row.kind == AssetTreeRowKind::Header) {
                    lines.push_back("[{}]"_format(EnumUtils<AssetTreeSection>::ToString(row.section)));
                    continue;
                }
                const PoolString path = AssetTree::GetPath(_catalog, row);
                const String indent(row.depth * 2, ' ');
                const StringView name = PathFilename(path.ToStringView());
                if (row.kind == AssetTreeRowKind::Folder) {
                    lines.push_back("{}{} {} ({})"_format(indent, row.open ? "v" : ">", name, row.count));
                } else {
                    lines.push_back("{}{}"_format(indent, name));
                }
            }
            return lines;
        }

        Path _dir;
        FileSystem _fileSystem;
        AssetCatalog _catalog;
        AssetTree _tree;
        String _search;
        AssetTypeFilter _filter = AssetTypeFilter::All;
        Vector<PoolString> _changed;
        Vector<PoolString> _recent;
    };

    TEST_F(AssetTreeTest, FoldersComeBeforeFilesAndCountWhatPassesTheFilter) {
        WriteSmallContent();
        List();

        EXPECT_EQ(Rows(), (Vector<String>{"v assets (5)", "  > pieces (3)", "  board.png", "  menu.wav", "v config (2)", "  > levels (1)", "  Game.xml"}));

        _filter = AssetTypeFilter::Sound;
        _tree.SetOpen("assets/pieces"_intern, true);
        EXPECT_EQ(Rows(), (Vector<String>{"v assets (2)", "  v pieces (1)", "    move.wav", "  menu.wav"}));
        EXPECT_EQ(_tree.GetKindCount(AssetTypeFilter::All), 7u) << "the chips count the catalog, not the list";
        EXPECT_EQ(_tree.GetKindCount(AssetTypeFilter::Texture), 3u);
        EXPECT_EQ(_tree.GetKindCount(AssetTypeFilter::Config), 2u);
    }

    TEST_F(AssetTreeTest, ASearchMatchesEveryWordInThePathAndOpensWhatItListsUntilItIsCleared) {
        WriteSmallContent();
        List();
        const Vector<String> closed = Rows();
        const uint32_t revision = _tree.GetOpenRevision();

        _search = "  LEVEL world_01 ";
        EXPECT_EQ(Rows(), (Vector<String>{"v config (1)", "  v levels (1)", "    v world_01 (1)", "      level.xml"}));

        _search = "pieces png";
        EXPECT_EQ(Rows(), (Vector<String>{"v assets (2)", "  v pieces (2)", "    v white (1)", "      queen.png", "    rook.png"}));

        _search = "rook queen";
        EXPECT_TRUE(Rows().empty());

        _search = "  ";
        EXPECT_EQ(Rows(), closed) << "spaces alone search for nothing";
        EXPECT_EQ(_tree.GetOpenRevision(), revision);
    }

    TEST_F(AssetTreeTest, RevealOpensWhatIsAboveAndCollapseAllClosesTheMountsToo) {
        WriteSmallContent();
        List();

        EXPECT_EQ(_tree.Reveal(_catalog, "assets/pieces/white/queen.png"), Optional<PoolString>("assets/pieces/white/queen.png"_intern));
        EXPECT_EQ(Rows(), (Vector<String>{"v assets (5)", "  v pieces (3)", "    v white (1)", "      queen.png", "    move.wav", "    rook.png", "  board.png", "  menu.wav", "v config (2)",
                                          "  > levels (1)", "  Game.xml"}));
        EXPECT_EQ(_tree.FindRow(_catalog, "assets/pieces/rook.png"_intern), Optional<uint32_t>(5u));

        _tree.CollapseAll();
        EXPECT_EQ(Rows(), (Vector<String>{"> assets (5)", "> config (2)"}));
        EXPECT_FALSE(_tree.FindRow(_catalog, "assets/pieces/rook.png"_intern).has_value());

        const uint32_t revision = _tree.GetOpenRevision();
        EXPECT_FALSE(_tree.Reveal(_catalog, "assets/pieces/pawn.png").has_value());
        EXPECT_FALSE(_tree.Reveal(_catalog, "assets/nothing").has_value());
        EXPECT_EQ(_tree.GetOpenRevision(), revision);

        EXPECT_TRUE(_tree.Reveal(_catalog, "config/levels").has_value());
        EXPECT_EQ(Rows(), (Vector<String>{"> assets (5)", "v config (2)", "  v levels (1)", "    > world_01 (1)", "  Game.xml"})) << "a folder is opened itself";
    }

    TEST_F(AssetTreeTest, SectionsStandAboveTheTreeOnlyWithNoSearchAndTheFilterAll) {
        WriteSmallContent();
        List();
        _tree.CollapseAll();
        _changed = Paths({"config/Game.xml", "assets/gone.png"});
        _recent = Paths({"assets/pieces/rook.png", "assets/gone.png", "assets/menu.wav", "assets/board.png", "assets/pieces/move.wav"});

        EXPECT_EQ(Rows(), (Vector<String>{"[Changed]", "Game.xml", "[Recent]", "rook.png", "menu.wav", "board.png", "[All]", "> assets (5)", "> config (2)"}));

        _search = "rook";
        EXPECT_EQ(Rows().front(), "v assets (1)");
        _search.clear();
        _filter = AssetTypeFilter::Texture;
        EXPECT_EQ(Rows(), (Vector<String>{"> assets (3)"}));

        _filter = AssetTypeFilter::All;
        _changed = Paths({"assets/gone.png"});
        _recent.clear();
        EXPECT_EQ(Rows(), (Vector<String>{"> assets (5)", "> config (2)"})) << "a section that lists nothing has no header";
    }

    TEST_F(AssetTreeTest, TheFoldersAboveARowStartAtTheMount) {
        WriteSmallContent();
        List();
        _recent = Paths({"assets/pieces/white/queen.png"});
        Rebuild();
        Vector<uint32_t> folders;

        AssetTree::GetParentFolders(_catalog, At(_tree.GetRows(), 1), folders);

        Vector<String> above;
        for (const uint32_t folder : folders) {
            above.push_back(String(At(_catalog.GetFolders(), folder).path.ToStringView()));
        }
        EXPECT_EQ(above, (Vector<String>{"assets", "assets/pieces", "assets/pieces/white"}));
    }

    TEST_F(AssetTreeTest, ASecondRebuildOfThousandsOfFilesAllocatesNothing) {
        // Without the tracker nothing is counted, so a small tree does for the other checks
        const int folders = AllocTracker::kEnabled ? kManyFolders : kFewFolders;
        for (int folder = 0; folder < folders; ++folder) {
            for (int file = 0; file < kFilesInFolder; ++file) {
                Write("assets/many_{}/file_{}.wav"_format(folder, file));
            }
        }
        List();
        for (int folder = 0; folder < folders; ++folder) {
            _tree.SetOpen(PoolString::Intern("assets/many_{}"_format(folder)), true);
        }
        _recent = Paths({"assets/many_0/file_0.wav"});
        _search = "file many";
        Rebuild();
        _search.clear();
        Rebuild();
        // The header of each section, its file, the mount, the folders and every file
        const size_t rows = 3u + 1u + folders + folders * kFilesInFolder;
        ASSERT_EQ(_tree.GetRows().size(), rows);

        ExpectNoAllocations([&] {
            Rebuild();
            _search = "file many";
            Rebuild();
            _search.clear();
            Rebuild();
        });
    }

}  // namespace BECore::Tests
