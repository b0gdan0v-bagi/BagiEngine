// Disabled benchmark of the ways to a reflected object (`.claude/rules/perf-project.md`): a property read, a write and a method call on one object, through a
// Luau script, through `IScriptHost` by id and through the control API. A line per way and operation, every number per operation; `allocs` and `bytes` are the
// engine's, without what the VM asked of the heap (`vmAllocs`), and `vmBytes` is the growth of the VM's objects with its collector stopped.

#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <LuauHost/LuauVm.h>
#include <chrono>
#include <gtest/gtest.h>
#include <iostream>

namespace BECore::Tests {

    using namespace ScriptTestData;

    namespace {

        constexpr int kOperations = 10000;
        constexpr int kTimedRounds = 20;
        constexpr int64_t kRequestId = 1;
        constexpr int32_t kWritten = 5;

        struct BenchCost {
            double ns = 0.0;
            double allocs = 0.0;
            double bytes = 0.0;
            double vmAllocs = 0.0;
            double vmBytes = 0.0;
        };

        double PerOperation(uint64_t total) {
            return static_cast<double>(total) / kOperations;
        }

        /// @p round does `kOperations` operations; @p vm is the VM it runs in, if it runs in one
        template <typename TRound>
        BenchCost MeasureRounds(TRound&& round, LuauVm* vm = nullptr) {
            round();  // the first round resolves paths and sizes every buffer the next ones reuse

            // The fastest round: what another process takes from the machine only makes a round slower
            double fastest = std::numeric_limits<double>::max();
            for (int i = 0; i < kTimedRounds; ++i) {
                const auto start = std::chrono::steady_clock::now();
                round();
                fastest = std::min(fastest, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count());
            }

            LuauMemoryStats before;
            if (vm != nullptr) {
                vm->CollectGarbage();
                vm->SetGarbageCollection(false);
                before = vm->GetMemoryStats();
            }
            const AllocCount counted = CountAllocations(round);
            LuauMemoryStats after;
            if (vm != nullptr) {
                after = vm->GetMemoryStats();
                vm->SetGarbageCollection(true);
            }

            BenchCost cost;
            cost.ns = fastest / kOperations;
            const uint64_t vmAllocs = after.allocations - before.allocations;
            const uint64_t vmAllocatedBytes = after.allocatedBytes - before.allocatedBytes;
            // Without the tracker the engine counts nothing, while the VM counts its own
            cost.allocs = AllocTracker::kEnabled ? PerOperation(counted.count - vmAllocs) : 0.0;
            cost.bytes = AllocTracker::kEnabled ? PerOperation(counted.bytes - vmAllocatedBytes) : 0.0;
            cost.vmAllocs = PerOperation(vmAllocs);
            cost.vmBytes = PerOperation(after.heapBytes - before.heapBytes);
            return cost;
        }

        void Print(const char* way, const char* operation, const BenchCost& cost) {
            std::cout << Format("ScriptBench path={} op={} ns={:.1f} allocs={:.2f} bytes={:.1f} vmAllocs={:.2f} vmBytes={:.1f}", way, operation, cost.ns, cost.allocs, cost.bytes, cost.vmAllocs,
                                cost.vmBytes)
                             .c_str()
                      << std::endl;
        }

        /// A round of a script: the global function @p function, which loops `kOperations` times
        BenchCost MeasureScript(LuauVm& vm, StringView function) {
            return MeasureRounds(
                [&] {
                    const auto ran = vm.CallGlobal(function);
                    EXPECT_TRUE(ran.has_value()) << ran.error().c_str();
                },
                &vm);
        }

        /// A round of the control API: the request is posted and drained `kOperations` times
        BenchCost MeasureRequest(ControlService& service, StringView method, StringView paramsText) {
            const String request = MakeRequestText(kRequestId, method, paramsText);
            String reply;
            service.Post(request, [&reply](const String& text) { reply = text; });
            service.Drain();
            EXPECT_NE(reply.find("\"ok\":true"), String::npos) << reply.c_str();

            size_t replyBytes = 0;
            return MeasureRounds([&] {
                for (int i = 0; i < kOperations; ++i) {
                    service.Post(request, [&replyBytes](const String& text) { replyBytes = text.size(); });
                    service.Drain();
                }
            });
        }

    }  // namespace

    /// Run by hand: `BagiEngineTests --gtest_also_run_disabled_tests --gtest_filter=ScriptBenchTest.DISABLED_*`; the counts of the engine need macos-profile
    TEST(ScriptBenchTest, DISABLED_ThreeWaysToAnObject) {
        EngineEnvironment::EnsureCoreServices();
        ScriptTool tool;
        ControlService service;
        RegisterReflectionControl(service);
        service.Roots().Register("tool", ControlRoot{[&tool] { return TypedRef::Of(tool); }});

        ScriptHost host{service.Roots()};
        LuauVm vm{host};
        const auto loaded = vm.Run("bench", Format(R"(
            local tool = bagi.root("tool")
            function read() for i = 1, {0} do local value = tool.calls end end
            function write() for i = 1, {0} do tool.calls = i end end
            function call() for i = 1, {0} do tool:Add(1, 2) end end
        )",
                                                   kOperations));
        ASSERT_TRUE(loaded.has_value()) << loaded.error().c_str();

        Print("luau", "read", MeasureScript(vm, "read"));
        Print("luau", "write", MeasureScript(vm, "write"));
        EXPECT_EQ(tool.calls, kOperations);
        Print("luau", "call", MeasureScript(vm, "call"));

        const auto handle = host.Root("tool");
        ASSERT_TRUE(handle.has_value());
        const auto type = host.TypeOf(*handle);
        ASSERT_TRUE(type.has_value());
        const auto property = host.ResolveProperty(**type, "calls");
        ASSERT_TRUE(property.has_value());
        const ScriptValue arguments[] = {ScriptValue(int64_t{1}), ScriptValue(int64_t{2})};

        int failures = 0;
        Print("host", "read", MeasureRounds([&] {
                  for (int i = 0; i < kOperations; ++i) {
                      failures += host.Get(*handle, *property).has_value() ? 0 : 1;
                  }
              }));
        Print("host", "write", MeasureRounds([&] {
                  for (int i = 0; i < kOperations; ++i) {
                      failures += host.Set(*handle, *property, ScriptValue(int64_t{kWritten})).has_value() ? 0 : 1;
                  }
              }));
        EXPECT_EQ(tool.calls, kWritten);
        Print("host", "call", MeasureRounds([&] {
                  for (int i = 0; i < kOperations; ++i) {
                      failures += host.Call(*handle, "Add", Span<const ScriptValue>(arguments)).has_value() ? 0 : 1;
                  }
              }));
        EXPECT_EQ(failures, 0);

        Print("control", "read", MeasureRequest(service, "get_property", R"({"root":"tool","path":"calls"})"));
        Print("control", "write", MeasureRequest(service, "set_property", R"({"root":"tool","path":"calls","value":5})"));
        EXPECT_EQ(tool.calls, kWritten);
        Print("control", "call", MeasureRequest(service, "call_method", R"({"root":"tool","method":"Add","arguments":{"first":1,"second":2}})"));
        service.Shutdown();
    }

}  // namespace BECore::Tests
