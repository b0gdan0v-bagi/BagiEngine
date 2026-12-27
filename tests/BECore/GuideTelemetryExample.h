#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::Tests {

    /*
     * The section "Your own events" of the guide for people (`docs/guide/telemetry.md`) excerpts the code below. It is here and not in the page so
     * that it is compiled and run by `GuideTelemetryExampleTest`. The class names are used by this example only, because the reflection registry
     * refuses two classes of one name.
     */
    namespace GuideTelemetryExample {

        /// A level the player finished: how it went, and nothing about who played it
        struct LevelFinished {
            BE_EVENT(LevelFinished)

            BE_REFLECT_FIELD int32_t level = 0;
            BE_REFLECT_FIELD int32_t moves = 0;
            BE_REFLECT_FIELD float seconds = 0.0f;
        };

        /// The player asked for a hint
        struct HintUsed {
            BE_EVENT(HintUsed)

            BE_REFLECT_FIELD int32_t level = 0;
            BE_REFLECT_FIELD PoolString hint;  // a name from the game's content, never a text a person typed
        };

        /// The moves of a whole level: the bytes go as an attachment, and this record says which one
        struct LevelReplay {
            BE_EVENT(LevelReplay)

            BE_REFLECT_FIELD int32_t level = 0;
            BE_REFLECT_FIELD uint32_t attachment = 0;
        };

        inline void ReportLevelFinished(int32_t level, int32_t moves, float seconds) {
            CoreManager::GetTelemetry().Send(LevelFinished{.level = level, .moves = moves, .seconds = seconds});
        }

        inline void ReportHint(int32_t level, PoolString hint) {
            CoreManager::GetTelemetry().Send(HintUsed{.level = level, .hint = hint});
        }

        inline void ReportReplay(int32_t level, Span<const uint8_t> moves) {
            Telemetry& telemetry = CoreManager::GetTelemetry();
            if (const Optional<uint32_t> attachment = telemetry.Attach(moves)) {
                telemetry.Send(LevelReplay{.level = level, .attachment = *attachment});
            }
        }

    }  // namespace GuideTelemetryExample

}  // namespace BECore::Tests
