#pragma once

#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Utils/EnumUtils.h>

namespace BECore::Tests {

    // =========================================================================
    // Reflected twin of tools/tables/tests/fixtures/schema.json (HeroConfig and its types). The names carry a prefix because the
    // registry keeps one type per simple name. The .gen.hpp is included in ConfigTableFixtureTest.cpp only.
    // =========================================================================

    namespace ConfigTableFixtureData {

        CORE_ENUM(TableRole, uint8_t, Warrior, Archer, Mage)

        struct TableStats {
            BE_CLASS(TableStats)

            BE_REFLECT_FIELD int32_t atk = 0;
            BE_REFLECT_FIELD int32_t def = 0;
        };

        struct TableEntity {
            BE_CLASS(TableEntity)

            BE_REFLECT_FIELD BE_FIELD_ATTRS(required) String id;
            BE_REFLECT_FIELD String name;
        };

        struct TableHero : TableEntity {
            BE_CLASS(TableHero)

            BE_REFLECT_FIELD TableRole role = TableRole::Warrior;
            BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 90)) uint8_t level = 0;
            BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 200)) int32_t hp = 0;
            BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1)) float crit = 0.0f;
            BE_REFLECT_FIELD bool boss = false;
            BE_REFLECT_FIELD Vector<String> tags;
            BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 99)) Vector<int32_t> drops;
            BE_REFLECT_FIELD Optional<String> title;
            BE_REFLECT_FIELD TableStats stats;
        };

        struct TableHeroConfig {
            BE_CLASS(TableHeroConfig)

            BE_REFLECT_FIELD Vector<TableHero> heroes;
        };

        // Twin of the roster types of the same schema.json: references (ids as strings), child tables (lists of objects, a map of objects),
        // a scalar map in one cell and a pair as two dotted columns. tools/tables/tests/fixtures/roster/ holds the sheets and the golden.
        struct TableFaction {
            BE_CLASS(TableFaction)

            BE_REFLECT_FIELD BE_FIELD_ATTRS(required) String id;
            BE_REFLECT_FIELD String name;
        };

        struct TableItem {
            BE_CLASS(TableItem)

            BE_REFLECT_FIELD BE_FIELD_ATTRS(required) String id;
            BE_REFLECT_FIELD String name;
            BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 9999)) Pair<int32_t, int32_t> cost;
        };

        struct TableReward {
            BE_CLASS(TableReward)

            BE_REFLECT_FIELD String item;
            BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 99)) int32_t count = 0;
        };

        struct TableUnitLevel {
            BE_CLASS(TableUnitLevel)

            BE_REFLECT_FIELD BE_FIELD_ATTRS(required) String id;
            BE_REFLECT_FIELD int32_t xp = 0;
            BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 999)) int32_t hp = 0;
            BE_REFLECT_FIELD Vector<TableReward> rewards;
        };

        struct TablePerk {
            BE_CLASS(TablePerk)

            BE_REFLECT_FIELD String name;
            BE_REFLECT_FIELD int32_t power = 0;
        };

        struct TableUnit {
            BE_CLASS(TableUnit)

            BE_REFLECT_FIELD BE_FIELD_ATTRS(required) String id;
            BE_REFLECT_FIELD String name;
            BE_REFLECT_FIELD String faction;
            BE_REFLECT_FIELD Vector<String> allies;
            BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 100)) Map<String, int32_t> caps;
            BE_REFLECT_FIELD Vector<TableUnitLevel> levels;
            BE_REFLECT_FIELD Map<int32_t, TablePerk> perks;
        };

        struct TableRosterConfig {
            BE_CLASS(TableRosterConfig)

            BE_REFLECT_FIELD Vector<TableFaction> factions;
            BE_REFLECT_FIELD Vector<TableItem> items;
            BE_REFLECT_FIELD Vector<TableUnit> units;
        };

    }  // namespace ConfigTableFixtureData

}  // namespace BECore::Tests
