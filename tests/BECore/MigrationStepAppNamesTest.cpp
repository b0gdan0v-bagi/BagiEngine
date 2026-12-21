// Step 8 to 9 of the content migration (BECore/Migrate/Steps/S0008AppNames.cpp): the names of the app in the documents that carry no version. The fixture pairs are
// tools/migrate/tests/fixtures/app_names/; a `before` with no `after` is a file the step refuses.

#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/BindingsTestTypes.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/MigrationFixtures.h>

namespace BECore::Tests {

    using namespace MigrationTwin;

    namespace {

        constexpr uint32_t kFromVersion = 8;

        /// A `<root>` config is told by its file name; another document by its root element, so the name of its case does
        String FileNameOfCase(StringView caseName) {
            if (caseName.starts_with("games_config")) {
                return String("GamesConfig.xml");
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

}  // namespace BECore::Tests
