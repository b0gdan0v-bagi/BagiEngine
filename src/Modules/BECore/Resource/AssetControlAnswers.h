#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The `cache` of `asset_stats`; `budgetBytes` is 0 without a budget
    struct AssetCacheAnswer {
        BE_CLASS(AssetCacheAnswer)

        BE_REFLECT_FIELD uint64_t budgetBytes = 0;
        BE_REFLECT_FIELD uint64_t bytes = 0;
        BE_REFLECT_FIELD uint64_t count = 0;
    };

    /// A group of the `groups` of `asset_stats`
    struct AssetGroupAnswer {
        BE_CLASS(AssetGroupAnswer)

        BE_REFLECT_FIELD uint64_t bytes = 0;
        BE_REFLECT_FIELD uint64_t failed = 0;
        BE_REFLECT_FIELD uint64_t items = 0;
        BE_REFLECT_FIELD uint64_t loaded = 0;
        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD double progress = 0.0;
    };

    /// A load of the `recent` list of `asset_stats`
    struct AssetLoadAnswer {
        BE_CLASS(AssetLoadAnswer)

        BE_REFLECT_FIELD uint64_t bytes = 0;
        BE_REFLECT_FIELD double decodeMs = 0.0;
        BE_REFLECT_FIELD bool failed = false;
        BE_REFLECT_FIELD double mainMs = 0.0;
        BE_REFLECT_FIELD PoolString path;
    };

    /// The `totals` of `asset_stats`
    struct AssetTotalsAnswer {
        BE_CLASS(AssetTotalsAnswer)

        BE_REFLECT_FIELD uint64_t bytes = 0;
        BE_REFLECT_FIELD double decodeMs = 0.0;
        BE_REFLECT_FIELD uint64_t failed = 0;
        BE_REFLECT_FIELD uint64_t loads = 0;
        BE_REFLECT_FIELD double mainMs = 0.0;
    };

    struct AssetStatsAnswer {
        BE_CLASS(AssetStatsAnswer)

        BE_REFLECT_FIELD AssetCacheAnswer cache;
        BE_REFLECT_FIELD ArenaVector<AssetGroupAnswer> groups;
        BE_REFLECT_FIELD uint64_t pending = 0;
        BE_REFLECT_FIELD ArenaVector<AssetLoadAnswer> recent;
        BE_REFLECT_FIELD AssetTotalsAnswer totals;
    };

}  // namespace BECore
