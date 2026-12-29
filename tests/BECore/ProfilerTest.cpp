#include <BECore/Profiler/Backends/ChromeTraceBackend.h>
#include <BECore/Profiler/Backends/ChromeTraceJson.h>
#include <BECore/Profiler/ProfilerClock.h>
#include <BECore/Profiler/ProfilerSettings.h>
#include <BECore/Profiler/ScopedTrace.h>
#include <Common/Printers.h>
#include <Common/ProfilerTestSupport.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TraceDoc.h>
#include <chrono>
#include <cstdio>
#include <gtest/gtest.h>
#include <thread>

namespace BECore::Tests {

    namespace {

        using Args = Vector<String>;

        constexpr ProfilerBuild kFullBuild{.profiler = true, .tracy = true};
        constexpr ProfilerBuild kChromeOnlyBuild{.profiler = true, .tracy = false};
        constexpr ProfilerBuild kNoProfilerBuild{};

        constexpr ProfileSite kOuterSite{"Outer", "Test", "ProfilerTest.cpp", 1, 0};
        constexpr ProfileSite kInnerSite{"Inner \"quoted\"\\", "Test", "C:\\dir\\ProfilerTest.cpp", 2, 0};

        String Member(JsonView event, const char* key) {
            return StringOf(event, key);
        }

        /// The events of a trace, parsed back (fails the test when the JSON is not valid)
        TraceDoc ParseEvents(const String& trace) {
            return TraceDoc(StringView(trace.c_str(), trace.size()));
        }

        size_t CountPhase(const TraceDoc& events, const char* phase, Optional<int64_t> tid = std::nullopt) {
            size_t count = 0;
            for (const JsonView event : events) {
                if (Member(event, "ph") == phase && (!tid || IntOf(event, "tid") == tid)) {
                    ++count;
                }
            }
            return count;
        }

        /// Every thread's B and E events nest, in the order of their time stamps
        void ExpectBalanced(const TraceDoc& events) {
            Map<int64_t, int> depth;
            Map<int64_t, double> lastTs;
            for (const JsonView event : events) {
                const String phase = Member(event, "ph");
                if (phase != "B" && phase != "E") {
                    continue;
                }
                const int64_t tid = IntOf(event, "tid").value_or(-1);
                const double ts = NumberOf(event, "ts");
                EXPECT_GE(ts, lastTs[tid]);
                lastTs[tid] = ts;
                depth[tid] += phase == "B" ? 1 : -1;
                EXPECT_GE(depth[tid], 0) << "an E without its B on thread " << tid;
            }
            for (const auto& [tid, open] : depth) {
                EXPECT_EQ(open, 0) << "zones left open on thread " << tid;
            }
        }

    }  // namespace

    // ---- Flags ----

    TEST(ProfilerSettingsTest, NoFlagIsNoBackendOrTracyInATracyBuild) {
        const auto plain = ResolveProfilerSettings(Args{"--other"}, kChromeOnlyBuild);
        ASSERT_TRUE(plain.has_value());
        EXPECT_EQ(plain->backend, ProfilerBackendKind::None);
        EXPECT_TRUE(plain->tracePath.empty());

        const auto tracy = ResolveProfilerSettings(Args{}, kFullBuild);
        ASSERT_TRUE(tracy.has_value());
        EXPECT_EQ(tracy->backend, ProfilerBackendKind::Tracy);
    }

    TEST(ProfilerSettingsTest, TraceRecordsChromeAndOverridesTracyDefault) {
        const auto settings = ResolveProfilerSettings(Args{"--trace=out/trace.json"}, kFullBuild);
        ASSERT_TRUE(settings.has_value());
        EXPECT_EQ(settings->backend, ProfilerBackendKind::ChromeTrace);
        EXPECT_EQ(settings->tracePath, "out/trace.json");
    }

    TEST(ProfilerSettingsTest, ProfilerFlagPicksTheBackend) {
        const auto backendOf = [](const Args& args, ProfilerBuild build) {
            const auto settings = ResolveProfilerSettings(args, build);
            EXPECT_TRUE(settings.has_value()) << args.front();
            return settings ? Optional<ProfilerBackendKind>(settings->backend) : std::nullopt;
        };
        EXPECT_EQ(backendOf(Args{"--profiler=chrome"}, kChromeOnlyBuild), ProfilerBackendKind::ChromeTrace);
        EXPECT_EQ(backendOf(Args{"--profiler=none"}, kFullBuild), ProfilerBackendKind::None);
        EXPECT_EQ(backendOf(Args{"--profiler=tracy"}, kFullBuild), ProfilerBackendKind::Tracy);
        EXPECT_EQ(backendOf(Args{"--profiler=chrome", "--trace=t.json"}, kChromeOnlyBuild), ProfilerBackendKind::ChromeTrace);
    }

    TEST(ProfilerSettingsTest, BareEmptyUnknownAndConflictingFlagsAreErrors) {
        for (const Args& args : {Args{"--trace"}, Args{"--trace="}, Args{"--profiler"}, Args{"--profiler="}, Args{"--profiler=perfetto"}, Args{"--trace=t.json", "--profiler=none"},
                                 Args{"--trace=t.json", "--profiler=tracy"}}) {
            const auto settings = ResolveProfilerSettings(args, kFullBuild);
            EXPECT_FALSE(settings.has_value()) << args.front();
            if (!settings) {
                EXPECT_FALSE(settings.error().empty());
            }
        }
    }

    TEST(ProfilerSettingsTest, ABareFlagIsToldTheFormThatTakesItsValue) {
        for (const char* flag : {"--trace", "--profiler"}) {
            const auto settings = ResolveProfilerSettings(Args{flag}, kFullBuild);
            ASSERT_FALSE(settings.has_value()) << flag;
            EXPECT_NE(settings.error().find("{}=<value>"_format(flag)), String::npos) << settings.error().c_str();
        }
    }

    TEST(ProfilerSettingsTest, TracyNotBuiltIsAnError) {
        const auto settings = ResolveProfilerSettings(Args{"--profiler=tracy"}, kChromeOnlyBuild);
        ASSERT_FALSE(settings.has_value());
        EXPECT_NE(settings.error().find("ENGINE_PROFILER_TRACY"), String::npos);
    }

    TEST(ProfilerSettingsTest, AnyFlagWithoutTheProfilerIsAnError) {
        EXPECT_TRUE(ResolveProfilerSettings(Args{"--control"}, kNoProfilerBuild).has_value());
        for (const Args& args : {Args{"--trace=t.json"}, Args{"--profiler=none"}}) {
            const auto settings = ResolveProfilerSettings(args, kNoProfilerBuild);
            ASSERT_FALSE(settings.has_value());
            EXPECT_NE(settings.error().find("ENGINE_PROFILER=ON"), String::npos);
        }
    }

    // ---- The Chrome trace recorder ----

    TEST(ChromeTraceBackendTest, WritesNestedZonesCountersFramesAndThreadNames) {
        ChromeTraceBackend recorder;
        Profiler::SetThreadName("Test main");
        const uint64_t outer = recorder.BeginZone(kOuterSite);
        const uint64_t inner = recorder.BeginZone(kInnerSite);
        recorder.Counter("Score", 2.5);
        recorder.EndZone(inner, kInnerSite, {});
        recorder.EndZone(outer, kOuterSite, {});
        recorder.FrameMark();

        const TraceDoc events = ParseEvents(recorder.WriteJson());
        ExpectBalanced(events);
        ASSERT_EQ(CountPhase(events, "B"), 2u);
        EXPECT_EQ(CountPhase(events, "E"), 2u);
        EXPECT_EQ(CountPhase(events, "C"), 1u);
        EXPECT_EQ(CountPhase(events, "i"), 1u);

        Vector<String> begun;
        for (const JsonView event : events) {
            const String phase = Member(event, "ph");
            if (phase == "B") {
                begun.push_back(Member(event, "name"));
            } else if (phase == "C") {
                EXPECT_EQ(Member(event, "name"), "Score");
                EXPECT_EQ(NumberOf(MemberOf(event, "args"), "value"), 2.5);
            } else if (phase == "M") {
                EXPECT_EQ(Member(MemberOf(event, "args"), "name"), "Test main");
            }
        }
        EXPECT_EQ(begun, (Vector<String>{"Outer", "Inner \"quoted\"\\"}));
        EXPECT_EQ(CountPhase(events, "M"), 1u);
    }

    TEST(ChromeTraceBackendTest, ZonesOpenAtTheDumpAreClosed) {
        ChromeTraceBackend recorder;
        recorder.BeginZone(kOuterSite);
        recorder.BeginZone(kInnerSite);

        const TraceDoc events = ParseEvents(recorder.WriteJson());
        EXPECT_EQ(CountPhase(events, "B"), 2u);
        ExpectBalanced(events);
    }

    TEST(ChromeTraceBackendTest, MarkTraceStartLeavesOutWhatCameBefore) {
        ChromeTraceBackend recorder;
        const uint64_t before = recorder.BeginZone(kOuterSite);
        recorder.FrameMark();
        recorder.MarkTraceStart();
        const uint64_t after = recorder.BeginZone(kInnerSite);
        recorder.EndZone(after, kInnerSite, {});
        recorder.EndZone(before, kOuterSite, {});  // its B is not in the trace: dropped too

        const TraceDoc events = ParseEvents(recorder.WriteJson());
        EXPECT_EQ(CountPhase(events, "B"), 1u);
        EXPECT_EQ(CountPhase(events, "E"), 1u);
        EXPECT_EQ(CountPhase(events, "i"), 0u);
        ExpectBalanced(events);
    }

    TEST(ChromeTraceBackendTest, RecordersUsedInTurnKeepTheirEventsApartAndEveryThreadHasItsBuffer) {
        ChromeTraceBackend first;
        ChromeTraceBackend second;
        const auto zone = [](ChromeTraceBackend& recorder, const ProfileSite& site) { recorder.EndZone(recorder.BeginZone(site), site, {}); };
        zone(first, kOuterSite);
        zone(second, kInnerSite);
        zone(first, kOuterSite);
        std::thread other([&first, &zone] { zone(first, kOuterSite); });
        other.join();

        const TraceDoc events = ParseEvents(first.WriteJson());
        EXPECT_EQ(CountPhase(events, "B"), 3u);
        EXPECT_EQ(CountPhase(events, "B", Profiler::CurrentThreadId()), 2u);
        ExpectBalanced(events);
        EXPECT_EQ(CountPhase(ParseEvents(second.WriteJson()), "B"), 1u);
    }

    TEST(ChromeTraceBackendTest, ThreadsRecordWhileTheTraceIsWritten) {
        constexpr int kThreads = 4;
        constexpr int kZonesPerThread = 1000;
        ChromeTraceBackend recorder;
        std::atomic<int> started{0};
        Vector<std::thread> threads;
        for (int t = 0; t < kThreads; ++t) {
            threads.emplace_back([&recorder, &started] {
                started.fetch_add(1);
                for (int i = 0; i < kZonesPerThread; ++i) {
                    const uint64_t outer = recorder.BeginZone(kOuterSite);
                    const uint64_t inner = recorder.BeginZone(kInnerSite);
                    recorder.EndZone(inner, kInnerSite, {});
                    recorder.EndZone(outer, kOuterSite, {});
                }
            });
        }
        while (started.load() < kThreads) {
            std::this_thread::yield();
        }
        ExpectBalanced(ParseEvents(recorder.WriteJson()));  // in the middle of the run: a balanced prefix of each thread

        for (std::thread& thread : threads) {
            thread.join();
        }
        const TraceDoc events = ParseEvents(recorder.WriteJson());
        ExpectBalanced(events);
        EXPECT_EQ(CountPhase(events, "B"), static_cast<size_t>(kThreads * kZonesPerThread * 2));
        EXPECT_EQ(recorder.GetDroppedCount(), 0u);
    }

    TEST(ChromeTraceBackendTest, AFullThreadBufferDropsTheRest) {
        ChromeTraceBackend recorder;
        constexpr uint32_t kExtra = 10;
        for (uint32_t i = 0; i < ChromeTraceBackend::kMaxEventsPerThread + kExtra; ++i) {
            recorder.FrameMark();
        }
        EXPECT_EQ(recorder.GetDroppedCount(), kExtra);
    }

    TEST(ChromeTraceBackendTest, ANewSessionRecordsOnAThreadWhoseBufferWasFull) {
        ChromeTraceBackend recorder;
        for (uint32_t i = 0; i < ChromeTraceBackend::kMaxEventsPerThread; ++i) {
            recorder.FrameMark();
        }
        recorder.MarkTraceStart();
        // RecordZone first: it asks for room before it records, so it has its own way to see the emptied buffer
        const uint64_t now = ProfilerClock::Now();
        recorder.RecordZone(kOuterSite, now, now);
        recorder.EndZone(recorder.BeginZone(kInnerSite), kInnerSite, {});

        const TraceDoc events = ParseEvents(recorder.WriteJson());
        ExpectBalanced(events);
        EXPECT_EQ(CountPhase(events, "B"), 2u);
        EXPECT_EQ(CountPhase(events, "i"), 0u);
        EXPECT_EQ(recorder.GetDroppedCount(), 0u);
    }

    TEST(ChromeTraceBackendTest, SessionsStartWhileThreadsRecordAndTheTraceStaysBalanced) {
        constexpr int kThreads = 4;
        constexpr int kZonesPerThread = 2000;
        ChromeTraceBackend recorder;
        std::atomic<int> started{0};
        std::atomic<int> finished{0};
        Vector<std::thread> threads;
        for (int t = 0; t < kThreads; ++t) {
            threads.emplace_back([&recorder, &started, &finished] {
                started.fetch_add(1);
                for (int i = 0; i < kZonesPerThread; ++i) {
                    const uint64_t outer = recorder.BeginZone(kOuterSite);
                    recorder.EndZone(recorder.BeginZone(kInnerSite), kInnerSite, {});
                    recorder.EndZone(outer, kOuterSite, {});
                }
                finished.fetch_add(1);
            });
        }
        while (started.load() < kThreads) {
            std::this_thread::yield();
        }
        do {
            recorder.MarkTraceStart();
            ExpectBalanced(ParseEvents(recorder.WriteJson()));
        } while (finished.load() < kThreads);
        for (std::thread& thread : threads) {
            thread.join();
        }

        recorder.MarkTraceStart();
        EXPECT_EQ(CountPhase(ParseEvents(recorder.WriteJson()), "B"), 0u);
    }

    TEST(ChromeTraceBackendTest, WriteFileReportsAnUnwritablePath) {
        ChromeTraceBackend recorder;
        const Path missing = TestTempDirectory("profiler") / "no-such-folder" / "trace.json";
        const String missingPath(missing.View());
        const auto written = recorder.WriteFile(missingPath);
        ASSERT_FALSE(written.has_value());
        EXPECT_NE(written.error().find(missingPath), String::npos);
    }

    namespace {

        /// The trace up to its allocation tables, which count the writes themselves and so differ between two writes of one recorder
        String WithoutAllocTables(const String& trace) {
            const size_t tables = trace.find("\"allocNames\"");
            return tables == String::npos ? trace : trace.substr(0, tables);
        }

    }  // namespace

    TEST(ChromeTraceBackendTest, WriteFileWritesWhatWriteJsonReturnsWhateverTheNumberOfChunks) {
        ChromeTraceBackend recorder;
        Profiler::SetThreadName("Chunk main");
        constexpr int kRounds = 3000;
        for (int i = 0; i < kRounds; ++i) {
            const uint64_t outer = recorder.BeginZone(kOuterSite);
            recorder.Counter("Score", i);
            recorder.EndZone(outer, kOuterSite, {});
            recorder.FrameMark();
        }
        recorder.BeginZone(kInnerSite);  // left open: the closing events come after the last chunk is cut

        const TestTempFolder folder("profiler_chunks");
        const String path = folder.PathOf("trace.json");
        ASSERT_TRUE(recorder.WriteFile(path).has_value());
        const String text = ReadFile(path);
        ASSERT_GT(text.size(), 4 * ChromeTraceBackend::kWriteChunkBytes);
        EXPECT_EQ(WithoutAllocTables(text), WithoutAllocTables(recorder.WriteJson()));
        ExpectBalanced(ParseEvents(text));
    }

    TEST(ChromeTraceBackendTest, AnEmptyRecorderWritesTheSameFileAsItsJson) {
        ChromeTraceBackend recorder;
        const TestTempFolder folder("profiler_empty");
        const String path = folder.PathOf("trace.json");
        ASSERT_TRUE(recorder.WriteFile(path).has_value());
        EXPECT_EQ(WithoutAllocTables(ReadFile(path)), WithoutAllocTables(recorder.WriteJson()));
    }

    TEST(ChromeTraceJsonTest, WriteTextFileWritesTheBytesAndNamesAnUnwritablePath) {
        const TestTempFolder folder("profiler_text");
        // CRLF and a NUL byte: the file holds the bytes as they are
        const String text("one\r\ntwo\n\0three", 15);
        const String path = folder.PathOf("out.json");
        ASSERT_TRUE(WriteTextFile(path, text).has_value());
        EXPECT_EQ(ReadFile(path), text);

        const String missing = folder.PathOf("no-such-folder/out.json");
        const auto refused = WriteTextFile(missing, text);
        ASSERT_FALSE(refused.has_value());
        EXPECT_NE(refused.error().find(missing), String::npos);
    }

    // ---- The macros ----

#if BE_PROFILER

    namespace {

        int Recurse(int depth) {
            BE_PROFILE_SCOPE("Recurse");
            return depth == 0 ? 0 : 1 + Recurse(depth - 1);
        }

        int EarlyReturn(bool early) {
            BE_PROFILE_FUNCTION();
            if (early) {
                return 1;
            }
            BE_PROFILE_SCOPE("Late");
            return 2;
        }

    }  // namespace

    // The exact counts below are of the calling thread: a pool worker may open a zone of its own while a recorder is installed

    TEST(ProfileMacrosTest, ZonesBalanceOnEveryPath) {
        ChromeTraceBackend& recorder = FreshChromeBackend();
        {
            ScopedBackend installed(recorder);
            EXPECT_EQ(EarlyReturn(true), 1);
            EXPECT_EQ(EarlyReturn(false), 2);
            for (int i = 0; i < 3; ++i) {
                BE_PROFILE_SCOPE("Loop");
                if (i == 1) {
                    continue;
                }
            }
            const auto lambda = [] {
                BE_PROFILE_SCOPE("Lambda");
                return 7;
            };
            EXPECT_EQ(lambda(), 7);
            EXPECT_EQ(Recurse(4), 4);
            BE_PROFILE_COUNTER("Value", 3);
            BE_PROFILE_FRAME();
        }
        const TraceDoc events = ParseEvents(recorder.WriteJson());
        ExpectBalanced(events);
        const int64_t self = Profiler::CurrentThreadId();
        // EarlyReturn twice, Late once, three loops, the lambda, five levels of Recurse
        EXPECT_EQ(CountPhase(events, "B", self), 2u + 1u + 3u + 1u + 5u);
        EXPECT_EQ(CountPhase(events, "C", self), 1u);
        EXPECT_EQ(CountPhase(events, "i", self), 1u);
    }

    TEST(ProfileMacrosTest, NothingIsRecordedWithoutABackend) {
        // The recorder was installed and taken away: a macro that still reached it would add to what it holds
        ChromeTraceBackend& recorder = FreshChromeBackend();
        {
            ScopedBackend installed(recorder);
            EXPECT_EQ(EarlyReturn(false), 2);
        }
        const int64_t self = Profiler::CurrentThreadId();
        const size_t recorded = CountPhase(ParseEvents(recorder.WriteJson()), "B", self);
        ASSERT_EQ(recorded, 2u);

        EXPECT_EQ(EarlyReturn(false), 2);
        BE_PROFILE_FRAME();

        const TraceDoc events = ParseEvents(recorder.WriteJson());
        EXPECT_EQ(CountPhase(events, "B", self), recorded);
        EXPECT_EQ(CountPhase(events, "i", self), 0u);
    }

    TEST(ProfileMacrosTest, AZoneEndsOnTheBackendItBeganOn) {
        ChromeTraceBackend& first = FreshChromeBackend();
        ChromeTraceBackend& second = FreshChromeBackend();
        {
            ScopedBackend installed(first);
            BE_PROFILE_SCOPE("Spans the switch");
            Profiler::SetBackend(&second);
        }
        ExpectBalanced(ParseEvents(first.WriteJson()));
        const int64_t self = Profiler::CurrentThreadId();
        EXPECT_EQ(CountPhase(ParseEvents(first.WriteJson()), "E", self), 1u);
        EXPECT_EQ(CountPhase(ParseEvents(second.WriteJson()), "E", self), 0u);
    }

    TEST(ScopedTraceTest, WritesTheZonesOfItsScope) {
        const Path folder(TestTempDirectory("profiler"));
        MakeDirectory(folder);
        const Path file = folder / "trace.json";
        {
            ScopedTrace trace(file.View());
            EXPECT_EQ(EarlyReturn(false), 2);
        }
        EXPECT_EQ(Profiler::GetBackend(), nullptr);
        const String text = ReadFile(file);
        const TraceDoc events = ParseEvents(text);
        // The function and `Late`, and the zone of the write itself, which is open inside its own file
        EXPECT_EQ(CountPhase(events, "B", Profiler::CurrentThreadId()), 3u);
        EXPECT_NE(text.find("\"name\":\"Trace write\""), String::npos);
        ExpectBalanced(events);
        RemoveDirectory(folder);
    }

#else

    TEST(ProfileMacrosTest, CompiledOutMacrosRecordAndEvaluateNothing) {
        ChromeTraceBackend& recorder = FreshChromeBackend();
        Profiler::SetBackend(&recorder);
        int evaluated = 0;
        {
            BE_PROFILE_SCOPE("Off");
            BE_PROFILE_FUNCTION();
            BE_PROFILE_COUNTER("Off", ++evaluated);
            BE_PROFILE_THREAD("Off");
            BE_PROFILE_FRAME();
        }
        Profiler::SetBackend(nullptr);
        EXPECT_EQ(evaluated, 0);
        const TraceDoc events = ParseEvents(recorder.WriteJson());
        EXPECT_EQ(events.size(), 0u);
    }

#endif

    // ---- Cost (run by hand: --gtest_also_run_disabled_tests --gtest_filter='ProfilerCost*') ----

    namespace {

        template <typename TBody>
        double NanosecondsPerCall(int calls, TBody body) {
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < calls; ++i) {
                body();
            }
            const auto elapsed = std::chrono::steady_clock::now() - start;
            return static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()) / calls;
        }

        constexpr int kCostCalls = 500000;

    }  // namespace

    TEST(ProfilerCostTest, DISABLED_ZoneAndClock) {
        ChromeTraceBackend& recorder = FreshChromeBackend();
        const double steady = NanosecondsPerCall(kCostCalls, [] { static_cast<void>(std::chrono::steady_clock::now()); });
        const double clock = NanosecondsPerCall(kCostCalls, [] { static_cast<void>(ProfilerClock::Now()); });
        const double zoneNone = NanosecondsPerCall(kCostCalls, [] { const ProfileZone zone(kOuterSite); });
        Profiler::SetBackend(&recorder);
        const double zoneChrome = NanosecondsPerCall(kCostCalls / 4, [] { const ProfileZone zone(kOuterSite); });
        Profiler::SetBackend(nullptr);
        Profiler::SetRingEnabled(true);
        const double zoneRing = NanosecondsPerCall(kCostCalls / 4, [] { const ProfileZone zone(kOuterSite); });
        Profiler::SetRingEnabled(false);
        std::printf("steady_clock::now %.1f ns, ProfilerClock::Now %.1f ns, zone without backend %.1f ns, zone into the Chrome trace %.1f ns, zone into the ring %.1f ns\n", steady, clock, zoneNone,
                    zoneChrome, zoneRing);
    }

}  // namespace BECore::Tests
