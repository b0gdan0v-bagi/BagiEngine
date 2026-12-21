// Step 8 to 9 of the content migration (BECore/Migrate/Steps/S0008AppNames.cpp): the names of the app in the documents that carry no version. The fixture pairs are
// tools/migrate/tests/fixtures/app_names/; a `before` with no `after` is a file the step refuses.

#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/BindingsTestTypes.h>
#include <BECore/Migrate/MigrationRun.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/MigrationFixtures.h>
#include <Common/TempPath.h>

namespace BECore::Tests {

    using namespace MigrationTwin;

    namespace {

        constexpr uint32_t kFromVersion = 8;

        /// A `<root>` config is told by its file name; another document by its root element, so the name of its case does
        String FileNameOfCase(StringView caseName) {
            if (caseName.starts_with("games_config")) {
                return String("GamesConfig.xml");
            }
            if (caseName.starts_with("application_config")) {
                return String("ApplicationConfig.xml");
            }
            if (caseName.starts_with("editor_widgets")) {
                return String("WidgetsConfig.xml");
            }
            if (caseName.starts_with("widgets_config")) {
                return String("GameWidgetsConfig.xml");
            }
            if (caseName.starts_with("engine_app_panel")) {
                return String("GamePanel.xml");
            }
            if (caseName.starts_with("engine_dialog")) {
                return String("NewGamePanel.xml");
            }
            if (caseName.starts_with("particle_presets")) {
                return String("GameParticlePresets.xml");
            }
            if (caseName.starts_with("field_help")) {
                return String("GameFieldHelpConfig.xml");
            }
            return Format("{}.xml", caseName);
        }

    }  // namespace

    TEST(MigrationStepAppNamesTest, TheDocumentsGiveTheirFixtures) {
        ExpectDocumentFixtures(kFromVersion, FixtureFolder("app_names"), &FileNameOfCase);
    }

    TEST(MigrationStepAppNamesTest, AMigratedBindingsDocumentLinksWithTheLevelApp) {
        constexpr StringView kBefore = R"(<Bindings><context ui="BndUi" game="BndFacts"/><bindings>)"
                                       R"(<binding on="ActionEvent" when="game.count > 0" call="ui.SetNumber" args="event.value, game.count"/></bindings></Bindings>)";
        const StepRun migrated = RunDocumentStep(kFromVersion, "Rules.xml", kBefore);

        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(migrated.text));
        const auto linked = ReadBindings(reader, "Rules.xml");

        ASSERT_TRUE(linked.has_value()) << (linked ? "" : linked.error().front().c_str());
        EXPECT_NE(migrated.text.find(R"(app="BndFacts")"), String::npos) << migrated.text.c_str();
    }

    TEST(MigrationStepAppNamesTest, TheMigratedOldAppPanelLoadsWithNoIssue) {
        const StepRun migrated = RunDocumentStep(kFromVersion, "GamePanel.xml", ReadFile(FixtureFolder("app_names") / "panel_old_engine.before.xml"));

        const PanelLoadResult loaded = LoadPanelAsset(StringView(migrated.text));

        EXPECT_TRUE(loaded.issues.empty()) << (loaded.issues.empty() ? "" : loaded.issues.front().message.c_str());
    }

    TEST(MigrationStepAppNamesTest, AMigratedApplicationConfigAsksForThePlayMode) {
        const StepRun migrated = RunDocumentStep(kFromVersion, "ApplicationConfig.xml", ReadFile(FixtureFolder("app_names") / "application_config.before.xml"));

        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(migrated.text));
        const ApplicationConfigLoad load = LoadApplicationConfig(reader);

        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(load.config._mode, RunMode::Play);
    }

    TEST(MigrationStepAppNamesTest, TheWidgetsOfThePlayModeTakeTheNameTheProgramReads) {
        auto registry = Migrate::MigrationRegistry::Create(Migrate::EngineMigrationSteps());
        ASSERT_TRUE(registry.has_value()) << registry.error().c_str();

        const Migrate::MigrationFileResult result = Migrate::ProcessDocumentFile("GameWidgetsConfig.xml", ReadFile(FixtureFolder("app_names") / "widgets_config.before.xml"), *registry);

        ASSERT_TRUE(result.renamedTo.has_value());
        EXPECT_EQ(*result.renamedTo, Format("{}.xml", GetWidgetsConfigName(RunMode::Play).ToStringView()));
    }

    TEST(MigrationStepAppNamesTest, ARunOverAFolderReachesTheWidgetsOfTheEditor) {
        auto registry = Migrate::MigrationRegistry::Create(Migrate::EngineMigrationSteps());
        ASSERT_TRUE(registry.has_value()) << registry.error().c_str();
        const Path root = TestTempDirectory("BagiMigrationAppNamesWidgetsTest");
        MakeEmptyDirectory(root);
        WriteFile(root / "config" / "WidgetsConfig.xml", ReadFile(FixtureFolder("app_names") / "editor_widgets.before.xml"));

        const Migrate::MigrationRunReport report = Migrate::RunMigration(root, *registry);

        EXPECT_EQ(report.exitCode, Migrate::kMigrationExitOk) << report.errors.c_str();
        EXPECT_EQ(ReadFile(root / "config" / "WidgetsConfig.xml"), ReadFile(FixtureFolder("app_names") / "editor_widgets.after.xml"));
        RemoveDirectory(root);
    }

    TEST(MigrationStepAppNamesTest, ARunOverAFolderRenamesTheAppsPresetAndHelpFilesOnce) {
        auto registry = Migrate::MigrationRegistry::Create(Migrate::EngineMigrationSteps());
        ASSERT_TRUE(registry.has_value()) << registry.error().c_str();
        const Path root = TestTempDirectory("BagiMigrationAppNamesTest");
        MakeEmptyDirectory(root);
        const String presets = ReadFile(FixtureFolder("app_names") / "particle_presets.before.xml");
        const String help = ReadFile(FixtureFolder("app_names") / "field_help.before.xml");
        WriteFile(root / "config" / "GameParticlePresets.xml", presets);
        WriteFile(root / "config" / "GameFieldHelpConfig.xml", help);

        const Migrate::MigrationRunReport first = Migrate::RunMigration(root, *registry);

        EXPECT_EQ(first.exitCode, Migrate::kMigrationExitOk) << first.errors.c_str();
        EXPECT_EQ(ReadFile(root / "config" / "AppParticlePresets.xml"), presets);
        EXPECT_EQ(ReadFile(root / "config" / "AppFieldHelpConfig.xml"), help);
        EXPECT_FALSE(PathExists(root / "config" / "GameParticlePresets.xml"));
        EXPECT_FALSE(PathExists(root / "config" / "GameFieldHelpConfig.xml"));
        EXPECT_NE(Migrate::RunMigration(root, *registry).output.find("0 changed"), String::npos);
        RemoveDirectory(root);
    }

    TEST(MigrationStepAppNamesTest, ARunOverAFolderRenamesTheAppsCopiesOfThePanelsOnce) {
        auto registry = Migrate::MigrationRegistry::Create(Migrate::EngineMigrationSteps());
        ASSERT_TRUE(registry.has_value()) << registry.error().c_str();
        const Path root = TestTempDirectory("BagiMigrationAppNamesPanelsTest");
        MakeEmptyDirectory(root);
        const Path panels = root / "config" / "panels";
        WriteFile(panels / "GamePanel.xml", ReadFile(FixtureFolder("app_names") / "engine_app_panel.before.xml"));
        WriteFile(panels / "NewGamePanel.xml", ReadFile(FixtureFolder("app_names") / "engine_dialog.before.xml"));

        const Migrate::MigrationRunReport first = Migrate::RunMigration(root, *registry);

        EXPECT_EQ(first.exitCode, Migrate::kMigrationExitOk) << first.errors.c_str();
        EXPECT_EQ(ReadFile(panels / "AppPanel.xml"), ReadFile(FixtureFolder("app_names") / "engine_app_panel.after.xml"));
        EXPECT_EQ(ReadFile(panels / "NewAppPanel.xml"), ReadFile(FixtureFolder("app_names") / "engine_dialog.after.xml"));
        EXPECT_FALSE(PathExists(panels / "GamePanel.xml"));
        EXPECT_FALSE(PathExists(panels / "NewGamePanel.xml"));
        EXPECT_NE(Migrate::RunMigration(root, *registry).output.find("0 changed"), String::npos);
        RemoveDirectory(root);
    }

}  // namespace BECore::Tests
