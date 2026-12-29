// A migration that a full disk (tests/Common/DiskFull.h) stops at some of its files, then is run again. POSIX only: Windows has no
// limit of the size of a file.
#if !defined(_WIN32)

#include <BECore/Migrate/MigrationCommand.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <Common/DiskFull.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using Migrate::MigrationContext;
    using Migrate::MigrationRegistry;
    using Migrate::MigrationRunOptions;
    using Migrate::MigrationRunReport;
    using Migrate::MigrationStep;
    using Migrate::XmlTextDocument;

    namespace {

        void RenameOld(XmlTextDocument& document, MigrationContext& context) {
            for (auto* element : document.Root().FindAll([](const Migrate::XmlTextElement& child) { return child.Name() == "old"; })) {
                element->Rename("new");
                context.Report(element, "renamed");
            }
        }

        void RenameDocumentFile(XmlTextDocument& document, StringView fileName, MigrationContext& context) {
            RenameOld(document, context);
            if (fileName == "GamesConfig.xml") {
                context.Rename("AppsConfig.xml");
            }
        }

        MigrationRegistry Registry() {
            const Array<MigrationStep, 1> steps{MigrationStep{1, "rename-old", &RenameOld, Migrate::kEngineTrack, "", &RenameDocumentFile}};
            auto registry = MigrationRegistry::Create(steps);
            EXPECT_TRUE(registry.has_value());
            return std::move(*registry);
        }

        struct ProjectFile {
            StringView rel;
            StringView migratedRel;
            StringView opening;
            size_t filler;  ///< bytes of a comment, so that no two files are of one size
            StringView closing;
            bool isDocument = false;
        };

        constexpr StringView kManifestRel = "project.xml";

        /// The documents first and the manifest last, as a run writes them
        constexpr Array<ProjectFile, 5> kProject{{
            {"config/Panel.xml", "config/Panel.xml", "<PanelAsset><old/>", 1100, "</PanelAsset>\n", true},
            {"config/GamesConfig.xml", "config/AppsConfig.xml", "<root><old/>", 1500, "</root>\n", true},
            {"config/SceneConfig.xml", "config/SceneConfig.xml", "<SceneManager>", 300, "</SceneManager>\n"},
            {"config/nodes/Card.xml", "config/nodes/Card.xml", "<node><old/>", 700, "</node>\n"},
            {kManifestRel, kManifestRel, "<project name=\"Game\" startScene=\"Main\">", 900, "</project>\n"},
        }};

        String OldText(const ProjectFile& file) {
            return Format("{}<!--{}-->{}", file.opening, String(file.filler, 'x'), file.closing);
        }

        void WriteProject(const Path& root) {
            for (const ProjectFile& file : kProject) {
                WriteFile(root / file.rel, OldText(file));
            }
        }

        class DiskFullMigrationTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _base = TestTempDirectory("BagiDiskFullMigrationTest");
                MakeEmptyDirectory(_base);

                // What a run that nothing disturbs leaves
                const Path undisturbed = _base / "undisturbed";
                WriteProject(undisturbed);
                const MigrationRunReport report = Migrate::RunMigration(undisturbed, Registry(), {});
                ASSERT_EQ(report.exitCode, Migrate::kMigrationExitOk) << report.errors.c_str();
                for (const ProjectFile& file : kProject) {
                    _migrated.push_back(ReadFile(undisturbed / file.migratedRel));
                    ASSERT_NE(_migrated.back(), OldText(file));
                }
            }

            void TearDown() override {
                RemoveDirectory(_base);
            }

            /// Every boundary of a size a run writes, the copy of the old text included
            Vector<size_t> Limits() const {
                Vector<size_t> limits{0};
                for (size_t i = 0; i < kProject.size(); ++i) {
                    for (const size_t size : {_migrated[i].size(), OldText(kProject[i]).size()}) {
                        limits.push_back(size - 1);
                        limits.push_back(size);
                    }
                }
                eastl::sort(limits.begin(), limits.end());
                return limits;
            }

            Path _base;
            Vector<String> _migrated;  ///< in the order of kProject
        };

    }  // namespace

    TEST_F(DiskFullMigrationTest, EveryFileIsOldOrNewAndASecondRunFinishes) {
        const Path root = _base / "game";
        const Path backup = _base / "backup";
        size_t partialRuns = 0;
        for (const bool backsUp : {false, true}) {
            for (const size_t limit : Limits()) {
                SCOPED_TRACE(Format("limit {}, backup {}", limit, backsUp).c_str());
                MakeEmptyDirectory(root);
                MakeEmptyDirectory(backup);
                WriteProject(root);
                MigrationRunOptions options;
                if (backsUp) {
                    options.backup = backup;
                }
                const MigrationRegistry registry = Registry();

                MigrationRunReport report;
                {
                    DiskFull full(limit);
                    report = Migrate::RunMigration(root, registry, options);
                }

                size_t written = 0;
                bool failedBelowManifest = false;
                bool documentFailed = false;
                for (size_t i = 0; i < kProject.size(); ++i) {
                    const ProjectFile& file = kProject[i];
                    SCOPED_TRACE(file.rel.data());
                    const String old = OldText(file);
                    const bool isManifest = file.rel == kManifestRel;
                    // What fails before a row is known by now: a failed document holds the content files, any failure the manifest
                    const bool held = isManifest ? failedBelowManifest : !file.isDocument && documentFailed;
                    const bool fits = !held && limit >= _migrated[i].size() && (!backsUp || limit >= old.size());
                    written += fits ? 1 : 0;
                    failedBelowManifest |= !fits;
                    documentFailed |= file.isDocument && !fits;

                    EXPECT_EQ(PathExists(root / file.migratedRel), fits || file.rel == file.migratedRel);
                    EXPECT_EQ(PathExists(root / file.rel), !fits || file.rel == file.migratedRel);
                    EXPECT_EQ(ReadFile(root / (fits ? file.migratedRel : file.rel)), fits ? _migrated[i] : old);
                    EXPECT_EQ(report.errors.find(Format("{}: ", file.rel)) != String::npos, !fits) << report.errors.c_str();
                    EXPECT_FALSE(PathExists(root / Format("{}.tmp", file.rel)));
                    EXPECT_FALSE(PathExists(root / Format("{}.tmp", file.migratedRel)));
                    if (backsUp && PathExists(backup / file.rel)) {
                        EXPECT_EQ(ReadFile(backup / file.rel), old);
                    }
                }
                EXPECT_EQ(report.exitCode, written == kProject.size() ? Migrate::kMigrationExitOk : Migrate::kMigrationExitError);
                partialRuns += written > 0 && written < kProject.size() ? 1 : 0;

                const MigrationRunReport again = Migrate::RunMigration(root, registry, options);
                EXPECT_EQ(again.exitCode, Migrate::kMigrationExitOk) << again.errors.c_str();
                for (size_t i = 0; i < kProject.size(); ++i) {
                    const ProjectFile& file = kProject[i];
                    SCOPED_TRACE(file.rel.data());
                    EXPECT_EQ(ReadFile(root / file.migratedRel), _migrated[i]);
                    EXPECT_EQ(PathExists(root / file.rel), file.rel == file.migratedRel);
                    if (backsUp) {
                        EXPECT_EQ(ReadFile(backup / file.rel), OldText(file));
                    }
                }
            }
        }
        EXPECT_GT(partialRuns, 0u);
    }

}  // namespace BECore::Tests

#endif
