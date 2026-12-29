#include <BECore/File/File.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/MigrationRun.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <Common/LockedFile.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

// A migration that meets a file it cannot read or write, or that an earlier run left half done. A file that must fail at its write
// is made to by holding its `.tmp`, so these cases also stand for a run that stopped there.
namespace BECore::Tests {

    using Migrate::MigrationContext;
    using Migrate::MigrationRegistry;
    using Migrate::MigrationRunOptions;
    using Migrate::MigrationRunReport;
    using Migrate::MigrationStep;
    using Migrate::XmlTextDocument;

    namespace {

        constexpr StringView kScene = "<SceneManager/>\n";
        constexpr StringView kMigratedScene = "<SceneManager contentVersion=\"2\"/>\n";
        constexpr StringView kCard = "<node/>\n";
        constexpr StringView kMigratedCard = "<node contentVersion=\"2\"/>\n";
        constexpr StringView kPanel = "<PanelAsset><old/></PanelAsset>\n";
        constexpr StringView kMigratedPanel = "<PanelAsset><new/></PanelAsset>\n";
        constexpr StringView kManifest = "<project name=\"Game\" startScene=\"Main\"/>\n";
        constexpr StringView kMigratedManifest = "<project name=\"Game\" startScene=\"Main\" contentVersion=\"2\"/>\n";

        void Nothing(XmlTextDocument& /*document*/, MigrationContext& /*context*/) {}

        void RewriteDocument(XmlTextDocument& document, StringView fileName, MigrationContext& context) {
            for (const auto* element : document.Root().FindAll([](const Migrate::XmlTextElement& child) { return child.Name() == "bad"; })) {
                context.Fail(element, "cannot");
            }
            for (auto* element : document.Root().FindAll([](const Migrate::XmlTextElement& child) { return child.Name() == "old"; })) {
                element->Rename("new");
                context.Report(element, "renamed");
            }
            if (fileName == "GamesConfig.xml") {
                context.Rename("AppsConfig.xml");
            } else if (fileName == "Case.xml") {
                context.Rename("case.xml");
            }
        }

        MigrationRegistry Registry() {
            const Array<MigrationStep, 1> steps{MigrationStep{1, "rewrite", &Nothing, Migrate::kEngineTrack, "", &RewriteDocument}};
            auto registry = MigrationRegistry::Create(steps);
            EXPECT_TRUE(registry.has_value());
            return std::move(*registry);
        }

        size_t CountOf(const String& text, StringView part) {
            size_t count = 0;
            for (size_t at = text.find(part.data(), 0, part.size()); at != String::npos; at = text.find(part.data(), at + part.size(), part.size())) {
                ++count;
            }
            return count;
        }

        /// A project of the test: two content files, a document and the manifest, all old
        class MigrationInterruptTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _base = TestTempDirectory("BagiMigrationInterruptTest");
                MakeEmptyDirectory(_base);
                _root = _base / "game";
                Write("config/SceneConfig.xml", kScene);
                Write("config/nodes/Card.xml", kCard);
                Write("config/Panel.xml", kPanel);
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

            /// The temporary name a write of @p relative goes through, made so that it can be held
            Path TempOf(StringView relative) const {
                const Path temp = _root / Format("{}.tmp", relative);
                WriteFile(temp, "");
                return temp;
            }

            void ExpectContentAndManifestOld() const {
                EXPECT_EQ(Read("config/SceneConfig.xml"), String(kScene));
                EXPECT_EQ(Read("config/nodes/Card.xml"), String(kCard));
                EXPECT_EQ(Read("project.xml"), String(kManifest));
            }

            void ExpectARunFinishes() const {
                const MigrationRunReport report = Run();

                EXPECT_EQ(report.exitCode, Migrate::kMigrationExitOk) << report.errors.c_str();
                EXPECT_EQ(Read("config/SceneConfig.xml"), String(kMigratedScene));
                EXPECT_EQ(Read("config/nodes/Card.xml"), String(kMigratedCard));
                EXPECT_EQ(Read("config/Panel.xml"), String(kMigratedPanel));
                EXPECT_EQ(Read("project.xml"), String(kMigratedManifest));
            }

            Path _base;
            Path _root;
        };

    }  // namespace

    TEST_F(MigrationInterruptTest, AFileThatCannotBeReadFailsACheckAndARunAndHoldsTheManifest) {
        LockedFile card(_root / "config/nodes/Card.xml");
        LockedFile panel(_root / "config/Panel.xml");
        if (!card.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        for (const bool check : {true, false}) {
            const MigrationRunReport report = Run({.check = check});

            EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
            EXPECT_EQ(CountOf(report.errors, "config/nodes/Card.xml: cannot be read"), 1u) << report.errors.c_str();
            EXPECT_EQ(CountOf(report.errors, "config/Panel.xml: cannot be read"), 1u) << report.errors.c_str();
            EXPECT_NE(report.output.find("1 content file, 1 project manifest, 2 unread paths: "), String::npos) << report.output.c_str();
        }
        card.Unlock();
        panel.Unlock();

        // The unread file may be a document, so no content file was written either
        ExpectContentAndManifestOld();
        ExpectARunFinishes();
    }

    TEST_F(MigrationInterruptTest, AManifestThatCannotBeReadFailsTheRun) {
        LockedFile manifest(_root / "project.xml");
        if (!manifest.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        for (const bool check : {true, false}) {
            const MigrationRunReport report = Run({.check = check});

            EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
            EXPECT_EQ(CountOf(report.errors, "project.xml: cannot be read"), 1u) << report.errors.c_str();
        }
        manifest.Unlock();

        EXPECT_EQ(Read("project.xml"), String(kManifest));
        ExpectARunFinishes();
    }

    TEST_F(MigrationInterruptTest, AFolderOfConfigThatCannotBeListedFailsTheRun) {
        LockedFile folder(_root / "config/nodes");
        if (!folder.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        for (const bool check : {true, false}) {
            const MigrationRunReport report = Run({.check = check});

            EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
            EXPECT_EQ(CountOf(report.errors, "config/nodes: cannot be read"), 1u) << report.errors.c_str();
        }
        folder.Unlock();

        ExpectContentAndManifestOld();
        ExpectARunFinishes();
    }

#if defined(_WIN32)
    // A cloud placeholder carries this attribute, and the folder listing calls such a file neither a file nor a folder
    TEST_F(MigrationInterruptTest, AFileMarkedOfflineIsReadLikeAnyOther) {
        for (const StringView relative : {StringView("config/Panel.xml"), StringView("project.xml")}) {
            MarkFileOffline(_root / relative);
            const Optional<FileInfo> info = GetFileInfo((_root / relative).View());
            ASSERT_TRUE(info && info->kind == FileKind::Other);
        }
        LockedFile panel(_root / "config/Panel.xml");

        const MigrationRunReport held = Run({.check = true});

        EXPECT_EQ(held.exitCode, Migrate::kMigrationExitError);
        EXPECT_EQ(CountOf(held.errors, "config/Panel.xml: cannot be read"), 1u) << held.errors.c_str();
        panel.Unlock();

        const MigrationRunReport checked = Run({.check = true});

        EXPECT_NE(checked.output.find("config/Panel.xml: needs migration"), String::npos) << checked.output.c_str();
        EXPECT_NE(checked.output.find("project.xml: needs migration"), String::npos) << checked.output.c_str();
        ExpectARunFinishes();
    }
#endif

    TEST_F(MigrationInterruptTest, ADocumentThatCannotBeWrittenLeavesEveryContentFile) {
        LockedFile temp(TempOf("config/Panel.xml"));
        if (!temp.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        const MigrationRunReport report = Run();

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitError);
        EXPECT_NE(report.errors.find("config/Panel.xml: cannot be written"), String::npos) << report.errors.c_str();
        EXPECT_NE(report.errors.find("config/SceneConfig.xml: not changed: a document failed"), String::npos) << report.errors.c_str();
        EXPECT_NE(report.output.find("0 changed, 0 current, 4 failed"), String::npos) << report.output.c_str();
        ExpectContentAndManifestOld();
        temp.Unlock();
        ExpectARunFinishes();
    }

    TEST_F(MigrationInterruptTest, ACheckAndAnOutFolderTakeTheContentFilesAFailedDocumentHoldsInPlace) {
        Write("config/Panel.xml", "<PanelAsset><bad/></PanelAsset>\n");

        const MigrationRunReport checked = Run({.check = true});
        const MigrationRunReport aside = Run({.out = _base / "out"});

        EXPECT_NE(checked.output.find("config/SceneConfig.xml: needs migration"), String::npos) << checked.output.c_str();
        EXPECT_EQ(aside.exitCode, Migrate::kMigrationExitError);
        EXPECT_EQ(ReadFile(_base / "out" / "config/SceneConfig.xml"), String(kMigratedScene));
        ExpectContentAndManifestOld();
    }

    TEST_F(MigrationInterruptTest, ARunStoppedAfterTheDocumentsIsFinishedByTheNext) {
        LockedFile scene(TempOf("config/SceneConfig.xml"));
        LockedFile card(TempOf("config/nodes/Card.xml"));
        if (!scene.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        EXPECT_EQ(Run().exitCode, Migrate::kMigrationExitError);
        EXPECT_EQ(Read("config/Panel.xml"), String(kMigratedPanel));
        ExpectContentAndManifestOld();
        scene.Unlock();
        card.Unlock();
        ExpectARunFinishes();
    }

    TEST_F(MigrationInterruptTest, ARunStoppedBeforeTheManifestIsFinishedByTheNext) {
        LockedFile temp(TempOf("project.xml"));
        if (!temp.IsLocked()) {
            GTEST_SKIP() << kCannotLockMessage;
        }

        EXPECT_EQ(Run().exitCode, Migrate::kMigrationExitError);
        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kMigratedScene));
        EXPECT_EQ(Read("project.xml"), String(kManifest));
        temp.Unlock();
        ExpectARunFinishes();
    }

    TEST_F(MigrationInterruptTest, ARenameStoppedBeforeTheRemovalIsFinished) {
        constexpr StringView kOldGames = "<root><old/></root>\n";
        constexpr StringView kNewGames = "<root><new/></root>\n";
        Write("config/GamesConfig.xml", kOldGames);
        Write("config/AppsConfig.xml", kNewGames);
        const Path backup = _base / "backup";

        EXPECT_EQ(Run({.check = true}).exitCode, Migrate::kMigrationExitPending);
        const MigrationRunReport report = Run({.backup = backup});

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitOk) << report.errors.c_str();
        EXPECT_FALSE(PathExists(_root / "config/GamesConfig.xml"));
        EXPECT_EQ(Read("config/AppsConfig.xml"), String(kNewGames));
        EXPECT_EQ(ReadFile(backup / "config/GamesConfig.xml"), String(kOldGames));
        EXPECT_EQ(Read("config/SceneConfig.xml"), String(kMigratedScene));
    }

    // Where the file system ignores case the new name is the file itself: taken for the first half of the rename, it would be removed
    TEST_F(MigrationInterruptTest, ARenameThatOnlyChangesTheCaseKeepsTheFile) {
        constexpr StringView kUnchanged = "<PanelAsset/>\n";
        Write("config/Case.xml", kUnchanged);

        static_cast<void>(Run());

        EXPECT_EQ(Read("config/case.xml"), String(kUnchanged));
    }

}  // namespace BECore::Tests
