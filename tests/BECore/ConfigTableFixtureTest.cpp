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

        Path RosterGoldenFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / "tables" / "tests" / "fixtures" / "roster" / "expected" / "Roster.xml";
        }

        /// The config the way a game reads it under `--strict-config`: strict values, strict layout, every finding an error
        template <typename Config>
        struct StrictLoad {
            XmlDeserializer reader;
            Config config;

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

        /// Replaces the first `from` of the golden text with `to`
        bool ReplaceFirst(String& text, const String& from, const String& to) {
            const size_t at = text.find(from);
            if (at == String::npos) {
                return false;
            }
            text.replace(at, from.size(), to);
            return true;
        }

    }  // namespace

    TEST(ConfigTableFixtureTest, TheEngineReadsTheGeneratedTableWithTheValuesOfTheSheet) {
        const String xml = ReadFile(GoldenFile());
        ASSERT_FALSE(xml.empty());

        const StrictLoad<TableHeroConfig> loaded(xml);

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
        ASSERT_TRUE(ReplaceFirst(xml, "hp=\"200\"", "hp=\"201\""));

        const StrictLoad<TableHeroConfig> loaded(xml);

        ASSERT_EQ(loaded.reader.GetErrors().size(), 1u) << loaded.Report().c_str();
        EXPECT_NE(loaded.reader.GetErrors()[0].errorMessage.find("outside the range [1, 200]"), String::npos);
    }

    TEST(ConfigTableFixtureTest, TheEngineReadsTheGeneratedRosterWithReferencesChildListsMapsAndPairs) {
        const String xml = ReadFile(RosterGoldenFile());
        ASSERT_FALSE(xml.empty());

        const StrictLoad<TableRosterConfig> loaded(xml);

        EXPECT_TRUE(loaded.reader.GetErrors().empty()) << loaded.Report().c_str();
        EXPECT_TRUE(loaded.reader.GetWarnings().empty());
        const TableRosterConfig& roster = loaded.config;

        ASSERT_EQ(roster.factions.size(), 2u);
        EXPECT_EQ(roster.factions[0].id, "frost");
        EXPECT_EQ(roster.factions[1].name, "Ember Order");

        ASSERT_EQ(roster.items.size(), 2u);
        EXPECT_EQ(roster.items[0].id, "sword");
        EXPECT_EQ(roster.items[0].cost.first, 10);
        EXPECT_EQ(roster.items[0].cost.second, 0);
        EXPECT_EQ(roster.items[1].name, "Potion, red");
        EXPECT_EQ(roster.items[1].cost.first, 5);
        EXPECT_EQ(roster.items[1].cost.second, 3);

        ASSERT_EQ(roster.units.size(), 3u);

        const TableUnit& knight = roster.units[0];
        EXPECT_EQ(knight.id, "u_knight");
        EXPECT_EQ(knight.faction, "frost");
        EXPECT_EQ(knight.allies, (Vector<String>{"u_mage", "u_rogue"}));
        ASSERT_EQ(knight.caps.size(), 2u);
        EXPECT_EQ(knight.caps.at("hp"), 100);
        EXPECT_EQ(knight.caps.at("mp"), 20);
        ASSERT_EQ(knight.levels.size(), 2u);
        EXPECT_EQ(knight.levels[0].id, "k1");
        EXPECT_EQ(knight.levels[0].xp, 0);
        EXPECT_EQ(knight.levels[0].hp, 100);
        ASSERT_EQ(knight.levels[0].rewards.size(), 2u);
        EXPECT_EQ(knight.levels[0].rewards[0].item, "sword");
        EXPECT_EQ(knight.levels[0].rewards[0].count, 1);
        EXPECT_EQ(knight.levels[0].rewards[1].item, "potion");
        EXPECT_EQ(knight.levels[0].rewards[1].count, 2);
        EXPECT_EQ(knight.levels[1].id, "k2");
        EXPECT_EQ(knight.levels[1].hp, 140);
        ASSERT_EQ(knight.levels[1].rewards.size(), 1u);
        EXPECT_EQ(knight.levels[1].rewards[0].count, 5);
        ASSERT_EQ(knight.perks.size(), 2u);
        EXPECT_EQ(knight.perks.at(1).name, "Shield Wall");
        EXPECT_EQ(knight.perks.at(1).power, 3);
        EXPECT_EQ(knight.perks.at(2).name, "Rally");

        // A unit with no level or perk rows has no such element: the fields keep their defaults
        const TableUnit& mage = roster.units[1];
        EXPECT_EQ(mage.faction, "ember");
        EXPECT_EQ(mage.allies, (Vector<String>{"u_knight"}));
        EXPECT_EQ(mage.caps.at("mp"), 100);
        EXPECT_TRUE(mage.levels.empty());
        EXPECT_TRUE(mage.perks.empty());

        const TableUnit& rogue = roster.units[2];
        EXPECT_TRUE(rogue.faction.empty());
        EXPECT_TRUE(rogue.allies.empty());
        EXPECT_TRUE(rogue.caps.empty());
        ASSERT_EQ(rogue.levels.size(), 2u);
        EXPECT_EQ(rogue.levels[1].id, "r2");
        EXPECT_EQ(rogue.levels[1].xp, 40);
        EXPECT_TRUE(rogue.levels[1].rewards.empty());
        ASSERT_EQ(rogue.perks.size(), 1u);
        EXPECT_EQ(rogue.perks.at(1).power, 5);
    }

    TEST(ConfigTableFixtureTest, EachHalfOfARosterPairOutsideTheRangeIsAnErrorOfTheEngineToo) {
        String xml = ReadFile(RosterGoldenFile());
        ASSERT_TRUE(ReplaceFirst(xml, "first=\"10\" second=\"0\"", "first=\"10000\" second=\"-1\""));

        const StrictLoad<TableRosterConfig> loaded(xml);

        ASSERT_EQ(loaded.reader.GetErrors().size(), 2u) << loaded.Report().c_str();
        EXPECT_NE(loaded.Report().find("cost.first: Value 10000 is outside the range [0, 9999]"), String::npos) << loaded.Report().c_str();
        EXPECT_NE(loaded.Report().find("cost.second: Value -1 is outside the range [0, 9999]"), String::npos) << loaded.Report().c_str();
    }

    TEST(ConfigTableFixtureTest, ARosterMapValueOutsideTheRangeIsAnErrorOfTheEngineToo) {
        String xml = ReadFile(RosterGoldenFile());
        ASSERT_TRUE(ReplaceFirst(xml, "key=\"mp\" value=\"100\"", "key=\"mp\" value=\"101\""));

        const StrictLoad<TableRosterConfig> loaded(xml);

        ASSERT_EQ(loaded.reader.GetErrors().size(), 1u) << loaded.Report().c_str();
        EXPECT_NE(loaded.reader.GetErrors()[0].errorMessage.find("outside the range [0, 100]"), String::npos);
    }

}  // namespace BECore::Tests
