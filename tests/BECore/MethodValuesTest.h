#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore::MethodValuesData {

    // =========================================================================
    // Reflected test data of the calls with values the caller holds (MethodValuesTest). The .gen.hpp is generated from this header
    // and included in MethodValuesTest.cpp only. The names are unique among all test headers: a type is found by its simple name.
    // =========================================================================

    CORE_ENUM(MvSide, uint8_t, North, East, South)

    struct MvSpot {
        BE_CLASS(MvSpot)

        BE_REFLECT_FIELD int32_t x = 0;
        BE_REFLECT_FIELD int32_t y = 0;
    };

    /// Loadable, so a method that takes it is callable, and never copied
    struct MvOnce {
        BE_CLASS(MvOnce)

        MvOnce() = default;
        MvOnce(const MvOnce&) = delete;
        MvOnce& operator=(const MvOnce&) = delete;
        MvOnce(MvOnce&&) = default;
        MvOnce& operator=(MvOnce&&) = default;

        BE_REFLECT_FIELD int32_t value = 0;
    };

    /// What the methods were given
    struct MvTarget {
        BE_CLASS(MvTarget)

        int32_t whole = 0;
        float ratio = 0.0f;
        double precise = 0.0;
        bool on = false;
        MvSide side = MvSide::North;
        PoolString name;
        const MvSpot* seenSpot = nullptr;
        int32_t shifted = 0;
        mutable int32_t peeked = 0;
        int32_t total = 0;
        int32_t reported = 0;
        int32_t resets = 0;

        BE_FUNCTION void Numbers(int32_t wholeValue, float ratioValue, double preciseValue) {
            whole = wholeValue;
            ratio = ratioValue;
            precise = preciseValue;
        }

        BE_FUNCTION void Switch(bool value) {
            on = value;
        }

        BE_FUNCTION void Face(MvSide value) {
            side = value;
        }

        BE_FUNCTION void Rename(PoolString value) {
            name = value;
        }

        BE_FUNCTION void Look(const MvSpot& spot) {
            seenSpot = &spot;
        }

        BE_FUNCTION void Shift(MvSpot spot) {
            ++spot.x;
            shifted = spot.x;
        }

        BE_FUNCTION void Peek(int32_t value) const {
            peeked = value;
        }

        BE_FUNCTION int32_t Add(int32_t amount) {
            total += amount;
            return total;
        }

        BE_FUNCTION virtual void Report(int32_t value) {
            reported = value;
        }

        BE_FUNCTION void Reset() {
            ++resets;
        }

        BE_FUNCTION void TakeOnce(MvOnce once) {
            total = once.value;
        }

        BE_FUNCTION void TakeMany(Vector<MvOnce> many) {
            total = static_cast<int32_t>(many.size());
        }

        BE_FUNCTION void Steal(MvSpot&& spot) {
            total = spot.x;
        }

        BE_FUNCTION void Poke(int32_t* pointer) {
            total = *pointer;
        }
    };

    struct MvLoudTarget : MvTarget {
        BE_CLASS(MvLoudTarget)

        void Report(int32_t value) override {
            reported = -value;
        }
    };

    /// What the operands read
    struct MvSource {
        BE_CLASS(MvSource)

        BE_REFLECT_FIELD MvSide side = MvSide::North;
        BE_REFLECT_FIELD int32_t amount = 0;
    };

    struct MvDerivedSource : MvSource {
        BE_CLASS(MvDerivedSource)

        BE_REFLECT_FIELD int32_t extra = 0;
    };

}  // namespace BECore::MethodValuesData
