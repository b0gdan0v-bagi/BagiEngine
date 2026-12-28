#pragma once

#include <Common/SeededSequence.h>
#include <Rooms/RoomTypes.h>

namespace BECore::Tests {

    /// The seeded stream as the random source of the rooms
    inline RandomFn MakeSequence(uint64_t seed) {
        return [sequence = SeededSequence(seed)]() mutable -> uint64_t { return sequence.Next(); };
    }

}  // namespace BECore::Tests
