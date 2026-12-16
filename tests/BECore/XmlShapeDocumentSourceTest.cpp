// The source of the shaped documents: what it lists, opens and finds, over a registry and a content root of the test's own.

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        const XmlShape& EntryShape() {
            static const XmlShape shape{.attributes = {{.name = "name", .required = true}}};
            return shape;
        }

        constexpr StringView kCfg = "<Cfg name=\"x\"/>\n";
        constexpr StringView kProject = "<project name=\"p\"/>\n";

        ContentAddress At(StringView path) {
            ContentAddress address;
            address.path = String(path);
            return address;
        }

        PropertyValue Text(StringView value) {
            return PropertyValue(std::in_place_type<String>, String(value));
        }

    }  // namespace

    class XmlShapeDocumentSourceTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = TestTempDirectory("BagiEngineXmlShapeDocumentSourceTest");
            MakeEmptyDirectory(_base);
            _root = _base / "root";
            _project = _base / "project";
            MakeDirectory(_root / "assets");
            WriteFile(_root / "config" / "Cfg.xml", kCfg);
            _registry.Register({.stem = "Cfg", .rootElement = "Cfg", .shape = &EntryShape()});
            _registry.Register({.stem = "Absent", .rootElement = "Absent", .shape = &EntryShape()});
            _registry.Register({.projectFile = "project.xml", .rootElement = "project", .shape = &EntryShape()});
        }

        void TearDown() override {
            RemoveDirectory(_base);
        }

        /// @p withProject opens the project folder (holding a manifest), @p withOverlay sets a content overlay. Use through ASSERT_NO_FATAL_FAILURE
        void Start(bool withProject = false, bool withOverlay = false) {
            _fileSystem.AddContentRoot(_root);
            if (withProject) {
                WriteFile(_project / "project.xml", kProject);
                ASSERT_TRUE(_fileSystem.SetProjectFolder(_project));
            }
            if (withOverlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_base / "overlay"));
            }
            _fileSystem.Initialize();
            _source = MakeUnique<XmlShapeDocumentSource>(_fileSystem, _registry);
        }

        /// `<id> <path>` of each row
        Vector<String> Rows() {
            Vector<EditorDocumentState> rows;
            _source->AppendFiles(rows);
            Vector<String> lines;
            for (const EditorDocumentState& row : rows) {
                lines.push_back(Format("{} {}", row.id, row.path));
            }
            return lines;
        }

        Path _base;
        Path _root;
        Path _project;
        FileSystem _fileSystem;
        XmlShapeRegistry _registry;
        UniquePtr<XmlShapeDocumentSource> _source;
    };

    TEST_F(XmlShapeDocumentSourceTest, ARowIsListedForEveryRegisteredFileThatExistsWithItsPathAndFile) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Rows(), (Vector<String>{"config:Cfg config/Cfg.xml"}));
        Vector<EditorDocumentState> rows;
        _source->AppendFiles(rows);
        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(rows[0].kind, EditorDocumentKind::Config);
        EXPECT_EQ(rows[0].file, String((_root / "config" / "Cfg.xml").View()));
        EXPECT_FALSE(rows[0].dirty);
    }

    TEST_F(XmlShapeDocumentSourceTest, AnOpenDocumentIsOneRowAndAFileThatIsNoShapedFileIsLeftToTheNextSource) {
        ASSERT_NO_FATAL_FAILURE(Start());

        const auto opened = _source->Open("config/Cfg.xml");
        ASSERT_TRUE(opened.has_value());
        ASSERT_NE(*opened, nullptr);
        EXPECT_EQ(_source->Open("config/Cfg.xml").value(), *opened);
        EXPECT_EQ(_source->Find("config:Cfg"), *opened);
        EXPECT_EQ(Rows(), (Vector<String>{"config:Cfg config/Cfg.xml"}));

        EXPECT_EQ(_source->Open("config/Other.xml").value(), nullptr);
        EXPECT_EQ(_source->Open("config/cfg.xml.bak").value(), nullptr);
        EXPECT_EQ(_source->Open("config/Absent.xml").value(), nullptr);
        EXPECT_EQ(_source->Open("assets/Cfg.xml").value(), nullptr);
        EXPECT_EQ(_source->Find("config:Absent"), nullptr);
        EXPECT_EQ(_source->Find("uiDocument:config/Cfg.xml"), nullptr);
    }

    TEST_F(XmlShapeDocumentSourceTest, AFindOfAnIdNeverOpenedIsNullAndAFileThatDoesNotLoadIsRefusedAndNotKept) {
        WriteFile(_root / "config" / "Cfg.xml", "<Cfg");
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(_source->Find("config:Cfg"), nullptr);
        const auto opened = _source->Open("config/Cfg.xml");
        ASSERT_FALSE(opened.has_value());
        EXPECT_EQ(opened.error().code, "not_editable");
        EXPECT_EQ(_source->Find("config:Cfg"), nullptr);
    }

    TEST_F(XmlShapeDocumentSourceTest, TheUnsavedRowIsThereWhileTheDocumentIsDirtyAndGoneAfterASave) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ContentDocument* const document = _source->Open("config/Cfg.xml").value();
        ASSERT_NE(document, nullptr);
        Vector<EditorDocumentState> unsaved;
        _source->AppendUnsaved(unsaved);
        EXPECT_TRUE(unsaved.empty());

        ASSERT_TRUE(document->Set(At("name"), Text("y")).has_value());
        _source->AppendUnsaved(unsaved);
        ASSERT_EQ(unsaved.size(), 1u);
        EXPECT_EQ(unsaved[0].id, "config:Cfg");
        EXPECT_TRUE(unsaved[0].dirty);

        ASSERT_TRUE(document->Save().has_value());
        unsaved.clear();
        _source->AppendUnsaved(unsaved);
        EXPECT_TRUE(unsaved.empty());
        EXPECT_EQ(ReadFile(_root / "config" / "Cfg.xml"), "<Cfg name=\"y\" />\n");
    }

    TEST_F(XmlShapeDocumentSourceTest, TheProjectFileIsListedAndOpenedOnlyInsideAnOpenProject) {
        ASSERT_NO_FATAL_FAILURE(Start(/*withProject=*/true));

        EXPECT_EQ(Rows(), (Vector<String>{"config:Cfg config/Cfg.xml", "config:project project.xml"}));
        Vector<EditorDocumentState> rows;
        _source->AppendFiles(rows);
        EXPECT_EQ(rows[1].file, String((_project / "project.xml").View()));
        ContentDocument* const document = _source->Open("project.xml").value();
        ASSERT_NE(document, nullptr);
        EXPECT_EQ(_source->Find("config:project"), document);
        ASSERT_TRUE(document->Set(At("name"), Text("q")).has_value());
        ASSERT_TRUE(document->Save().has_value());
        // A save of the project file is followed by the stamp of the engine's versions (`NoteProjectFileWritten`)
        EXPECT_NE(ReadFile(_project / "project.xml").find("name=\"q\""), String::npos);
        // Only the name the entry has, as the disk spells it
        EXPECT_EQ(_source->Open("Project.xml").value(), nullptr);
    }

    TEST_F(XmlShapeDocumentSourceTest, WithNoProjectTheProjectFileIsNotListedAndIsRefusedWithTheReason) {
        ASSERT_NO_FATAL_FAILURE(Start());

        EXPECT_EQ(Rows(), (Vector<String>{"config:Cfg config/Cfg.xml"}));
        const auto opened = _source->Open("project.xml");
        ASSERT_FALSE(opened.has_value());
        EXPECT_EQ(opened.error().code, "not_editable");
        EXPECT_NE(opened.error().message.find("no project is open"), String::npos) << opened.error().message.c_str();
    }

    TEST_F(XmlShapeDocumentSourceTest, UnderAContentOverlayTheProjectFileIsRefusedBecauseASaveWouldWriteTheRealProject) {
        ASSERT_NO_FATAL_FAILURE(Start(/*withProject=*/true, /*withOverlay=*/true));

        const auto opened = _source->Open("project.xml");
        ASSERT_FALSE(opened.has_value());
        EXPECT_EQ(opened.error().code, "not_editable");
        EXPECT_NE(opened.error().message.find("overlay"), String::npos) << opened.error().message.c_str();
        EXPECT_EQ(ReadFile(_project / "project.xml"), kProject);
        // The files of the config mount still go to the copy
        ContentDocument* const document = _source->Open("config/Cfg.xml").value();
        ASSERT_NE(document, nullptr);
        ASSERT_TRUE(document->Set(At("name"), Text("y")).has_value());
        ASSERT_TRUE(document->Save().has_value());
        EXPECT_EQ(ReadFile(_root / "config" / "Cfg.xml"), kCfg);
        EXPECT_EQ(document->GetInfo().file, String((_base / "overlay" / "config" / "Cfg.xml").View()));
    }

}  // namespace BECore::Tests
