#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Tutorial/TutorialProgress.h>
#include <Events/EventBase.h>
#include <cstdint>

namespace BECore::TutorialTestData {

    // =========================================================================
    // Reflected test data of the tutorials (Tutorial*Test). The .gen.hpp is generated from this header and included in
    // TutorialLibraryTest.cpp only. The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    /// What the conditions of a tutorial read of a scripted game
    struct TutorialTestView {
        BE_CLASS(TutorialTestView)

        BE_REFLECT_FIELD int32_t turn = 0;
        BE_REFLECT_FIELD int32_t discards = 0;
        BE_REFLECT_FIELD int32_t melds = 0;
        BE_REFLECT_FIELD bool canPung = false;
        BE_REFLECT_FIELD int32_t needed = 0;
        BE_REFLECT_FIELD float share = 0.0f;
        BE_REFLECT_FIELD PoolString suit;
        BE_REFLECT_FIELD Vector<int32_t> ranks;
    };

    /// The save of the scripted game, which carries the progress of the tutorials as a field
    struct TutorialTestSave {
        BE_CLASS(TutorialTestSave)

        BE_REFLECT_FIELD int32_t level = 0;
        BE_REFLECT_FIELD TutorialProgress tutorials;
    };

    /// The scripted game claimed a set
    struct TutorialTestClaimed : EventBase<TutorialTestClaimed> {
        BE_EVENT(TutorialTestClaimed)
    };

    /// The scripted game drew a tile
    struct TutorialTestDrawn : EventBase<TutorialTestDrawn> {
        BE_EVENT(TutorialTestDrawn)
    };

    /// The scripted game discarded a tile
    struct TutorialTestDiscarded : EventBase<TutorialTestDiscarded> {
        BE_EVENT(TutorialTestDiscarded)
    };

}  // namespace BECore::TutorialTestData
