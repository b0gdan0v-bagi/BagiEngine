#include "TodoWorkersJson.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <Widgets/Todo/TodoStoreTypes.h>
#include <Widgets/Todo/TodoText.h>

namespace BECore {

    namespace {

        constexpr uint64_t kThousand = 1000;
        constexpr uint64_t kTenthsOfKilo = kThousand / 10;
        constexpr uint64_t kTenthsOfMega = kThousand * kThousand / 10;
        constexpr uint64_t kTenthsOfGiga = kThousand * kThousand * kThousand / 10;
        /// A value of this many tenths or more is shown without the decimal
        constexpr uint64_t kWholeTenths = 1000;
        constexpr uint64_t kTenths = 10;

        void ReadString(JsonView object, StringView key, String& out, size_t limit = kMaxTodoLabelBytes) {
            const Optional<JsonView> found = FindParam(object, key);
            if (!found || !found->IsString()) {
                return;
            }
            String text;
            found->ReadText(text);
            out = String(CutTodoText(text, limit));
        }

        /// What Python would call true: a flag the CLI fills with an object or a number when it is set and with `null` or `false` when not
        bool IsSet(const Optional<JsonView>& value) {
            if (!value) {
                return false;
            }
            if (value->IsBool()) {
                return value->AsBool().value_or(false);
            }
            if (value->IsNumber()) {
                return value->AsDouble().value_or(0.0) != 0.0;
            }
            if (value->IsString()) {
                return value->Raw().size() > 2;
            }
            return value->Size() > 0;
        }

        /// The `total` of an object such as `usage.total`; absent for a missing key, `null` or a count that is no whole number
        Optional<uint64_t> ReadTokenCount(JsonView usage, StringView key) {
            const Optional<JsonView> group = FindParam(usage, key);
            if (!group) {
                return std::nullopt;
            }
            const Optional<JsonView> total = FindParam(*group, "total");
            return total ? total->AsUint64() : std::nullopt;
        }

        void ReadUsage(JsonView owner, TodoWorkerUsage& out, int64_t& recentMinutes) {
            const Optional<JsonView> usage = FindParam(owner, "usage");
            if (!usage || !usage->IsObject()) {
                return;
            }
            out.total = ReadTokenCount(*usage, "total");
            out.recent = ReadTokenCount(*usage, "recent");
            if (const Optional<int64_t> minutes = GetParamInt(*usage, "recentMinutes"); minutes && *minutes > 0) {
                recentMinutes = *minutes;
            }
        }

        TodoWorkerState ChooseState(JsonView row) {
            if (IsSet(FindParam(row, "limited"))) {
                return TodoWorkerState::Limited;
            }
            if (GetParamBool(row, "waiting").value_or(false)) {
                return TodoWorkerState::Waiting;
            }
            if (GetParamBool(row, "active").value_or(false)) {
                return TodoWorkerState::Running;
            }
            if (IsSet(FindParam(row, "stopped"))) {
                return TodoWorkerState::Stopped;
            }
            return TodoWorkerState::Idle;
        }

        void ReadEntry(JsonView row, TodoWorker& worker) {
            const Optional<JsonView> entry = FindParam(row, "entry");
            if (!entry || !entry->IsObject()) {
                return;
            }
            ReadString(*entry, "id", worker.entryId);
            ReadString(*entry, "title", worker.entryTitle);
            ReadString(*entry, "status", worker.entryStatus);
            if (const Optional<JsonView> progress = FindParam(*entry, "progress"); progress && progress->IsObject()) {
                ReadString(*progress, "text", worker.progressText);
                ReadString(*progress, "detail", worker.progressDetail);
            }
        }

        void ReadQueue(JsonView row, TodoWorker& worker) {
            const Optional<JsonView> queue = FindParam(row, "queue");
            if (!queue || !queue->IsArray()) {
                return;
            }
            worker.queueCount = queue->Size();
            for (const JsonView item : queue->Items()) {
                if (worker.queue.size() >= kMaxTodoWorkerQueue) {
                    break;
                }
                String id;
                if (item.IsString() && item.ReadText(id) && !id.empty()) {
                    worker.queue.emplace_back(CutTodoText(id, kMaxTodoLabelBytes));
                }
            }
        }

        /// A row needs a string `name`; anything else drops it
        Optional<TodoWorker> ReadWorker(JsonView row, int64_t& recentMinutes) {
            if (!row.IsObject()) {
                return std::nullopt;
            }
            TodoWorker worker;
            ReadString(row, "name", worker.name);
            if (worker.name.empty()) {
                return std::nullopt;
            }
            if (const Optional<JsonView> head = FindParam(row, "head"); head && head->IsObject()) {
                ReadString(*head, "branch", worker.branch);
                ReadString(*head, "commit", worker.commit);
            }
            worker.dirty = GetParamBool(row, "dirty").value_or(false);
            worker.queuePaused = GetParamBool(row, "queuePaused").value_or(false);
            worker.state = ChooseState(row);
            ReadEntry(row, worker);
            ReadQueue(row, worker);
            ReadUsage(row, worker.usage, recentMinutes);
            return worker;
        }

    }  // namespace

    std::expected<TodoWorkersList, String> ParseTodoWorkers(StringView text) {
        JsonTape tape;
        if (const auto parsed = tape.Parse(WithoutTodoBom(text)); !parsed) {
            return std::unexpected(Format("the answer is no JSON: {} at offset {}", parsed.error().message, parsed.error().offset));
        }
        const JsonView root(tape, 0);
        if (!root.IsObject()) {
            return std::unexpected(String("the answer is no object"));
        }
        const Optional<JsonView> workers = FindParam(root, "workers");
        if (!workers || !workers->IsArray()) {
            return std::unexpected(String("the answer has no list of workers"));
        }
        TodoWorkersList result;
        ReadString(root, "store", result.store);
        int64_t rowMinutes = 0;
        ReadUsage(root, result.machineUsage, result.recentMinutes);
        uint32_t dropped = 0;
        bool capped = false;
        for (const JsonView item : workers->Items()) {
            if (result.workers.size() >= kMaxTodoWorkers) {
                capped = true;
                break;
            }
            if (Optional<TodoWorker> worker = ReadWorker(item, rowMinutes)) {
                result.workers.push_back(std::move(*worker));
            } else {
                ++dropped;
            }
        }
        if (result.recentMinutes == 0) {
            result.recentMinutes = rowMinutes;
        }
        if (dropped > 0 || capped) {
            LOG_WARNING("Todo workers: {} rows dropped as malformed{}", dropped, capped ? ", the list was cut at the cap" : "");
        }
        return result;
    }

    String FormatTodoTokens(uint64_t count) {
        if (count < kThousand) {
            return Format("{}", count);
        }
        const char* suffix = "K";
        uint64_t tenthUnit = kTenthsOfKilo;
        if (count >= kThousand * kThousand * kThousand) {
            suffix = "G";
            tenthUnit = kTenthsOfGiga;
        } else if (count >= kThousand * kThousand) {
            suffix = "M";
            tenthUnit = kTenthsOfMega;
        }
        // Cut, not rounded: a count just under a unit never reads as the next unit's "1000K"
        const uint64_t tenths = count / tenthUnit;
        if (tenths >= kWholeTenths) {
            return Format("{}{}", tenths / kTenths, suffix);
        }
        return Format("{}.{}{}", tenths / kTenths, tenths % kTenths, suffix);
    }

    StringView DescribeTodoWorkerState(TodoWorkerState state) {
        switch (state) {
            case TodoWorkerState::Running:
                return "running";
            case TodoWorkerState::Waiting:
                return "waiting";
            case TodoWorkerState::Limited:
                return "limited";
            case TodoWorkerState::Stopped:
                return "stopped";
            case TodoWorkerState::Idle:
                return "idle";
        }
        return "idle";
    }

}  // namespace BECore
