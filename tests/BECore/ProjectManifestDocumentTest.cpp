// project.xml as a document of the doc_* methods, over a temporary project folder: what a save writes and what the stamp of the versions does after it.

#include <BECore/Control/ControlProperty.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Utils/EngineVersion.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // Versions that differ from this program's, so that a save has something to stamp
        constexpr StringView kManifest = R"(<?xml version="1.0"?>
<!-- the manifest of the sample -->
<project name="Sample" startScene="Menu" engineVersion="0.0.1" contentVersion="1" custom="kept" />
)";

        ContentAddress At(StringView path) {
            ContentAddress address;
            address.path = String(path);
            return address;
        }

        PropertyValue Text(StringView value) {
            return PropertyValue(std::in_place_type<String>, String(value));
        }

    }  // namespace

    class ProjectManifestDocumentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = TestTempDirectory("BagiEngineProjectManifestDocumentTest");
            MakeEmptyDirectory(_base);
            _lower = _base / "engine";
            _project = _base / "project";
            MakeDirectory(_lower / "config");
            MakeDirectory(_lower / "assets");
        }

        void TearDown() override {
            RemoveDirectory(_base);
        }

        Path ManifestFile() const {
            return _project / "project.xml";
        }

        /// Opens the project of the test (or none) and makes the source. Use through ASSERT_NO_FATAL_FAILURE
        void Start(StringView manifest = kManifest, bool withProject = true, bool withOverlay = false) {
            WriteFile(ManifestFile(), manifest);
            _fileSystem.AddContentRoot(_lower);
            if (withProject) {
                ASSERT_TRUE(_fileSystem.SetProjectFolder(_project));
            }
            if (withOverlay) {
                ASSERT_TRUE(_fileSystem.SetContentOverlay(_base / "overlay"));
            }
            _fileSystem.Initialize();
            _source = MakeUnique<XmlShapeDocumentSource>(_fileSystem, _registry);
        }

        ContentDocument* Open() {
            const auto opened = _source->Open("project.xml");
            EXPECT_TRUE(opened.has_value());
            return opened ? *opened : nullptr;
        }

        static String Read(ContentDocument& document, StringView path) {
            const std::expected<PropertyValue, ControlError> value = document.Get(At(path));
            if (!value) {
                return String(value.error().code);
            }
            String text;
            JsonWriter writer(text);
            WritePropertyValue(writer, *value);
            return text;
        }

        static String Write(ContentDocument& document, StringView path, StringView value) {
            const std::expected<void, ControlError> written = document.Set(At(path), Text(value));
            return written ? String() : String(written.error().code);
        }

        Path _base;
        Path _lower;
        Path _project;
        FileSystem _fileSystem;
        XmlShapeRegistry _registry;
        UniquePtr<XmlShapeDocumentSource> _source;
    };

    TEST_F(ProjectManifestDocumentTest, TheManifestIsAConfigRowOfTheProjectFolderAndItsVersionsAreReadOnly) {
        ASSERT_NO_FATAL_FAILURE(Start());

        Vector<EditorDocumentState> rows;
        _source->AppendFiles(rows);
        ASSERT_EQ(rows.size(), 1u);
        EXPECT_EQ(rows[0].id, "config:project");
        EXPECT_EQ(rows[0].path, "project.xml");
        EXPECT_EQ(rows[0].file, String(ManifestFile().View()));

        ContentDocument* const document = Open();
        ASSERT_NE(document, nullptr);
        EXPECT_EQ(Read(*document, "name"), "\"Sample\"");
        EXPECT_EQ(Read(*document, "startScene"), "\"Menu\"");
        EXPECT_EQ(Read(*document, "description"), "not_found");
        EXPECT_EQ(Read(*document, "engineVersion"), "\"0.0.1\"");
        EXPECT_EQ(Write(*document, "engineVersion", "9.9.9"), "read_only");
        const auto stamped = document->Set(At("contentVersion"), PropertyValue(std::in_place_type<int64_t>, int64_t{3}));
        ASSERT_FALSE(stamped.has_value());
        EXPECT_EQ(stamped.error().code, "read_only");
        EXPECT_FALSE(document->GetInfo().dirty);
    }

    TEST_F(ProjectManifestDocumentTest, ASaveWritesTheEditsAndThenTheStampMovesTheVersionsWithoutLeavingTheDocumentChanged) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ContentDocument* const document = Open();
        ASSERT_NE(document, nullptr);

        EXPECT_EQ(Write(*document, "startScene", "Level1"), "");
        EXPECT_EQ(Write(*document, "description", "A sample"), "");
        EXPECT_TRUE(document->GetInfo().dirty);
        ASSERT_TRUE(document->Save().has_value());

        const std::expected<ProjectManifest, String> manifest = ReadProjectManifest(_project);
        ASSERT_TRUE(manifest.has_value());
        EXPECT_EQ(manifest->_name, "Sample");
        EXPECT_EQ(manifest->_startScene, "Level1"_intern);
        EXPECT_EQ(manifest->_description, "A sample");
        // What the stamp does: the save of a file of the project records this program's versions, and nothing else of the text moves
        EXPECT_EQ(manifest->_engineVersion, String(kEngineVersion));
        ASSERT_TRUE(manifest->_contentVersion.has_value());
        EXPECT_EQ(*manifest->_contentVersion, kContentVersion);
        const String text = ReadFile(ManifestFile());
        EXPECT_NE(text.find("<!-- the manifest of the sample -->"), String::npos);
        EXPECT_NE(text.find("custom=\"kept\""), String::npos);

        // The document takes the stamped file as the file and not as a change of another writer: nothing is unsaved, the versions read as the stamp
        EXPECT_EQ(Read(*document, "engineVersion"), Format("\"{}\"", kEngineVersion));
        EXPECT_EQ(Read(*document, "contentVersion"), Format("{}", kContentVersion));
        EXPECT_EQ(Read(*document, "startScene"), "\"Level1\"");
        EXPECT_FALSE(document->GetInfo().dirty);
        Vector<EditorDocumentState> unsaved;
        _source->AppendUnsaved(unsaved);
        EXPECT_TRUE(unsaved.empty());
        ASSERT_TRUE(document->Save().has_value());
        EXPECT_EQ(ReadFile(ManifestFile()), text);
    }

    TEST_F(ProjectManifestDocumentTest, AnEmptyNameOrStartSceneIsRefusedAtTheSaveAndByContentValidate) {
        ASSERT_NO_FATAL_FAILURE(Start());
        ContentDocument* const document = Open();
        ASSERT_NE(document, nullptr);

        EXPECT_EQ(Write(*document, "name", ""), "");
        ContentFindings findings;
        ContentCheckSources sources;
        ASSERT_TRUE(document->Validate(sources, findings).has_value());
        ASSERT_GE(findings.GetKept().size(), 1u);
        EXPECT_NE(findings.GetKept()[0].message.find("name: the manifest needs it"), String::npos);
        const std::expected<Vector<String>, ControlError> saved = document->Save();
        ASSERT_FALSE(saved.has_value());
        EXPECT_EQ(saved.error().code, "save_failed");
        EXPECT_EQ(ReadFile(ManifestFile()), kManifest);
    }

    TEST_F(ProjectManifestDocumentTest, WithNoProjectOrUnderAContentOverlayTheManifestIsNotEditable) {
        {
            ASSERT_NO_FATAL_FAILURE(Start(kManifest, /*withProject=*/false));
            const auto opened = _source->Open("project.xml");
            ASSERT_FALSE(opened.has_value());
            EXPECT_EQ(opened.error().code, "not_editable");
        }
        FileSystem overlaid;
        overlaid.AddContentRoot(_lower);
        ASSERT_TRUE(overlaid.SetProjectFolder(_project));
        ASSERT_TRUE(overlaid.SetContentOverlay(_base / "overlay"));
        overlaid.Initialize();
        XmlShapeRegistry registry;
        XmlShapeDocumentSource source(overlaid, registry);
        const auto opened = source.Open("project.xml");
        ASSERT_FALSE(opened.has_value());
        EXPECT_EQ(opened.error().code, "not_editable");
        EXPECT_NE(opened.error().message.find("overlay"), String::npos);
        EXPECT_EQ(ReadFile(ManifestFile()), kManifest);
    }

    TEST_F(ProjectManifestDocumentTest, AManifestThatDoesNotParseOrHasAnotherRootIsNotEditable) {
        ASSERT_NO_FATAL_FAILURE(Start("<project name=\"x\""));
        EXPECT_EQ(_source->Open("project.xml").error().code, "not_editable");

        WriteFile(ManifestFile(), "<game name=\"x\" startScene=\"y\"/>\n");
        EXPECT_EQ(_source->Open("project.xml").error().code, "not_editable");

        WriteFile(ManifestFile(), "<project name=\"x\" startScene=\"y\" contentVersion=\"soon\"/>\n");
        EXPECT_EQ(_source->Open("project.xml").error().code, "not_editable");
    }

}  // namespace BECore::Tests
