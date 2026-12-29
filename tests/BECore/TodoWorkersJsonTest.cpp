#include <Common/Printers.h>
#include <Widgets/Todo/TodoWorkersJson.h>

namespace BECore::Tests {

    namespace {

        // Trimmed from `worker.py list --json --store --usage`: an idle worker, a running one with an entry, a queue and tokens, a waiting one, a
        // limited one (`limited` is an object there) and a stopped one
        constexpr StringView kAnswer = R"({
  "usage": {"total": {"input": 1145, "output": 504803, "total": 72534294}, "recent": {"total": 10011398}, "models": {"m": {"total": 1}}, "recentMinutes": 10},
  "store": "ok", "futureKey": {"a": [1, 2]}, "areas": [],
  "workers": [
    {"k": 1, "name": "w1", "head": {"branch": "bogdanov/macpro", "commit": "abc123"}, "dirty": false, "active": false, "waiting": false,
     "limited": null, "stopped": null, "entry": null, "queue": [],
     "usage": {"total": {"total": 5}, "recent": {"total": 0}, "recentMinutes": 10}},
    {"k": 2, "name": "w2", "head": {"branch": "todo/x/hdr", "commit": "9c8b7ed19"}, "dirty": true, "active": true, "waiting": false,
     "limited": null, "stopped": null,
     "entry": {"id": "hdr-postprocess", "title": "3D: no HDR target", "status": "in progress", "branch": "todo/x/hdr", "costCap": null,
               "progress": {"percent": 50, "whole": true, "text": "~50%", "detail": "stage 2/4 · this slice 0/40"}},
     "queue": ["pbr-lighting", "environment-lighting", "demo-showcase-scene"], "queuePaused": "by hand",
     "queueItems": [{"id": "pbr-lighting", "title": "t"}],
     "usage": {"total": {"input": 190, "total": 10351320}, "recent": {"total": 4453830}, "recentMinutes": 10, "context": 107690}},
    {"k": 3, "name": "w3", "active": true, "waiting": true, "entry": {"id": "e3"}},
    {"k": 4, "name": "w4", "active": true, "waiting": true, "limited": {"until": "18:00"}},
    {"k": 5, "name": "w5", "stopped": 1}
  ]
})";

        String QueueOf(size_t count) {
            String text = R"({"workers": [{"name": "w", "queue": [)";
            for (size_t i = 0; i < count; ++i) {
                text += i == 0 ? "\"e" : ",\"e";
                text += Format("{}", i);
                text += "\"";
            }
            text += "]}]}";
            return text;
        }

    }  // namespace

    TEST(TodoWorkersJsonTest, IdleWorkerHasNoEntry) {
        const auto list = ParseTodoWorkers(kAnswer);
        ASSERT_TRUE(list.has_value());
        ASSERT_EQ(list->workers.size(), 5u);
        const TodoWorker& idle = list->workers[0];
        EXPECT_EQ(idle.name, "w1");
        EXPECT_EQ(idle.branch, "bogdanov/macpro");
        EXPECT_EQ(idle.commit, "abc123");
        EXPECT_EQ(idle.state, TodoWorkerState::Idle);
        EXPECT_TRUE(idle.entryId.empty());
        EXPECT_EQ(idle.queueCount, 0u);
        EXPECT_EQ(idle.usage.total, 5u);
    }

    TEST(TodoWorkersJsonTest, RunningWorkerReadsEntryQueueAndUsage) {
        const auto list = ParseTodoWorkers(kAnswer);
        ASSERT_TRUE(list.has_value());
        const TodoWorker& running = list->workers[1];
        EXPECT_EQ(running.state, TodoWorkerState::Running);
        EXPECT_TRUE(running.dirty);
        EXPECT_TRUE(running.queuePaused);
        EXPECT_EQ(running.entryId, "hdr-postprocess");
        EXPECT_EQ(running.entryTitle, "3D: no HDR target");
        EXPECT_EQ(running.entryStatus, "in progress");
        EXPECT_EQ(running.progressText, "~50%");
        EXPECT_EQ(running.progressDetail, "stage 2/4 \xC2\xB7 this slice 0/40");
        ASSERT_EQ(running.queue.size(), 3u);
        EXPECT_EQ(running.queue[1], "environment-lighting");
        EXPECT_EQ(running.queueCount, 3u);
        EXPECT_EQ(running.usage.total, 10351320u);
        EXPECT_EQ(running.usage.recent, 4453830u);
    }

    TEST(TodoWorkersJsonTest, StateFollowsTheCliOrder) {
        const auto list = ParseTodoWorkers(kAnswer);
        ASSERT_TRUE(list.has_value());
        // `waiting` beats `active`, `limited` (an object) beats both, `stopped` counts when it is a non-zero number
        EXPECT_EQ(list->workers[2].state, TodoWorkerState::Waiting);
        EXPECT_EQ(list->workers[3].state, TodoWorkerState::Limited);
        EXPECT_EQ(list->workers[4].state, TodoWorkerState::Stopped);
    }

    TEST(TodoWorkersJsonTest, FlagsThatAreUnsetAreNotSet) {
        const auto list = ParseTodoWorkers(R"({"workers": [
            {"name": "a", "limited": false, "stopped": 0},
            {"name": "b", "limited": {}, "stopped": ""},
            {"name": "c", "limited": "yes"},
            {"name": "d", "active": "true", "waiting": 1}]})");
        ASSERT_TRUE(list.has_value());
        EXPECT_EQ(list->workers[0].state, TodoWorkerState::Idle);
        EXPECT_EQ(list->workers[1].state, TodoWorkerState::Idle);
        EXPECT_EQ(list->workers[2].state, TodoWorkerState::Limited);
        // `waiting` and `active` are booleans: another type is false
        EXPECT_EQ(list->workers[3].state, TodoWorkerState::Idle);
    }

    TEST(TodoWorkersJsonTest, MachineUsageAndStore) {
        const auto list = ParseTodoWorkers(kAnswer);
        ASSERT_TRUE(list.has_value());
        EXPECT_EQ(list->store, "ok");
        EXPECT_EQ(list->machineUsage.total, 72534294u);
        EXPECT_EQ(list->machineUsage.recent, 10011398u);
        EXPECT_EQ(list->recentMinutes, 10);
    }

    TEST(TodoWorkersJsonTest, WithoutStoreAndUsageThePartsAreEmpty) {
        const auto list = ParseTodoWorkers(R"({"store": "off", "workers": [{"name": "w2", "active": true, "entry": {"id": "x", "progress": null}}]})");
        ASSERT_TRUE(list.has_value());
        EXPECT_EQ(list->store, "off");
        EXPECT_FALSE(list->machineUsage.total.has_value());
        EXPECT_EQ(list->recentMinutes, 0);
        const TodoWorker& worker = list->workers[0];
        EXPECT_EQ(worker.entryId, "x");
        EXPECT_TRUE(worker.entryTitle.empty());
        EXPECT_TRUE(worker.entryStatus.empty());
        EXPECT_TRUE(worker.progressText.empty());
        EXPECT_FALSE(worker.usage.total.has_value());
    }

    TEST(TodoWorkersJsonTest, QueuePausedIsSetByAReasonAndNotByNull) {
        const auto list = ParseTodoWorkers(R"({"workers": [{"name": "a", "queuePaused": "by hand"}, {"name": "b", "queuePaused": null},
            {"name": "c", "queuePaused": ""}, {"name": "d"}]})");
        ASSERT_TRUE(list.has_value());
        ASSERT_EQ(list->workers.size(), 4u);
        EXPECT_TRUE(list->workers[0].queuePaused);
        EXPECT_FALSE(list->workers[1].queuePaused);
        EXPECT_FALSE(list->workers[2].queuePaused);
        EXPECT_FALSE(list->workers[3].queuePaused);
    }

    TEST(TodoWorkersJsonTest, WrongTypesOfOptionalKeysAreDefaults) {
        const auto list = ParseTodoWorkers(R"({"store": 5, "usage": 3, "workers": [{"name": "w", "head": "x", "dirty": "yes", "entry": [1],
            "queue": {"a": 1}, "queuePaused": null, "usage": {"total": "many", "recent": {"total": -4}, "recentMinutes": "ten"}}]})");
        ASSERT_TRUE(list.has_value());
        EXPECT_TRUE(list->store.empty());
        const TodoWorker& worker = list->workers[0];
        EXPECT_TRUE(worker.branch.empty());
        EXPECT_FALSE(worker.dirty);
        EXPECT_TRUE(worker.entryId.empty());
        EXPECT_EQ(worker.queueCount, 0u);
        EXPECT_FALSE(worker.queuePaused);
        EXPECT_FALSE(worker.usage.total.has_value());
        EXPECT_FALSE(worker.usage.recent.has_value());
    }

    TEST(TodoWorkersJsonTest, RowWithoutNameIsDropped) {
        const auto list = ParseTodoWorkers(R"({"workers": [{"k": 1}, {"name": 4}, "text", {"name": ""}, {"name": "kept"}]})");
        ASSERT_TRUE(list.has_value());
        ASSERT_EQ(list->workers.size(), 1u);
        EXPECT_EQ(list->workers[0].name, "kept");
    }

    TEST(TodoWorkersJsonTest, TheListAndTheQueueAreCapped) {
        String rows = R"({"workers": [)";
        for (size_t i = 0; i < kMaxTodoWorkers + 5; ++i) {
            rows += i == 0 ? R"({"name": "w"})" : R"(,{"name": "w"})";
        }
        rows += "]}";
        const auto many = ParseTodoWorkers(rows);
        ASSERT_TRUE(many.has_value());
        EXPECT_EQ(many->workers.size(), kMaxTodoWorkers);

        const auto queue = ParseTodoWorkers(QueueOf(kMaxTodoWorkerQueue + 10));
        ASSERT_TRUE(queue.has_value());
        EXPECT_EQ(queue->workers[0].queue.size(), kMaxTodoWorkerQueue);
        EXPECT_EQ(queue->workers[0].queueCount, kMaxTodoWorkerQueue + 10);
    }

    TEST(TodoWorkersJsonTest, TextsAreCutAtACharacterBoundary) {
        String title(1000, 'a');
        title += "\xC3\xA9";
        const auto list = ParseTodoWorkers(Format(R"({{"workers": [{{"name": "w", "entry": {{"id": "x", "title": "{}"}}}}]}})", title));
        ASSERT_TRUE(list.has_value());
        EXPECT_EQ(list->workers[0].entryTitle.size(), 512u);
    }

    TEST(TodoWorkersJsonTest, LabelsHaveNoControlCharacters) {
        const auto list = ParseTodoWorkers(R"({"workers": [{"name": "w", "entry": {"id": "x", "title": "two\nlines"}, "queue": ["a\tb"]}]})");
        ASSERT_TRUE(list.has_value());
        EXPECT_EQ(list->workers[0].entryTitle, "two lines");
        ASSERT_EQ(list->workers[0].queue.size(), 1u);
        EXPECT_EQ(list->workers[0].queue[0], "a b");
    }

    TEST(TodoWorkersJsonTest, ByteOrderMarkIsSkipped) {
        const auto list = ParseTodoWorkers("\xEF\xBB\xBF{\"workers\": []}");
        ASSERT_TRUE(list.has_value());
        EXPECT_TRUE(list->workers.empty());
    }

    TEST(TodoWorkersJsonTest, UnusableAnswersAreErrorsThatQuoteNothing) {
        const StringView secret = "SECRET-TOKEN-TEXT";
        for (const String& text : {Format("not json {}", secret), Format("[\"{}\"]", secret), Format("{{\"workers\": \"{}\"}}", secret), Format("{{\"x\": \"{}\"}}", secret), String()}) {
            const auto list = ParseTodoWorkers(text);
            ASSERT_FALSE(list.has_value()) << text;
            EXPECT_FALSE(list.error().empty());
            EXPECT_EQ(StringView(list.error()).find(secret), StringView::npos) << list.error();
        }
    }

    TEST(TodoWorkersJsonTest, TokensAreShort) {
        EXPECT_EQ(FormatTodoTokens(0), "0");
        EXPECT_EQ(FormatTodoTokens(950), "950");
        EXPECT_EQ(FormatTodoTokens(999), "999");
        EXPECT_EQ(FormatTodoTokens(1000), "1.0K");
        EXPECT_EQ(FormatTodoTokens(12345), "12.3K");
        EXPECT_EQ(FormatTodoTokens(999'999), "999K");
        EXPECT_EQ(FormatTodoTokens(1'049'999), "1.0M");
        EXPECT_EQ(FormatTodoTokens(1'400'000), "1.4M");
        EXPECT_EQ(FormatTodoTokens(2'100'000'000), "2.1G");
        EXPECT_EQ(FormatTodoTokens(5'000'000'000'000ULL), "5000G");
    }

    TEST(TodoWorkersJsonTest, StateWordsAreTheCliWords) {
        EXPECT_EQ(DescribeTodoWorkerState(TodoWorkerState::Running), "running");
        EXPECT_EQ(DescribeTodoWorkerState(TodoWorkerState::Waiting), "waiting");
        EXPECT_EQ(DescribeTodoWorkerState(TodoWorkerState::Limited), "limited");
        EXPECT_EQ(DescribeTodoWorkerState(TodoWorkerState::Stopped), "stopped");
        EXPECT_EQ(DescribeTodoWorkerState(TodoWorkerState::Idle), "idle");
    }

}  // namespace BECore::Tests
