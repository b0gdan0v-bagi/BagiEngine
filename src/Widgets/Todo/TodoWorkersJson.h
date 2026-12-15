#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <expected>

namespace BECore {

    /// Bounds on what the answer of `worker.py list --json` may make the editor hold: the CLI runs a program the service hands out, so its
    /// output is not trusted to be small
    inline constexpr size_t kMaxTodoWorkers = 32;
    inline constexpr size_t kMaxTodoWorkerQueue = 64;

    /// The CLI's own word for what a worker does; the first that holds wins: limited, waiting, running, stopped, else idle
    CORE_ENUM(TodoWorkerState, uint8_t, Running, Waiting, Limited, Stopped, Idle)

    /// Token counts of a worker; a count is absent when the CLI did not send `usage` (no `--usage`)
    struct TodoWorkerUsage {
        Optional<uint64_t> total;
        Optional<uint64_t> recent;
    };

    struct TodoWorker {
        String name;
        String branch;
        String commit;
        /// The entry the worker holds; `entryTitle` and `entryStatus` are empty without `--store`
        String entryId;
        String entryTitle;
        String entryStatus;
        String progressText;
        String progressDetail;
        /// The first kMaxTodoWorkerQueue ids of the queue; `queueCount` counts all of them
        Vector<String> queue;
        size_t queueCount = 0;
        TodoWorkerUsage usage;
        TodoWorkerState state = TodoWorkerState::Idle;
        bool dirty = false;
        bool queuePaused = false;
    };

    struct TodoWorkersList {
        Vector<TodoWorker> workers;
        /// The CLI's `store` word: `ok`, `off` (no token: titles and progress are missing) or what it says of a failure; empty when absent
        String store;
        TodoWorkerUsage machineUsage;
        /// The width of the "recent" window of the usage, in minutes; 0 when the CLI did not say
        int64_t recentMinutes = 0;
    };

    /// Reads the answer of `worker.py list --json [--store] [--usage]`. A key this build does not know is ignored; a missing key, `null` and a wrong type
    /// of an optional key are the default. A row needs a string `name`, else it is dropped and counted in one warning. The error is a sentence
    /// (no JSON, no `workers` list) that never quotes the text.
    [[nodiscard]] std::expected<TodoWorkersList, String> ParseTodoWorkers(StringView text);

    /// A token count in three or four characters of text: `950`, `12.3K`, `1.4M`, `2.1G`
    [[nodiscard]] String FormatTodoTokens(uint64_t count);

    /// The state as the table shows it: `running`, `waiting`, `limited`, `stopped`, `idle`
    [[nodiscard]] StringView DescribeTodoWorkerState(TodoWorkerState state);

}  // namespace BECore
