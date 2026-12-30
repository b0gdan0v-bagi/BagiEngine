#include <BECore/Config/XmlDocument.h>
#include <BECore/Format/Format.h>
#include <BECore/Migrate/MigrationCommand.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/MigrationRun.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using Migrate::MigrationContext;
    using Migrate::MigrationRegistry;
    using Migrate::MigrationRequest;
    using Migrate::MigrationRunOptions;
    using Migrate::MigrationRunReport;
    using Migrate::MigrationStep;
    using Migrate::XmlTextDocument;

    namespace {

        constexpr StringView kScene = "<SceneManager/>\n";
        constexpr StringView kMigratedScene = "<SceneManager contentVersion=\"2\"/>\n";
        constexpr StringView kRefusedScene = "<SceneManager><bad/></SceneManager>\n";
        constexpr StringView kManifest = "<project name=\"Game\" startScene=\"Main\"/>\n";
        constexpr StringView kMigratedManifest = "<project name=\"Game\" startScene=\"Main\" contentVersion=\"2\"/>\n";

        void RefuseBad(XmlTextDocument& document, MigrationContext& context) {
            for (const auto* element : document.Root().FindAll([](const Migrate::XmlTextElement& child) { return child.Name() == "bad"; })) {
                context.Fail(element, "cannot");
            }
        }

        void RenameOld(XmlTextDocument& document, StringView /*fileName*/, MigrationContext& context) {
            RefuseBad(document, context);
            for (auto* element : document.Root().FindAll([](const Migrate::XmlTextElement& child) { return child.Name() == "old"; })) {
                element->Rename("new");
                context.Report(element, "renamed");
            }
        }

        constexpr StringView kOldConfig = "<root><kept/></root>\n";

        void RenameDocumentFile(XmlTextDocument& document, StringView fileName, MigrationContext& context) {
            RenameOld(document, fileName, context);
            if (fileName == "GamesConfig.xml") {
                context.Rename("AppsConfig.xml");
            }
        }

        MigrationRegistry Registry() {
            const Array<MigrationStep, 1> steps{MigrationStep{1, "refuse-bad", &RefuseBad, Migrate::kEngineTrack, "", &RenameDocumentFile}};
            auto registry = MigrationRegistry::Create(steps);
            EXPECT_TRUE(registry.has_value());
            return std::move(*registry);
        }

        /// @p text and whitespace after its root, @p size bytes together
        String Padded(StringView text, size_t size) {
            String padded(text);
            padded.append(size - padded.size(), ' ');
            return padded;
        }

        String Oversized(StringView text) {
            return Padded(text, ReaderLimits::kMaxXmlDocumentBytes + 1);
        }

        String TooLong(StringView rel) {
            return Format("{}:1:1: the file is longer than {} bytes\n", rel, ReaderLimits::kMaxXmlDocumentBytes);
        }

        /// A game folder of the test, with one scene and its manifest
        class MigrationRunTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _base = TestTempDirectory("BagiMigrationRunTest");
                MakeEmptyDirectory(_base);
                _root = _base / "game";
                Write("config/SceneConfig.xml", kScene);
                Write("project.xml", kManifest);
            }

            void TearDown() override {
                RemoveDirectory(_base);
            }

            void Write(StringView relative, StringView text) const {
                WriteFile(_root / relative, text);
            }

            String Read(StringView relative) const {
                return ReadFile(_root / relative);
            }

            MigrationRunReport Run(const MigrationRunOptions& options = {}) const {
                return Migrate::RunMigration(_root, Registry(), options);
            }

            Path _base;
            Path _root;
        };

    }  // namespace

    TEST_F(MigrationRunTest, ContentFilesAndManifestsAreWrittenAndASecondRunFindsThemCurrent) {
        const MigrationRunReport first = Run();

        EXPECT_EQ(first.exitCode, Migrate::kMigrationExitOk);
        EXPECT_EQ(first.errors, String());
        EXPECT_EQ(first.output, String("config/SceneConfig.xml: 1 to 2 (refuse-bad): no element changed\n"
                                       "project.xml: contentVersion absent to 2\n"
                                       "migrate: 1 content file, 1 project manifest: 2 changed, 0 current, 0 failed\n"));
        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kMigratedScene));
        EXPECT_EQ(Read("project.xml"), String(kMigratedManifest));
        EXPECT_NE(Run().output.find("0 changed, 2 current"), String::npos);
    }

    TEST_F(MigrationRunTest, TheScanTakesContentRootsOfConfigFoldersAndLeavesOutWhatIsNotTheGames) {
        const Array<StringView, 3> taken{"config/nodes/build/external/Card.xml", "src/config/Nested.xml", "src/engine/config/Scene.xml"};
        const Array<StringView, 8> left{"data/Scene.xml",          "config/UIConfig.xml",       "build-debug/config/Scene.xml",
                                        ".git/config/Scene.xml",   "external/config/Scene.xml", ".bagi-backup/config/Scene.xml",
                                        "engine/config/Scene.xml", "config/notes.txt"};
        Write("engine/.git", "gitdir: ../.git/modules/engine\n");
        for (const StringView file : taken) {
            Write(file, "<?xml version=\"1.0\"?>\n<!DOCTYPE node [<!ELEMENT node ANY>]>\n<!-- <other> -->\n<node/>\n");
        }
        for (const StringView file : left) {
            Write(file, file.ends_with("UIConfig.xml") ? StringView("<UIConfig/>\n") : kScene);
        }

        const MigrationRunReport report = Run();

        EXPECT_NE(report.output.find("4 content files, 1 project manifest: 5 changed"), String::npos) << report.output.c_str();
        for (const StringView file : taken) {
            EXPECT_NE(Read(file).find("<node contentVersion=\"2\"/>"), String::npos) << file.data();
        }
        for (const StringView file : left) {
            EXPECT_EQ(Read(file).find("contentVersion"), String::npos) << file.data();
        }
    }

    TEST_F(MigrationRunTest, AFailedFileStaysAndHoldsTheStampOfItsProjectAlone) {
        Write("config/SceneConfig.xml", kRefusedScene);
        Write("other/config/SceneConfig.xml", kScene);
        Write("other/project.xml", kManifest);

        const MigrationRunReport report = Run();

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
        EXPECT_EQ(report.errors, String("config/SceneConfig.xml:1: refuse-bad: cannot\n"
                                        "config/SceneConfig.xml: not changed: a step failed\n"
                                        "project.xml: not stamped: a file of its project failed\n"));
        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kRefusedScene));
        EXPECT_EQ(Read("project.xml"), String(kManifest));
        // A manifest holds back what is below its own folder, which for the root is everything
        EXPECT_EQ(Read("other/config/SceneConfig.xml"), String(kMigratedScene));
        EXPECT_EQ(Read("other/project.xml"), String(kMigratedManifest));
    }

    TEST_F(MigrationRunTest, AnOversizedContentFileFailsByNameAndHoldsTheStamp) {
        const String scene = Oversized(kScene);
        Write("config/SceneConfig.xml", scene);

        const MigrationRunReport checked = Run({.check = true});
        const MigrationRunReport report = Run();

        EXPECT_EQ(checked.exitCode, Migrate::kMigrationExitError);
        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
        EXPECT_NE(report.errors.find(TooLong("config/SceneConfig.xml")), String::npos) << report.errors.c_str();
        EXPECT_TRUE(Read("config/SceneConfig.xml") == scene);
        EXPECT_EQ(Read("project.xml"), String(kManifest));
    }

    TEST_F(MigrationRunTest, AnOversizedDocumentFailsByNameAndHoldsTheContentFiles) {
        const String panel = Oversized("<PanelAsset/>\n");
        Write("config/Panel.xml", panel);

        const MigrationRunReport report = Run();

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
        EXPECT_NE(report.errors.find(TooLong("config/Panel.xml")), String::npos) << report.errors.c_str();
        EXPECT_TRUE(Read("config/Panel.xml") == panel);
        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kScene));
        EXPECT_EQ(Read("project.xml"), String(kManifest));
    }

    TEST_F(MigrationRunTest, AnOversizedManifestFailsByName) {
        const String manifest = Oversized(kManifest);
        Write("project.xml", manifest);

        const MigrationRunReport report = Run();

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
        EXPECT_NE(report.errors.find(TooLong("project.xml")), String::npos) << report.errors.c_str();
        EXPECT_TRUE(Read("project.xml") == manifest);
    }

    TEST_F(MigrationRunTest, AFileTheStampWouldGrowOverTheLimitIsWrittenNowhere) {
        // One byte more than leaves room for the stamp
        const String scene = Padded(kScene, ReaderLimits::kMaxXmlDocumentBytes + 1 - (kMigratedScene.size() - kScene.size()));
        Write("config/SceneConfig.xml", scene);

        const MigrationRunReport checked = Run({.check = true});
        const MigrationRunReport aside = Run({.out = _base / "out"});
        const MigrationRunReport report = Run();

        for (const MigrationRunReport* run : {&checked, &aside, &report}) {
            EXPECT_EQ(run->exitCode, Migrate::kMigrationExitError);
            EXPECT_NE(run->errors.find("config/SceneConfig.xml: the migrated text is"), String::npos) << run->errors.c_str();
        }
        EXPECT_FALSE(PathExists(_base / "out" / "config/SceneConfig.xml"));
        EXPECT_TRUE(Read("config/SceneConfig.xml") == scene);
        EXPECT_EQ(Read("project.xml"), String(kManifest));
    }

    TEST_F(MigrationRunTest, AFileTheStampGrowsToTheLimitIsWrittenAndTheEngineLoadsIt) {
        Write("config/SceneConfig.xml", Padded(kScene, ReaderLimits::kMaxXmlDocumentBytes - (kMigratedScene.size() - kScene.size())));

        const MigrationRunReport report = Run();

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitOk) << report.errors.c_str();
        EXPECT_EQ(Read("config/SceneConfig.xml").size(), ReaderLimits::kMaxXmlDocumentBytes);
        XmlDocument loaded;
        EXPECT_TRUE(loaded.LoadFromFile(_root / "config/SceneConfig.xml")) << String(loaded.GetRefusal()).c_str();
    }

    TEST_F(MigrationRunTest, ADocumentIsRewrittenWithoutAStamp) {
        Write("config/Panel.xml", "<PanelAsset><old/></PanelAsset>\n");
        Write("config/Rules.xml", "<Bindings/>\n");

        const MigrationRunReport checked = Run({.check = true});
        const MigrationRunReport report = Run();

        EXPECT_NE(checked.output.find("config/Panel.xml: needs migration (refuse-bad)\n"), String::npos) << checked.output.c_str();
        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitOk);
        EXPECT_NE(report.output.find("config/Panel.xml: refuse-bad: 1 element\n"), String::npos) << report.output.c_str();
        EXPECT_NE(report.output.find("1 content file, 2 documents, 1 project manifest: 3 changed, 1 current, 0 failed"), String::npos) << report.output.c_str();
        EXPECT_EQ(Read("config/Panel.xml"), String("<PanelAsset><new/></PanelAsset>\n"));
        EXPECT_EQ(Read("config/Rules.xml"), String("<Bindings/>\n"));
        EXPECT_NE(Run().output.find("0 changed, 4 current"), String::npos);
    }

    TEST_F(MigrationRunTest, AFailedDocumentHoldsTheStampOfItsProject) {
        Write("config/Panel.xml", "<PanelAsset><bad/></PanelAsset>\n");

        const MigrationRunReport report = Run();

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
        EXPECT_NE(report.errors.find("config/Panel.xml:1: refuse-bad: cannot\n"), String::npos) << report.errors.c_str();
        EXPECT_EQ(Read("config/Panel.xml"), String("<PanelAsset><bad/></PanelAsset>\n"));
        EXPECT_EQ(Read("project.xml"), String(kManifest));
    }

    TEST_F(MigrationRunTest, ARenamedDocumentIsWrittenUnderItsNewNameAndTheOldFileGoes) {
        Write("config/GamesConfig.xml", kOldConfig);
        const Path backup = _base / "backup";

        const MigrationRunReport report = Run({.backup = backup});

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitOk);
        EXPECT_NE(report.output.find("config/GamesConfig.xml: renamed to AppsConfig.xml\n"), String::npos) << report.output.c_str();
        EXPECT_EQ(Read("config/AppsConfig.xml"), String(kOldConfig));
        EXPECT_FALSE(PathExists(_root / "config/GamesConfig.xml"));
        EXPECT_EQ(ReadFile(backup / "config/GamesConfig.xml"), String(kOldConfig));
        EXPECT_NE(Run().output.find("0 changed"), String::npos);
    }

    TEST_F(MigrationRunTest, ACheckAndAnOutFolderSeeARenameAndLeaveTheFile) {
        Write("config/GamesConfig.xml", kOldConfig);

        const MigrationRunReport checked = Run({.check = true});
        const MigrationRunReport aside = Run({.out = _base / "out"});

        EXPECT_EQ(checked.exitCode, Migrate::kMigrationExitPending);
        EXPECT_NE(checked.output.find("config/GamesConfig.xml: needs migration (refuse-bad)\n"), String::npos) << checked.output.c_str();
        EXPECT_EQ(aside.exitCode, Migrate::kMigrationExitOk);
        EXPECT_EQ(ReadFile(_base / "out" / "config/AppsConfig.xml"), String(kOldConfig));
        EXPECT_FALSE(PathExists(_base / "out" / "config/GamesConfig.xml"));
        EXPECT_EQ(Read("config/GamesConfig.xml"), String(kOldConfig));
        EXPECT_FALSE(PathExists(_root / "config/AppsConfig.xml"));
    }

    TEST_F(MigrationRunTest, ARenameOntoAFileThatExistsIsRefusedAndNothingOfItIsWritten) {
        Write("config/GamesConfig.xml", "<root><old/></root>\n");
        Write("config/AppsConfig.xml", kOldConfig);

        for (const bool check : {true, false}) {
            const MigrationRunReport report = Run({.check = check, .backup = _base / "backup"});

            EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
            EXPECT_NE(report.errors.find("config/GamesConfig.xml: cannot be renamed to AppsConfig.xml"), String::npos) << report.errors.c_str();
            EXPECT_EQ(Read("config/GamesConfig.xml"), String("<root><old/></root>\n"));
            EXPECT_EQ(Read("config/AppsConfig.xml"), String(kOldConfig));
            EXPECT_EQ(Read("project.xml"), String(kManifest));
        }
        EXPECT_FALSE(PathExists(_base / "backup" / "config/GamesConfig.xml"));
    }

    TEST_F(MigrationRunTest, ACheckWritesNothingAndSaysWhatNeedsAStep) {
        const MigrationRunReport report = Run({.check = true, .backup = _base / "backup"});

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitPending);
        EXPECT_EQ(report.output, String("config/SceneConfig.xml: needs migration (1 to 2)\n"
                                        "project.xml: needs migration (contentVersion absent to 2)\n"
                                        "migrate: 1 content file, 1 project manifest: 2 need migration, 0 current, 0 failed\n"));
        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kScene));
        EXPECT_FALSE(PathExists(_base / "backup"));
    }

    TEST_F(MigrationRunTest, AnOutFolderTakesTheNewTextAndTheSourcesStay) {
        const MigrationRunReport report = Run({.out = _base / "out"});

        EXPECT_NE(report.output.find("2 would change"), String::npos) << report.output.c_str();
        EXPECT_EQ(ReadFile(_base / "out" / "config/SceneConfig.xml"), String(kMigratedScene));
        EXPECT_EQ(ReadFile(_base / "out" / "project.xml"), String(kMigratedManifest));
        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kScene));
    }

    TEST_F(MigrationRunTest, ABackupKeepsEveryOriginalAndWritesOverNothing) {
        const Path backup = _root / ".bagi-backup";
        WriteFile(backup / "config/SceneConfig.xml", "<SceneManager><older/></SceneManager>\n");
        WriteFile(backup / "project.xml", kManifest);

        EXPECT_EQ(Run({.backup = backup}).exitCode, Migrate::kMigrationExitOk);

        EXPECT_EQ(ReadFile(backup / "config/SceneConfig.xml"), String("<SceneManager><older/></SceneManager>\n"));
        EXPECT_EQ(ReadFile(backup / "config/SceneConfig.xml.2"), String(kScene));
        // An equal copy is not repeated
        EXPECT_FALSE(PathExists(backup / "project.xml.2"));
    }

#ifndef _WIN32
    TEST_F(MigrationRunTest, ALinkInTheBackupIsNeitherACopyNorWrittenThrough) {
        const Path backup = _base / "backup";
        MakeDirectory(backup / "config");
        CreateSymlink(backup / "project.xml", _root / "project.xml");
        CreateSymlink(backup / "config/SceneConfig.xml", _base / "nowhere.xml");

        EXPECT_EQ(Run({.backup = backup}).exitCode, Migrate::kMigrationExitOk);

        EXPECT_FALSE(PathExists(_base / "nowhere.xml"));
        EXPECT_EQ(ReadFile(backup / "config/SceneConfig.xml.2"), String(kScene));
        EXPECT_EQ(ReadFile(backup / "project.xml.2"), String(kManifest));
    }
#endif

    TEST_F(MigrationRunTest, AFileThatCannotBeBackedUpIsNotTouched) {
        WriteFile(_base / "a-file", "mine");

        const MigrationRunReport report = Run({.backup = _base / "a-file"});

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
        EXPECT_NE(report.errors.find("config/SceneConfig.xml: cannot be backed up, so it is not changed"), String::npos) << report.errors.c_str();
        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kScene));
        EXPECT_EQ(Read("project.xml"), String(kManifest));
    }

    TEST_F(MigrationRunTest, ARootThatIsTheConfigFolderIsSearchedAndOneThatIsNoFolderIsAnError) {
        EXPECT_NE(Migrate::RunMigration(_root / "config", Registry()).output.find("1 content file: 1 changed"), String::npos);

        const MigrationRunReport report = Migrate::RunMigration(_root / "nope", Registry());

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
        EXPECT_NE(report.errors.find("is not a folder"), String::npos) << report.errors.c_str();
    }

    TEST_F(MigrationRunTest, ARootNamedConfigLeavesItsBackupAndItsBuildFoldersAlone) {
        const Path root = _base / "config";
        const Path backup = root / ".bagi-backup";
        const Array<StringView, 3> files{"SceneConfig.xml", "build/SceneConfig.xml", ".git/SceneConfig.xml"};
        for (const StringView file : files) {
            WriteFile(root / file, kScene);
        }

        EXPECT_EQ(Migrate::RunMigration(root, Registry(), {.backup = backup}).exitCode, Migrate::kMigrationExitOk);
        EXPECT_EQ(Migrate::RunMigration(root, Registry(), {.backup = backup}).exitCode, Migrate::kMigrationExitOk);

        EXPECT_EQ(ReadFile(root / "SceneConfig.xml"), String(kMigratedScene));
        EXPECT_EQ(ReadFile(backup / "SceneConfig.xml"), String(kScene));
        EXPECT_EQ(ReadFile(root / "build/SceneConfig.xml"), String(kScene));
        EXPECT_EQ(ReadFile(root / ".git/SceneConfig.xml"), String(kScene));
    }

    TEST_F(MigrationRunTest, TheArgumentsNameTheFolderAndTheMode) {
        const Vector<String> arguments{"--root", "game", "game", "--check", "--out=o", "--backup", "b", "--content-version", "8"};

        const auto request = Migrate::ParseMigrationArguments(arguments);

        ASSERT_TRUE(request.has_value()) << request.error().c_str();
        EXPECT_EQ(request->root, Path("game"));
        EXPECT_TRUE(request->options.check);
        EXPECT_EQ(request->options.out, Path("o"));
        EXPECT_EQ(request->options.backup, Path("b"));
        EXPECT_EQ(request->contentVersion, 8u);
    }

    TEST_F(MigrationRunTest, ArgumentsThatCannotBeFollowedAreRefused) {
        const Array<Vector<String>, 6> refused{
            Vector<String>{"a", "b"},         Vector<String>{"a", "--root", "b"}, Vector<String>{"--root"}, Vector<String>{"--backup", "--check"}, Vector<String>{"--content-version", "new"},
            Vector<String>{"--steps", "mine"}};

        for (const Vector<String>& arguments : refused) {
            const auto request = Migrate::ParseMigrationArguments(arguments);
            ASSERT_FALSE(request.has_value()) << arguments.front().c_str();
            EXPECT_NE(request.error().find("usage:"), String::npos);
        }
    }

    TEST_F(MigrationRunTest, AnotherContentVersionThanTheStepsEndAtChangesNothing) {
        MigrationRequest request{.root = _root, .contentVersion = 3};

        const MigrationRunReport refused = Migrate::RunMigrationCommand(request, Registry());

        EXPECT_EQ(refused.exitCode, Migrate::kMigrationExitError);
        EXPECT_NE(refused.errors.find("content version 2, not 3"), String::npos) << refused.errors.c_str();
        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kScene));
        request.printContentVersion = true;
        EXPECT_EQ(Migrate::RunMigrationCommand(request, Registry()).output, String("2\n"));
    }

    TEST_F(MigrationRunTest, ALaterRunLeavesABackupInsideTheFolderAlone) {
        const Path backup = _root / "old";
        ASSERT_EQ(Run({.backup = backup}).exitCode, Migrate::kMigrationExitOk);

        const MigrationRunReport check = Run({.check = true});
        EXPECT_EQ(check.exitCode, Migrate::kMigrationExitOk) << check.output.c_str();
        EXPECT_EQ(Run().exitCode, Migrate::kMigrationExitOk);
        EXPECT_EQ(Run({.backup = backup}).exitCode, Migrate::kMigrationExitOk);

        EXPECT_EQ(Read("old/config/SceneConfig.xml"), String(kScene));
        EXPECT_EQ(Read("old/project.xml"), String(kManifest));
        EXPECT_FALSE(PathExists(backup / "old"));
    }

    TEST_F(MigrationRunTest, TheRunThatNamesAnOutputFolderInsideTheFolderDoesNotEnterIt) {
        const Path out = _root / "out";
        // Left by an earlier run, or put there by hand: it still needs the step
        Write("out/stale/config/SceneConfig.xml", kScene);

        ASSERT_EQ(Run({.out = out}).exitCode, Migrate::kMigrationExitOk);

        EXPECT_TRUE(PathExists(out / "config/SceneConfig.xml"));
        EXPECT_FALSE(PathExists(out / "out"));
    }

    TEST_F(MigrationRunTest, ABackupFolderThatCannotBeMarkedIsRefused) {
        Write("mine/notes.txt", "a person's");
        const Array<Path, 3> refused{_root / "config", _root / "config/old", _root / "mine"};

        for (const Path& backup : refused) {
            const MigrationRunReport report = Run({.backup = backup});
            EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError) << backup.View().data();
            EXPECT_NE(report.errors.find("backup folder"), String::npos) << report.errors.c_str();
        }

        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kScene));
        EXPECT_EQ(Read("project.xml"), String(kManifest));
        EXPECT_FALSE(PathExists(_root / "config/old"));
        EXPECT_FALSE(PathExists(_root / "mine" / Migrate::kMigrationBackupMarker));
    }

    TEST_F(MigrationRunTest, ACheckOrOutRunWithATargetInAConfigFolderIsRefused) {
        Write("config/old/SceneConfig.xml", kScene);
        const Array<MigrationRunOptions, 6> refused{MigrationRunOptions{.check = true, .out = _root / "config"},
                                                    MigrationRunOptions{.check = true, .backup = _root / "config"},
                                                    MigrationRunOptions{.out = _root / "config"},
                                                    MigrationRunOptions{.backup = _root / "config/old", .out = _base / "out"},
                                                    MigrationRunOptions{.check = true, .out = _root / "config/old"},
                                                    MigrationRunOptions{.out = _root / "config/new"}};

        for (const MigrationRunOptions& options : refused) {
            const MigrationRunReport report = Run(options);
            EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError) << report.output.c_str();
            EXPECT_NE(report.errors.find("config` folder"), String::npos) << report.errors.c_str();
        }

        EXPECT_FALSE(PathExists(_root / "config/new"));
        EXPECT_FALSE(PathExists(_base / "out"));
    }

}  // namespace BECore::Tests
