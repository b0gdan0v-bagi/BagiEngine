#include "ConfigTableFixtureTest.h"

#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Generated/ConfigTableFixtureTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ConfigTableFixtureData;

    namespace {

        /// The file `tools/tables` writes for tools/tables/tests/fixtures/csv/Heroes.csv; the test reads it where the tool's own tests do
        Path GoldenFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / "tables" / "tests" / "fixtures" / "expected" / "Heroes.xml";
        }

        /// The config the way a game reads it under `--strict-config`: strict values, strict layout, every finding an error
        struct StrictLoad {
            XmlDeserializer reader;
            TableHeroConfig config;

            explicit StrictLoad(StringView xml) {
                reader.SetStrictValues(true);
                reader.SetStrictLayout(true);
                reader.SetDiagnostics(DiagnosticsMode::Error);
                EXPECT_TRUE(reader.LoadFromString(xml));
                config.Deserialize(reader);
                reader.FinishLoad();
            }

            String Report() const {
                String report;
                for (const DeserializeError& error : reader.GetErrors()) {
                    report += Format("{}: {}\n", error.path, error.errorMessage);
                }
                return report;
            }
        };

    }  // namespace

    TEST(ConfigTableFixtureTest, TheEngineReadsTheGeneratedTableWithTheValuesOfTheSheet) {
        const String xml = ReadFile(GoldenFile());
        ASSERT_FALSE(xml.empty());

        const StrictLoad loaded(xml);

        EXPECT_TRUE(loaded.reader.GetErrors().empty()) << loaded.Report().c_str();
        EXPECT_TRUE(loaded.reader.GetWarnings().empty());
        ASSERT_EQ(loaded.config.heroes.size(), 3u);

        const TableHero& aria = loaded.config.heroes[0];
        EXPECT_EQ(aria.id, "hero_01");
        EXPECT_EQ(aria.name, "Aria");
        EXPECT_EQ(aria.role, TableRole::Archer);
        EXPECT_EQ(aria.level, 12);
        EXPECT_EQ(aria.hp, 120);
        EXPECT_FLOAT_EQ(aria.crit, 0.25f);
        EXPECT_FALSE(aria.boss);
        EXPECT_EQ(aria.tags, (Vector<String>{"a", "b", "c"}));
        EXPECT_EQ(aria.drops, (Vector<int32_t>{1, 2, 30}));
        EXPECT_FALSE(aria.title.has_value());
        EXPECT_EQ(aria.stats.atk, 15);
        EXPECT_EQ(aria.stats.def, 7);

        const TableHero& brann = loaded.config.heroes[1];
        EXPECT_EQ(brann.id, "hero_02");
        EXPECT_EQ(brann.name, "Brann, the Bold");
        EXPECT_EQ(brann.role, TableRole::Warrior);
        EXPECT_EQ(brann.level, 90);
        EXPECT_EQ(brann.hp, 200);
        EXPECT_FLOAT_EQ(brann.crit, 1.0f);
        EXPECT_TRUE(brann.boss);
        EXPECT_EQ(brann.tags, (Vector<String>{"boss", "elite"}));
        EXPECT_EQ(brann.drops, (Vector<int32_t>{0, 99}));
        ASSERT_TRUE(brann.title.has_value());
        EXPECT_EQ(*brann.title, "Warden of \"the\" gate <1>");
        EXPECT_EQ(brann.stats.atk, 40);
        EXPECT_EQ(brann.stats.def, 25);

        // A row with empty list, optional and object cells writes only its scalars: the fields keep their defaults
        const TableHero& cyra = loaded.config.heroes[2];
        EXPECT_EQ(cyra.id, "hero_03");
        EXPECT_EQ(cyra.name, "Cyra");
        EXPECT_EQ(cyra.role, TableRole::Mage);
        EXPECT_EQ(cyra.level, 1);
        EXPECT_EQ(cyra.hp, 1);
        EXPECT_FLOAT_EQ(cyra.crit, 0.0f);
        EXPECT_FALSE(cyra.boss);
        EXPECT_TRUE(cyra.tags.empty());
        EXPECT_TRUE(cyra.drops.empty());
        EXPECT_FALSE(cyra.title.has_value());
        EXPECT_EQ(cyra.stats.atk, 0);
        EXPECT_EQ(cyra.stats.def, 0);
    }

    // The tool refuses a value outside `range`; the engine must refuse the same one, so a hand edit that gets past `check` still shows
    TEST(ConfigTableFixtureTest, AValueOutsideTheRangeOfTheSchemaIsAnErrorOfTheEngineToo) {
        String xml = ReadFile(GoldenFile());
        const size_t at = xml.find("hp=\"200\"");
        ASSERT_NE(at, String::npos);
        xml.replace(at, 8, "hp=\"201\"");

        const StrictLoad loaded(xml);

        ASSERT_EQ(loaded.reader.GetErrors().size(), 1u) << loaded.Report().c_str();
        EXPECT_NE(loaded.reader.GetErrors()[0].errorMessage.find("outside the range [1, 200]"), String::npos);
    }

}  // namespace BECore::Tests
