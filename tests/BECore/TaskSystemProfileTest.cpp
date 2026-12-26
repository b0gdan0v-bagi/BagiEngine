#include <BECore/Profiler/Backends/ChromeTraceBackend.h>
#include <BECore/Profiler/IProfilerBackend.h>
#include <Common/EngineEnvironment.h>
#include <Common/ProfilerTestSupport.h>
#include <Common/Require.h>
#include <Common/TraceDoc.h>
#include <Common/Wait.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/Task.h>
#include <TaskSystem/TaskHandle.h>
#include <TaskSystem/TaskLabel.h>
#include <TaskSystem/TaskManager.h>
#include <TaskSystem/ThreadPool.h>
#include <chrono>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        Task<void> NothingTask() {
            co_return;
        }

        Task<void> HoppingTask() {
            co_await SwitchToBackground(TaskPriority::Normal, BE_TASK_LABEL("Hop label"));
            co_return;
        }

    }  // namespace

    /// The tests that go through the real TaskManager need the engine core services
    class TaskLabelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    using TaskManagerProfileTest = TaskLabelTest;

#if BE_PROFILER

    TEST(ThreadPoolProfileTest, EveryWorkerHasABusyGraphAndThePoolSendsItsLoad) {
        RecordingBackend& backend = FreshBackend();
        ScopedBackend installed(backend);
        ThreadPool pool(2);

        std::atomic<bool> release{false};
        std::atomic<bool> running{false};
        pool.Submit([&] {
            running.store(true);
            while (!release.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        ASSERT_TRUE(WaitUntil([&] { return running.load(); }));

        EXPECT_EQ(pool.GetBusyWorkerCount(), 1u);
        // The busy graphs are reported by the workers on every change, the queues are sampled
        ASSERT_TRUE(backend.HasCounter("Pool: busy workers"));
        EXPECT_EQ(Back(backend.Values("Pool: busy workers")), 1.0);
        pool.SampleProfilerCounters();
        EXPECT_EQ(Back(backend.Values("Pool: pending jobs")), 0.0);
        EXPECT_TRUE(backend.HasCounter("Pool: steals"));

        // Both workers started, so both have a graph; exactly one of them is at 1 while the job runs
        ASSERT_TRUE(WaitUntil([&] { return backend.HasCounter("Worker 0: busy") && backend.HasCounter("Worker 1: busy"); }));
        const double lastOfFirst = Back(backend.Values("Worker 0: busy"));
        const double lastOfSecond = Back(backend.Values("Worker 1: busy"));
        EXPECT_EQ(lastOfFirst + lastOfSecond, 1.0);

        release.store(true);
        ASSERT_TRUE(WaitUntil([&] { return pool.GetBusyWorkerCount() == 0; }));
        pool.Shutdown();
        EXPECT_EQ(Back(backend.Values("Pool: busy workers")), 0.0);

        // The graph of the worker that ran the job went 0 (start), 1 (the job), 0 (done)
        const Vector<double> values = backend.Values(lastOfFirst == 1.0 ? "Worker 0: busy" : "Worker 1: busy");
        ASSERT_GE(values.size(), 3u);
        EXPECT_EQ(values.front(), 0.0);
        EXPECT_EQ(values[values.size() - 2], 1.0);
        EXPECT_EQ(Back(values), 0.0);
    }

    TEST(ThreadPoolProfileTest, AWorkerThatWaitsRecordsAnIdleZone) {
        RecordingBackend& backend = FreshBackend();
        ScopedBackend installed(backend);
        ThreadPool pool(2);

        EXPECT_TRUE(WaitUntil([&] { return backend.HasZone("Idle"); }));
        pool.Shutdown();
    }

    TEST(ThreadPoolProfileTest, AJobRunsInsideATaskZone) {
        RecordingBackend& backend = FreshBackend();
        ScopedBackend installed(backend);
        ThreadPool pool(2);

        std::atomic<bool> done{false};
        pool.Submit([&] { done.store(true); });
        ASSERT_TRUE(WaitUntil([&] { return done.load(); }));
        pool.Shutdown();

        EXPECT_TRUE(backend.HasZone("Task"));
    }

    TEST(ThreadPoolProfileTest, WorkersAreNamedAndOrderedInTheChromeTrace) {
        // The process's recorder, which is never destroyed (workers of the TaskManager's pool may still end a zone on it)
        ChromeTraceBackend& recorder = Profiler::GetChromeTrace();
        recorder.MarkTraceStart();
        ScopedBackend installed(recorder);
        std::atomic<uint32_t> lastThreadId{0};
        {
            ThreadPool pool(2);
            std::atomic<int> ran{0};
            const auto work = [&] {
                const uint32_t id = Profiler::CurrentThreadId();
                for (uint32_t last = lastThreadId.load(); last < id && !lastThreadId.compare_exchange_weak(last, id);) {
                }
                ran.fetch_add(1);
            };
            pool.SubmitToThread(0, work);
            pool.SubmitToThread(1, work);
            ASSERT_TRUE(WaitUntil([&] { return ran.load() == 2; }));
            pool.Shutdown();
        }
        if (lastThreadId.load() >= Profiler::kMaxThreads) {
            GTEST_SKIP() << "the profiler names the first " << Profiler::kMaxThreads << " threads of a process, and the cases before this one started more (a run without shards)";
        }

        const String written = recorder.WriteJson();
        const TraceDoc trace{StringView(written.c_str(), written.size())};
        ASSERT_TRUE(trace.Events().IsArray());

        Vector<Pair<String, int64_t>> names;         // thread name, tid
        Vector<Pair<int64_t, int64_t>> sortIndexes;  // tid, sort index
        Vector<String> counters;
        for (const JsonView event : trace) {
            if (!MemberOf(event, "name").IsString() || !MemberOf(event, "ph").IsString()) {
                continue;
            }
            const String name = StringOf(event, "name");
            const String phase = StringOf(event, "ph");
            if (phase == "C") {
                counters.push_back(name);
            }
            const JsonView args = MemberOf(event, "args");
            if (!args.IsObject()) {
                continue;
            }
            if (name == "thread_name") {
                names.emplace_back(StringOf(args, "name"), IntOf(event, "tid").value_or(-1));
            } else if (name == "thread_sort_index") {
                sortIndexes.emplace_back(IntOf(event, "tid").value_or(-1), IntOf(args, "sort_index").value_or(-1));
            }
        }

        for (const auto& [workerName, expectedIndex] : {Pair<const char*, int64_t>{"Worker 0", 100}, {"Worker 1", 101}}) {
            int64_t tid = -1;
            for (const auto& [name, id] : names) {
                if (name == workerName) {
                    tid = id;
                }
            }
            ASSERT_GE(tid, 0) << workerName;
            int64_t sortIndex = -1;
            for (const auto& [id, index] : sortIndexes) {
                if (id == tid) {
                    sortIndex = index;
                }
            }
            EXPECT_EQ(sortIndex, expectedIndex) << workerName;
        }
        EXPECT_NE(std::find(counters.begin(), counters.end(), "Worker 0: busy"), counters.end());
        EXPECT_NE(std::find(counters.begin(), counters.end(), "Worker 1: busy"), counters.end());
    }

    TEST_F(TaskLabelTest, ARunLabelNamesTheFirstSliceOfATask) {
        RecordingBackend& backend = FreshBackend();
        ScopedBackend installed(backend);

        auto handle = TaskManager::GetInstance().Run(NothingTask(), TaskPriority::Normal, ThreadType::Background, BE_TASK_LABEL("Run label"));
        handle->Wait();

        EXPECT_TRUE(backend.HasZone("Run label"));
    }

    TEST_F(TaskLabelTest, ASwitchToBackgroundLabelNamesTheSliceAfterIt) {
        RecordingBackend& backend = FreshBackend();
        ScopedBackend installed(backend);

        auto handle = TaskManager::GetInstance().Run(HoppingTask());
        handle->Wait();

        EXPECT_TRUE(backend.HasZone("Hop label"));
    }

    TEST_F(TaskLabelTest, ATaskWithoutALabelAddsNoZone) {
        RecordingBackend& backend = FreshBackend();
        ScopedBackend installed(backend);

        auto handle = TaskManager::GetInstance().Run(NothingTask());
        handle->Wait();

        EXPECT_FALSE(backend.HasZone("Run label"));
        EXPECT_FALSE(backend.HasZone("Hop label"));
    }

    TEST_F(TaskManagerProfileTest, TheQueuesAreGraphs) {
        RecordingBackend& backend = FreshBackend();
        ScopedBackend installed(backend);

        TaskManager::GetInstance().SampleProfilerCounters();

        EXPECT_TRUE(backend.HasCounter("Main thread queue: pending"));
        EXPECT_TRUE(backend.HasCounter("Delayed tasks: pending"));
#if BE_SINGLE_THREAD
        EXPECT_TRUE(backend.HasCounter("Cooperative queue: pending"));
        EXPECT_FALSE(backend.HasCounter("Pool: pending jobs"));
#else
        EXPECT_TRUE(backend.HasCounter("Pool: pending jobs"));
        EXPECT_TRUE(backend.HasCounter("Pool: steals"));
        EXPECT_FALSE(backend.HasCounter("Cooperative queue: pending"));
#endif
    }

    TEST_F(TaskManagerProfileTest, NothingIsSampledWithoutABackend) {
        Profiler::SetBackend(nullptr);
        TaskManager::GetInstance().SampleProfilerCounters();  // has nobody to tell

        RecordingBackend& backend = FreshBackend();
        ScopedBackend installed(backend);
        EXPECT_FALSE(backend.HasCounter("Main thread queue: pending")) << "a sample without a backend is not kept for the next one";
    }

#else

    TEST_F(TaskLabelTest, WithoutTheProfilerALabelIsEmptyAndTheTaskStillRuns) {
        const TaskLabel label = BE_TASK_LABEL("Unused");
        EXPECT_EQ(label.site, nullptr);

        auto handle = TaskManager::GetInstance().Run(NothingTask(), TaskPriority::Normal, ThreadType::Background, label);
        handle->Wait();
        EXPECT_EQ(handle->GetStatus(), TaskStatus::Completed);
    }

    TEST(ThreadPoolProfileTest, WithoutTheProfilerTheBusyCountStillWorks) {
        ThreadPool pool(2);
        EXPECT_EQ(pool.GetBusyWorkerCount(), 0u);
        pool.SampleProfilerCounters();  // nothing to tell, nothing happens
        pool.Shutdown();
    }

#endif

}  // namespace BECore::Tests
