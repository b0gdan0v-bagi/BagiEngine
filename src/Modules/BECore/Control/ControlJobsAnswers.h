#pragma once

#include <BECore/Control/JsonPayload.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    // The answers of `job_status`, `job_cancel` and `job_list` (`ControlJobsControl.cpp`). The texts are views of the job, which the handler (or the `done` of its wait) holds
    // until the answer is written; the client's name is made there, so it is an `ArenaString`. A float of a job's fraction is a double here, so the text of the widened float stays.

    /// One line of what a job printed; `n` counts from 0 for ever
    struct ControlJobLineAnswer {
        BE_CLASS(ControlJobLineAnswer)

        BE_REFLECT_FIELD Optional<TextView> kind;
        BE_REFLECT_FIELD uint64_t n = 0;
        BE_REFLECT_FIELD TextView text;
    };

    /// `job_status`: `logNext` is the cursor for the next `since` (the MCP layer owns the name `next`); `result` is the kind's own JSON text
    struct ControlJobStatusAnswer {
        BE_CLASS(ControlJobStatusAnswer)

        BE_REFLECT_FIELD ArenaString client;
        BE_REFLECT_FIELD double elapsedSeconds = 0.0;
        BE_REFLECT_FIELD Optional<TextView> error;
        BE_REFLECT_FIELD Optional<double> fraction;
        BE_REFLECT_FIELD TextView id;
        BE_REFLECT_FIELD TextView kind;
        BE_REFLECT_FIELD ArenaVector<ControlJobLineAnswer> lines;
        BE_REFLECT_FIELD uint64_t logNext = 0;
        BE_REFLECT_FIELD Optional<JsonPayload> result;
        BE_REFLECT_FIELD PoolString state;
        BE_REFLECT_FIELD TextView text;
        BE_REFLECT_FIELD Optional<bool> truncated;
        BE_REFLECT_FIELD double waited = 0.0;
    };

    /// `job_cancel`
    struct ControlJobCancelAnswer {
        BE_CLASS(ControlJobCancelAnswer)

        BE_REFLECT_FIELD TextView id;
        BE_REFLECT_FIELD PoolString state;
    };

    /// One job of `job_list`: `ControlJobStatusAnswer` without the lines and the result
    struct ControlJobListItemAnswer {
        BE_CLASS(ControlJobListItemAnswer)

        BE_REFLECT_FIELD ArenaString client;
        BE_REFLECT_FIELD double elapsedSeconds = 0.0;
        BE_REFLECT_FIELD Optional<double> fraction;
        BE_REFLECT_FIELD TextView id;
        BE_REFLECT_FIELD TextView kind;
        BE_REFLECT_FIELD PoolString state;
        BE_REFLECT_FIELD TextView text;
    };

    /// `job_list`
    struct ControlJobListAnswer {
        BE_CLASS(ControlJobListAnswer)

        BE_REFLECT_FIELD ArenaVector<ControlJobListItemAnswer> jobs;
    };

}  // namespace BECore
