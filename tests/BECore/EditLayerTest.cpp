#include <BECore/Application/CommandLine.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/EditLayer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kShippedScene = "<SceneConfig value=\"shipped\"/>\n";
        constexpr StringView kEditedScene = "<SceneConfig value=\"edited in an earlier page load\"/>\n";

        /// The shipped content root and the folder that holds the edits of an earlier page load, as the page's layer does
        class EditLayerTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _base = TestTempDirectory("BagiEditLayerTest");
                MakeEmptyDirectory(_base);
                _root = _base / "root";
                _layer = _base / "layer";
                _sceneSource = _root / "config" / "SceneConfig.xml";
                WriteFile(_sceneSource, kShippedScene);
                MakeDirectory(_root / "assets");
                WriteFile(_layer / "config" / "SceneConfig.xml", kEditedScene);
            }

            void TearDown() override {
                RemoveDirectory(_base);
            }

            Path _base;
            Path _root;
            Path _layer;
            Path _sceneSource;
        };

    }  // namespace

    TEST_F(EditLayerTest, TheArgumentGivesTheFolderBackThroughTheCommandLine) {
        // A mount point of a page holds "-" and "_" and never a space, but the rule is the flag's, so a hard folder is the better case
        for (const StringView folder : {"/bagi/edits/Game-_2fdemo_2f", "/tmp/a folder/with=equals", "relative/folder"}) {
            const String argument = MakeContentOverlayArgument(Path(folder));
            CommandLine line;
            line.Set(Vector<String>{String("--editor"), argument});

            const Optional<StringView> found = line.FindValue(kContentOverlayFlag);
            ASSERT_TRUE(found.has_value()) << argument.c_str();
            EXPECT_EQ(*found, folder);
        }
    }

    TEST_F(EditLayerTest, OffTheWebThereIsNoPageLayer) {
        EXPECT_EQ(GetEditLayerState(), EditLayerState::NotApplicable);
        EXPECT_TRUE(WebEditLayerDirectory().Empty());
        EXPECT_EQ(ReadEditLayerDiscardState(), EditLayerDiscardState::Idle);
        EXPECT_TRUE(ReadEditLayerDiscardError().empty());
    }

    TEST_F(EditLayerTest, TheFolderOfTheEditorsFilesIsThePagesAndThereIsNoneOffTheWeb) {
        EXPECT_TRUE(WebEditorFilesDirectory().Empty());

        SetWebEditorFilesDirectoryHandler([this] { return _layer / "editor"; });
        const Path named = WebEditorFilesDirectory();
        SetWebEditorFilesDirectoryHandler({});

        EXPECT_EQ(named, _layer / "editor");
        EXPECT_TRUE(WebEditorFilesDirectory().Empty());
    }

    TEST_F(EditLayerTest, TheDiscardRequestGoesToTheHandlerAndTheDefaultIsRestoredByAnEmptyOne) {
        int asked = 0;
        SetEditLayerDiscardHandler([&asked] { ++asked; });

        RequestEditLayerDiscard();
        RequestEditLayerDiscard();
        EXPECT_EQ(asked, 2);

        SetEditLayerDiscardHandler({});
        RequestEditLayerDiscard();  // the default on a desktop asks nobody
        EXPECT_EQ(asked, 2);
    }

    TEST_F(EditLayerTest, TheExportRequestGoesToTheHandlerWithTheContentVersionAndItsResultComesBack) {
        Vector<uint32_t> versions;
        SetEditLayerExportHandler([&versions](uint32_t contentVersion) {
            versions.push_back(contentVersion);
            return EditLayerExportResult{true, "Exported 1 file"};
        });

        const EditLayerExportResult done = ExportEditLayer();
        SetEditLayerExportHandler([](uint32_t) { return EditLayerExportResult{false, "nothing was changed or saved"}; });
        const EditLayerExportResult refused = ExportEditLayer();
        SetEditLayerExportHandler({});

        ASSERT_EQ(versions.size(), 1u);
        EXPECT_EQ(versions.front(), kContentVersion);
        EXPECT_TRUE(done.ok);
        EXPECT_EQ(done.message, "Exported 1 file");
        EXPECT_FALSE(refused.ok);
        EXPECT_EQ(refused.message, "nothing was changed or saved");
    }

    TEST_F(EditLayerTest, WithoutAHandlerAnExportOffTheWebFailsAndSaysWhy) {
        SetEditLayerExportHandler([](uint32_t) { return EditLayerExportResult{true, "from a handler"}; });
        SetEditLayerExportHandler({});

        const EditLayerExportResult result = ExportEditLayer();

        EXPECT_FALSE(result.ok);
        EXPECT_FALSE(result.message.empty());
    }

    TEST_F(EditLayerTest, WithoutAPageTheBaseIsNoneWithNoText) {
        ReportEditLayerContentVersion();  // a desktop has no page to tell
        const EditLayerBase base = ReadEditLayerBase();

        EXPECT_EQ(base.state, EditLayerBaseState::None);
        EXPECT_TRUE(base.text.empty());
    }

    TEST_F(EditLayerTest, TheBaseHandlerAnswersAndAnEmptyOneRestoresTheDefault) {
        SetEditLayerBaseHandler([] { return EditLayerBase{EditLayerBaseState::Changed, "built from other commits"}; });

        const EditLayerBase answered = ReadEditLayerBase();
        SetEditLayerBaseHandler({});
        const EditLayerBase restored = ReadEditLayerBase();

        EXPECT_EQ(answered.state, EditLayerBaseState::Changed);
        EXPECT_EQ(answered.text, "built from other commits");
        EXPECT_EQ(restored.state, EditLayerBaseState::None);
    }

    TEST_F(EditLayerTest, ASaveWritesOnlyIntoTheLayerAndTheShippedFileStaysByteForByte) {
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_root);
        ASSERT_TRUE(fileSystem.SetContentOverlay(_layer));
        fileSystem.Initialize();
        ConfigManager manager(fileSystem);
        manager.Initialize();
        manager.GetConfig(ConfigNames::scene).GetPugiNode().attribute("value") = "edited now";

        ASSERT_TRUE(manager.SaveConfig(ConfigNames::scene));

        EXPECT_EQ(ReadFile(_sceneSource), String(kShippedScene));
        EXPECT_NE(ReadFile(_layer / "config" / "SceneConfig.xml").find("edited now"), String::npos);
    }

    /// The same folder as a phone's layer, which a build of a given content stamp opens
    class FolderEditLayerTest : public EditLayerTest {
    protected:
        void TearDown() override {
            SetFolderEditLayer({}, {});
            EditLayerTest::TearDown();
        }

        /// A start of the app that carries the content of @p stamp
        void Start(StringView stamp) {
            SetFolderEditLayer(_layer, stamp);
        }

        void RemoveEdits() {
            RemoveDirectory(_layer / "config");
        }
    };

    TEST_F(FolderEditLayerTest, AFolderLayerIsKeptAndEditsWithNoRecordOfTheirBuildAreOfAnUnknownOne) {
        Start("first-build");

        EXPECT_EQ(GetEditLayerState(), EditLayerState::Persistent);
        EXPECT_EQ(ReadEditLayerBase().state, EditLayerBaseState::Unknown);
        WriteFile(_layer / "base.txt", "half a rec");
        EXPECT_EQ(ReadEditLayerBase().state, EditLayerBaseState::Unknown);
    }

    TEST_F(FolderEditLayerTest, TheBuildOfTheFirstEditsIsKeptOverLaterStartsAndUpdates) {
        RemoveEdits();
        Start("first-build");
        EXPECT_EQ(ReadEditLayerBase().state, EditLayerBaseState::None);
        WriteFile(_layer / "config" / "SceneConfig.xml", kEditedScene);
        Start("first-build");
        EXPECT_EQ(ReadEditLayerBase().state, EditLayerBaseState::Same);

        // The warning stays at every start of the newer build, until the edits are gone
        for (int start = 0; start < 2; ++start) {
            Start("later-build");
            const EditLayerBase base = ReadEditLayerBase();
            EXPECT_EQ(base.state, EditLayerBaseState::Changed);
            EXPECT_NE(base.text.find("first-build"), String::npos) << base.text.c_str();
            EXPECT_NE(base.text.find("later-build"), String::npos) << base.text.c_str();
        }

        RemoveEdits();
        EXPECT_EQ(ReadEditLayerBase().state, EditLayerBaseState::None);
        WriteFile(_layer / "config" / "SceneConfig.xml", kEditedScene);
        EXPECT_EQ(ReadEditLayerBase().state, EditLayerBaseState::Same);
    }

    TEST_F(FolderEditLayerTest, DiscardRemovesTheContentOfTheLayerAndNothingElse) {
        WriteFile(_layer / "assets" / "textures" / "hero.png", "pixels");
        WriteFile(_layer / "notes.txt", "kept");
        Start("first-build");

        RequestEditLayerDiscard();

        EXPECT_EQ(ReadEditLayerDiscardState(), EditLayerDiscardState::Idle);
        EXPECT_FALSE(PathExists(_layer / "config"));
        EXPECT_FALSE(PathExists(_layer / "assets"));
        EXPECT_EQ(ReadFile(_layer / "notes.txt"), "kept");
        EXPECT_EQ(ReadFile(_sceneSource), String(kShippedScene));
    }

    TEST_F(FolderEditLayerTest, ADiscardThatCannotRecordTheNewBuildFailsWithItsReason) {
        MakeDirectory(_layer / "base.txt");
        Start("first-build");

        RequestEditLayerDiscard();

        EXPECT_EQ(ReadEditLayerDiscardState(), EditLayerDiscardState::Failed);
        EXPECT_FALSE(ReadEditLayerDiscardError().empty());
    }

}  // namespace BECore::Tests
