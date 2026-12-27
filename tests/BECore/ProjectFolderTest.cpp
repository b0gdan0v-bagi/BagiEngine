#include <BECore/Application/CommandLine.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/FileSystem/SentProject.h>
#include <BECore/Utils/EngineVersion.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        const PoolString kPanelConfig = "ProjectConfig"_intern;

        constexpr StringView kManifestText = "<project name=\"Sample\" startScene=\"Menu\"/>\n";
        constexpr StringView kLowerText = "<ProjectConfig value=\"lower\"/>\n";

        String SceneText(uint32_t contentVersion) {
            return Format("<SceneManager contentVersion=\"{}\"/>\n", contentVersion);
        }

        /// Folders of one test: a content root below, a project with a manifest, and a folder for the content overlay
        class ProjectFolderTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _base = TestTempDirectory("BagiProjectFolderTest");
                MakeEmptyDirectory(_base);
                _lower = _base / "engine";
                _project = _base / "project";
                _lowerFile = _lower / "config" / "ProjectConfig.xml";
                WriteFile(_lowerFile, kLowerText);
                MakeDirectory(_lower / "assets");
                WriteFile(_project / "project.xml", kManifestText);
            }

            void TearDown() override {
                RemoveDirectory(_base);
            }

            /// A file system with the lower root and the project, initialized
            void Open(FileSystem& fileSystem) const {
                fileSystem.AddContentRoot(_lower);
                ASSERT_TRUE(fileSystem.SetProjectFolder(_project));
                fileSystem.Initialize();
            }

            Path InProject(StringView relative) const {
                return (_project / relative).LexicallyNormal();
            }

            /// The error of opening the project of the test, empty when it opens
            String OpenError(ProjectMigrator migrate = &ExpectNoMigration, StringView secondArgument = {}) const {
                FileSystem fileSystem;
                const auto opened = Ask(fileSystem, FlagFor(_project), {}, migrate, secondArgument);
                if (opened) {
                    return {};
                }
                EXPECT_TRUE(fileSystem.GetProjectFolder().Empty());
                return opened.error();
            }

            void WriteManifest(StringView attributes) const {
                WriteFile(_project / "project.xml", Format("<project name=\"Sample\" startScene=\"Menu\" {}/>\n", attributes));
            }

            /// The migrator of a case that must not migrate
            static std::expected<void, String> ExpectNoMigration(const Path& folder, const Path&) {
                ADD_FAILURE() << "asked to migrate " << folder.CStr();
                return std::unexpected(String("not expected"));
            }

            static std::expected<void, String> Ask(FileSystem& fileSystem, StringView argument, const Path& fallback = {}, ProjectMigrator migrate = &ExpectNoMigration,
                                                   StringView secondArgument = {}) {
                CommandLine commandLine;
                Vector<String> arguments;
                if (!argument.empty()) {
                    arguments.emplace_back(argument);
                }
                if (!secondArgument.empty()) {
                    arguments.emplace_back(secondArgument);
                }
                commandLine.Set(arguments);
                return OpenProjectFromCommandLine(fileSystem, commandLine, fallback, migrate);
            }

            static String FlagFor(const Path& folder) {
                return Format("--project={}", folder.View());
            }

            Path _base;
            Path _lower;
            Path _project;
            Path _lowerFile;
        };

    }  // namespace

    TEST_F(ProjectFolderTest, TheProjectIsTheTopLayerAndItsMissingFoldersAreMade) {
        FileSystem fileSystem;
        ASSERT_NO_FATAL_FAILURE(Open(fileSystem));

        EXPECT_TRUE(IsFolder(_project / "config"));
        EXPECT_TRUE(IsFolder(_project / "assets"));
        EXPECT_EQ(fileSystem.GetRootPath(), _project.LexicallyNormal());
        EXPECT_EQ(fileSystem.ResolvePath("config/ProjectConfig.xml"), _lowerFile.LexicallyNormal());

        WriteFile(InProject("config/ProjectConfig.xml"), "<ProjectConfig value=\"own\"/>\n");
        EXPECT_EQ(fileSystem.ResolvePath("config/ProjectConfig.xml"), InProject("config/ProjectConfig.xml"));
    }

    TEST_F(ProjectFolderTest, AWriteOfALowerLayerFileMapsIntoTheProjectAndOtherPathsStay) {
        FileSystem fileSystem;
        ASSERT_NO_FATAL_FAILURE(Open(fileSystem));
        const Path own = InProject("config/Own.xml");
        const Path outside = _base / "elsewhere.xml";

        EXPECT_EQ(fileSystem.WriteTarget(_lowerFile), InProject("config/ProjectConfig.xml"));
        EXPECT_EQ(fileSystem.WriteTarget(_lower / "assets" / "ui" / "icon.png"), InProject("assets/ui/icon.png"));
        EXPECT_EQ(fileSystem.WriteTarget(own), own);
        EXPECT_EQ(fileSystem.WriteTarget(outside), outside);
    }

    TEST_F(ProjectFolderTest, ASaveOfALowerConfigWritesTheProjectAndLeavesTheSource) {
        FileSystem fileSystem;
        ASSERT_NO_FATAL_FAILURE(Open(fileSystem));
        ConfigManager manager(fileSystem);
        manager.Initialize();
        manager.GetConfig(kPanelConfig).GetPugiNode().attribute("value") = "saved";

        ASSERT_TRUE(manager.SaveConfig(kPanelConfig));

        EXPECT_EQ(ReadFile(_lowerFile), String(kLowerText));
        EXPECT_EQ(manager.GetConfigFilePath(kPanelConfig), InProject("config/ProjectConfig.xml"));
        EXPECT_EQ(Require(ReadProjectManifest(_project))._contentVersion, kContentVersion);
        EXPECT_EQ(Require(ReadProjectManifest(_project))._engineVersion, String(kEngineVersion));
        ASSERT_TRUE(manager.ReloadConfig(kPanelConfig));
        EXPECT_STREQ(manager.GetConfig(kPanelConfig).GetPugiNode().attribute("value").as_string(), "saved");
    }

    TEST_F(ProjectFolderTest, WithAContentOverlayTheOverlayTakesTheWrites) {
        const Path overlay = _base / "overlay";
        FileSystem fileSystem;
        ASSERT_TRUE(fileSystem.SetContentOverlay(overlay));
        ASSERT_NO_FATAL_FAILURE(Open(fileSystem));
        const Path expected = (overlay / "config" / "ProjectConfig.xml").LexicallyNormal();

        EXPECT_EQ(fileSystem.WriteTarget(_lowerFile), expected);
        EXPECT_EQ(fileSystem.WriteTarget(InProject("config/ProjectConfig.xml")), expected);

        NoteProjectFileWritten(fileSystem, expected);
        EXPECT_EQ(ReadFile(_project / "project.xml"), String(kManifestText));
    }

    TEST_F(ProjectFolderTest, AContentRootAndAFolderThatHoldsOneAreRefused) {
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_lower);

        EXPECT_FALSE(fileSystem.SetProjectFolder(_lower));
        EXPECT_FALSE(fileSystem.SetProjectFolder(_base));
        EXPECT_FALSE(fileSystem.SetProjectFolder(_base / "missing"));

        EXPECT_TRUE(fileSystem.GetProjectFolder().Empty());
        EXPECT_EQ(fileSystem.GetRootPath(), _lower.LexicallyNormal());
        EXPECT_FALSE(PathExists(_base / "config"));
        EXPECT_FALSE(PathExists(_base / "missing"));
    }

    TEST_F(ProjectFolderTest, TheManifestNamesTheProjectAndItsStartSceneAndMayHoldUnknownKeys) {
        WriteFile(_project / "project.xml", "<project name=\"Sample\" startScene=\"Menu\" later=\"1\"/>\n");

        const auto manifest = ReadProjectManifest(_project);

        const ProjectManifest& read = Require(manifest);
        EXPECT_EQ(read._name, "Sample");
        EXPECT_EQ(read._startScene, "Menu"_intern);
    }

    TEST_F(ProjectFolderTest, AManifestThatIsMissingBrokenOrIncompleteIsRefused) {
        const Path manifest = _project / "project.xml";
        const auto refused = [this] { return !ReadProjectManifest(_project).has_value(); };

        RemoveFileIfPresent(manifest);
        EXPECT_TRUE(refused());
        for (const StringView text : {
                 "<project name=\"Sample\" startScene=\"Menu\"",
                 "<game name=\"Sample\" startScene=\"Menu\"/>",
                 "<project startScene=\"Menu\"/>",
                 "<project name=\"\" startScene=\"Menu\"/>",
                 "<project name=\"Sample\"/>",
                 "<project name=\"Sample\" startScene=\"\"/>",
             }) {
            WriteFile(manifest, text);
            EXPECT_TRUE(refused()) << String(text).c_str();
        }
    }

    TEST_F(ProjectFolderTest, TheHighestContentRootWithAManifestNamesAPackagedProject) {
        const Path top = _base / "top";
        WriteFile(_lower / "project.xml", kManifestText);
        MakeDirectory(top / "config");

        EXPECT_EQ(FindManifestRoot({_lower, _project, top}), _project);
        EXPECT_EQ(FindManifestRoot({_project, _lower}), _lower);
    }

    TEST_F(ProjectFolderTest, ContentRootsWithoutAManifestFileNameNoProject) {
        const Path folderNamed = _base / "folder-named";
        MakeDirectory(folderNamed / "project.xml");

        EXPECT_TRUE(FindManifestRoot({_lower, folderNamed}).Empty());
        EXPECT_TRUE(FindManifestRoot({}).Empty());
    }

    TEST_F(ProjectFolderTest, TheFlagOpensItsFolder) {
        FileSystem fileSystem;

        ASSERT_TRUE(Ask(fileSystem, FlagFor(_project)));

        EXPECT_EQ(fileSystem.GetProjectFolder(), _project.LexicallyNormal());
    }

    TEST_F(ProjectFolderTest, AFlagThatNamesNoProjectIsAnError) {
        MakeDirectory(_base / "plain");
        FileSystem fileSystem;

        EXPECT_FALSE(Ask(fileSystem, "--project"));
        EXPECT_FALSE(Ask(fileSystem, "--project="));
        EXPECT_FALSE(Ask(fileSystem, FlagFor(_base / "missing")));
        EXPECT_FALSE(Ask(fileSystem, FlagFor(_base / "plain")));

        EXPECT_TRUE(fileSystem.GetProjectFolder().Empty());
        EXPECT_FALSE(PathExists(_base / "plain" / "config"));
    }

    TEST_F(ProjectFolderTest, WithoutAFlagOnlyAFallbackWithAManifestIsAProject) {
        MakeDirectory(_base / "plain");
        FileSystem fileSystem;

        ASSERT_TRUE(Ask(fileSystem, "", {}));
        ASSERT_TRUE(Ask(fileSystem, "", _base / "plain"));
        EXPECT_TRUE(fileSystem.GetProjectFolder().Empty());

        ASSERT_TRUE(Ask(fileSystem, "", _project));
        EXPECT_EQ(fileSystem.GetProjectFolder(), _project.LexicallyNormal());
    }

    TEST_F(ProjectFolderTest, TheFlagWinsOverTheFallback) {
        const Path other = _base / "other";
        WriteFile(other / "project.xml", kManifestText);
        FileSystem fileSystem;

        ASSERT_TRUE(Ask(fileSystem, FlagFor(_project), other));

        EXPECT_EQ(fileSystem.GetProjectFolder(), _project.LexicallyNormal());
        EXPECT_FALSE(PathExists(other / "config"));
    }

    TEST_F(ProjectFolderTest, ContentNewerThanTheProgramReadsIsRefusedWhoeverRecordsIt) {
        const String newer = "{}"_format(kContentVersion + 1);

        WriteManifest(Format("contentVersion=\"{}\"", newer));
        EXPECT_NE(OpenError().find("update the editor"), String::npos);
        EXPECT_NE(OpenError().find(newer), String::npos);

        for (const StringView file : {"config/SceneConfig.xml", "config/nodes/deep/Card.xml"}) {
            for (const StringView recorded : {"", "contentVersion=\"1\""}) {
                WriteManifest(recorded);
                const StringView root = file == "config/SceneConfig.xml" ? "SceneManager" : "node";
                WriteFile(_project / file, Format("<{} contentVersion=\"{}\"/>\n", root, newer));

                EXPECT_NE(OpenError().find("update the editor"), String::npos) << String(file).c_str();

                RemoveFileIfPresent(_project / file);
            }
        }
    }

    TEST_F(ProjectFolderTest, AnOldRecordInTheManifestOverCurrentFilesAsksForNoMigration) {
        WriteManifest("contentVersion=\"1\"");
        WriteFile(_project / "config" / "SceneConfig.xml", SceneText(kContentVersion));

        EXPECT_EQ(OpenError(), String());
    }

    TEST_F(ProjectFolderTest, AnOlderContentFileIsMigratedWithABackupFolderOfTheOldestVersion) {
        const Path scene = _project / "config" / "SceneConfig.xml";
        const Path node = _project / "config" / "nodes" / "Card.xml";
        WriteFile(scene, SceneText(kContentVersion - 1));
        WriteFile(node, Format("<node contentVersion=\"{}\"/>\n", kContentVersion - 2));
        int calls = 0;
        const auto migrate = [&](const Path& folder, const Path& backup) -> std::expected<void, String> {
            ++calls;
            EXPECT_EQ(folder, _project.LexicallyNormal());
            EXPECT_EQ(backup, InProject(Format(".bagi-backup/content-{}", kContentVersion - 2)));
            WriteFile(scene, SceneText(kContentVersion));
            WriteFile(node, Format("<node contentVersion=\"{}\"/>\n", kContentVersion));
            return {};
        };

        EXPECT_EQ(OpenError(migrate), String());
        EXPECT_EQ(calls, 1);
    }

    TEST_F(ProjectFolderTest, AMigrationOnOpenIsNoEditOfAFolderFromTheBuilds) {
        const Path scene = _project / "config" / "SceneConfig.xml";
        const auto migrate = [&scene](const Path&, const Path&) -> std::expected<void, String> {
            WriteFile(scene, SceneText(kContentVersion));
            return {};
        };
        // Opens the folder again as an older one, its record made of the files before @p edit
        const auto openRecorded = [&](StringView edit) {
            WriteFile(scene, SceneText(kContentVersion - 1));
            const auto before = HashProjectFiles(_project);
            EXPECT_TRUE(before.has_value());
            const ProjectBuildRecord record{"Sample", 4, "a", "mac", "t", before ? before->fingerprint : String(), {}};
            EXPECT_TRUE(WriteProjectBuildRecord(_project, record).has_value());
            if (!edit.empty()) {
                WriteFile(_project / "assets" / "mine.txt", edit);
            }
            EXPECT_EQ(OpenError(migrate), String());
            return MakePair(record.files, ReadProjectBuildRecord(_project));
        };

        const auto [sent, kept] = openRecorded({});
        const auto migrated = HashProjectFiles(_project);
        ASSERT_TRUE(migrated.has_value());
        EXPECT_NE(migrated->fingerprint, sent);
        EXPECT_EQ(Require(kept).files, migrated->fingerprint);
        EXPECT_EQ(Require(kept).stamp, migrated->stamp);
        EXPECT_EQ(Require(kept).build, 4);

        const auto [beforeEdit, afterEdit] = openRecorded("mine");
        EXPECT_EQ(Require(afterEdit).files, beforeEdit);
    }

    TEST_F(ProjectFolderTest, AMigrationOfAFolderWithNoRecordMakesNone) {
        WriteFile(_project / "config" / "SceneConfig.xml", SceneText(kContentVersion - 1));

        EXPECT_EQ(OpenError(&MigrateProjectContent), String());

        EXPECT_FALSE(PathExists(InProject(Format(".bagi-backup/{}", kProjectBuildRecordFile))));
    }

    TEST_F(ProjectFolderTest, AFailedMigrationAndOneThatLeavesAnOldFileDoNotOpen) {
        WriteFile(_project / "config" / "SceneConfig.xml", SceneText(kContentVersion - 1));
        const auto failing = [](const Path&, const Path&) -> std::expected<void, String> { return std::unexpected(String("the migrator says no")); };
        const auto idle = [](const Path&, const Path&) -> std::expected<void, String> { return {}; };

        EXPECT_NE(OpenError(failing).find("the migrator says no"), String::npos);
        EXPECT_NE(OpenError(idle).find("left after the migration"), String::npos);
    }

    TEST_F(ProjectFolderTest, TheProgramItselfMigratesAnOlderProjectAndKeepsTheOriginals) {
        const Path scene = _project / "config" / "SceneConfig.xml";
        WriteFile(scene, SceneText(kContentVersion - 1));

        EXPECT_EQ(OpenError(&MigrateProjectContent), String());

        // The test program registers a step of its own, as a game may, so the engine's stamp is not the only one
        EXPECT_NE(ReadFile(scene).find(Format("contentVersion=\"{}\"", kContentVersion)), String::npos);
        EXPECT_EQ(ReadFile(InProject(Format(".bagi-backup/content-{}/config/SceneConfig.xml", kContentVersion - 1))), SceneText(kContentVersion - 1));
    }

    TEST_F(ProjectFolderTest, AFileThatCannotBeMigratedLeavesTheWholeProjectAsItWas) {
        const Path scene = _project / "config" / "SceneConfig.xml";
        WriteFile(scene, SceneText(kContentVersion - 1));
        WriteFile(_project / "config" / "nodes" / "Broken.xml", "<node><open></node>\n");

        const String error = OpenError(&MigrateProjectContent);

        EXPECT_NE(error.find("config/nodes/Broken.xml"), String::npos) << error.c_str();
        EXPECT_EQ(ReadFile(scene), SceneText(kContentVersion - 1));
        EXPECT_FALSE(PathExists(InProject(".bagi-backup")));
    }

    TEST_F(ProjectFolderTest, WithAContentOverlayNothingIsMigrated) {
        WriteFile(_project / "config" / "SceneConfig.xml", SceneText(kContentVersion - 1));

        const String error = OpenError(&ExpectNoMigration, Format("--content-overlay={}", (_base / "overlay").View()));

        EXPECT_NE(error.find("migrate.py"), String::npos) << error.c_str();
    }

    TEST_F(ProjectFolderTest, AFolderThatCannotBeAProjectIsNotMigrated) {
        const Path inside = _project / "engine";
        MakeDirectory(inside / "config");
        WriteFile(_project / "config" / "SceneConfig.xml", SceneText(kContentVersion - 1));
        FileSystem fileSystem;
        fileSystem.AddContentRoot(inside);

        EXPECT_FALSE(Ask(fileSystem, FlagFor(_project)));
    }

    TEST_F(ProjectFolderTest, TheCheckOfAnOpenTakesAnOlderProjectAndWritesNothing) {
        const Path scene = _project / "config" / "SceneConfig.xml";
        WriteFile(scene, SceneText(kContentVersion - 1));
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_lower);

        const auto opens = CheckProjectOpens(fileSystem, _project);

        EXPECT_TRUE(opens.has_value()) << opens.error().c_str();
        EXPECT_EQ(ReadFile(scene), SceneText(kContentVersion - 1));
        EXPECT_EQ(ReadFile(_project / "project.xml"), kManifestText);
        EXPECT_FALSE(PathExists(InProject(".bagi-backup")));
        EXPECT_FALSE(PathExists(InProject("assets")));
    }

    TEST_F(ProjectFolderTest, TheCheckOfAnOpenRefusesWhatTheOpenWouldAndWritesNothing) {
        const Path scene = _project / "config" / "SceneConfig.xml";
        WriteFile(scene, SceneText(kContentVersion - 1));
        WriteFile(_project / "config" / "nodes" / "Broken.xml", "<node><open></node>\n");
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_lower);
        const auto refusal = [&fileSystem](const Path& folder) {
            const auto opens = CheckProjectOpens(fileSystem, folder);
            return opens ? String() : opens.error();
        };

        EXPECT_NE(refusal(_project).find("config/nodes/Broken.xml"), String::npos) << refusal(_project).c_str();
        EXPECT_EQ(ReadFile(scene), SceneText(kContentVersion - 1));
        EXPECT_FALSE(PathExists(InProject(".bagi-backup")));

        WriteFile(scene, SceneText(kContentVersion + 1));
        EXPECT_NE(refusal(_project).find("newer"), String::npos) << refusal(_project).c_str();

        EXPECT_NE(refusal(_lower).find("project.xml"), String::npos) << refusal(_lower).c_str();
        WriteFile(_base / "project.xml", kManifestText);
        EXPECT_NE(refusal(_base).find("content root"), String::npos) << "a folder that holds the engine's content";
    }

    TEST_F(ProjectFolderTest, TheCheckOfAnOpenDoesNotCountTheProjectThatIsOpenAsARoot) {
        const Path games = _base / "games";
        const Path open = games / "open";
        WriteFile(games / "project.xml", kManifestText);
        WriteFile(open / "project.xml", kManifestText);
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_lower);
        ASSERT_TRUE(fileSystem.SetProjectFolder(open).has_value());

        const auto above = CheckProjectOpens(fileSystem, games);
        const auto itself = CheckProjectOpens(fileSystem, open);

        EXPECT_TRUE(above.has_value()) << above.error().c_str();
        ASSERT_FALSE(itself.has_value());
        EXPECT_NE(itself.error().find("is open"), String::npos) << itself.error().c_str();
    }

    TEST_F(ProjectFolderTest, ANewerEngineVersionAndFilesTheLoaderJudgesDoNotRefuse) {
        WriteManifest("engineVersion=\"999.0.0\" description=\"A game\"");
        WriteFile(_project / "config" / "UIConfig.xml", "<UIConfig contentVersion=\"999\"/>\n");
        WriteFile(_project / "config" / "Broken.xml", "<SceneManager contentVersion=\"999\"");
        WriteFile(_project / "config" / "Odd.xml", "<node contentVersion=\"new\"/>\n");

        EXPECT_EQ(OpenError(), String());
        EXPECT_EQ(Require(ReadProjectManifest(_project))._description, "A game");
    }

    TEST_F(ProjectFolderTest, TheStampRecordsThisProgramAndKeepsTheRestOfTheText) {
        const Path manifest = _project / "project.xml";
        WriteFile(manifest, "<!-- mine -->\n<project name='Sample'\n         startScene=\"Menu\" contentVersion=\"1\"/>\n");

        ASSERT_TRUE(StampProjectManifest(_project));

        const String expected = Format("<!-- mine -->\n<project name='Sample'\n         startScene=\"Menu\" contentVersion=\"{}\"", kContentVersion);
        EXPECT_EQ(ReadFile(manifest).find(expected), 0u) << ReadFile(manifest).c_str();
        const auto read = ReadProjectManifest(_project);
        EXPECT_EQ(Require(read)._engineVersion, String(kEngineVersion));
        EXPECT_EQ(Require(read)._contentVersion, kContentVersion);

        const auto writtenAt = GetFileInfo(manifest.View());
        const String stamped = ReadFile(manifest);
        ASSERT_TRUE(StampProjectManifest(_project));
        EXPECT_EQ(ReadFile(manifest), stamped);
        EXPECT_EQ(GetFileInfo(manifest.View())->modifyTimeNs, writtenAt->modifyTimeNs);
    }

}  // namespace BECore::Tests
