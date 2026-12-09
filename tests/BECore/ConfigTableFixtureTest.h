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

    }  // namespace ConfigTableFixtureData

}  // namespace BECore::Tests
