// The profile of script time (LuauHost): which functions the VM's safepoints charge, and the calls counted per script file and hook.
// Asserted by samples and calls, never by time.

#include <BECore/Profiler/Backends/ChromeTraceBackend.h>
#include <BECore/Profiler/Profiler.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Events/InputEvents.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptProfiler.h>
#include <LuauHost/ScriptSystem.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ScriptTestData;

    namespace {

        constexpr StringView kChunk = "assets/scripts/load.luau";
        /// Loop turns of a hot function: each is a safepoint
        constexpr uint64_t kTurns = 1000;

        class ScriptProfileTest : public ::testing::Test {
        protected:
            ScriptProfileTest() {
                _roots.Register("shop", ControlRoot{[this] { return TypedRef::Of(_shop); }, false});
            }

            void SetUp() override {
                ScriptProfiler::GetInstance().Reset();
                ScriptProfiler::GetInstance().SetEnabled(true);
            }

            void TearDown() override {
                ScriptProfiler::GetInstance().SetEnabled(false);
                ScriptProfiler::GetInstance().Reset();
            }

            /// An instance of the class of @p source, whose class is `T`
            static LuauRef Instance(LuauVm& vm, StringView source) {
                auto loaded = vm.LoadClass(kChunk, source);
                if (!loaded) {
                    ADD_FAILURE() << loaded.error().c_str();
                    return {};
                }
                auto made = vm.NewInstance(*loaded);
                if (!made) {
                    ADD_FAILURE() << made.error().c_str();
                    return {};
                }
                return std::move(*made);
            }

            static void Call(LuauVm& vm, const LuauRef& object, StringView method) {
                const auto result = vm.CallMethod(object, method);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            /// The row of the function @p name of the chunk; empty when it has none
            static Optional<ScriptFunctionProfile> Row(StringView name) {
                for (const ScriptFunctionProfile& row : ScriptProfiler::GetInstance().GetFunctions()) {
                    if (StringView(row.name) == name && StringView(row.path) == kChunk) {
                        return row;
                    }
                }
                return std::nullopt;
            }

            static uint64_t Samples(StringView name) {
                const Optional<ScriptFunctionProfile> row = Row(name);
                return row ? row->samples : 0;
            }

            ScriptWorkshop _shop;
            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

        constexpr StringView kHotAndCold = R"(local T = {}
            local function hot() local n = 0; for i = 1, 1000 do n += i end; return n end
            local function cold() return 1 end
            function T:update() cold(); hot() end
            return T)";

        /// Every hook the component calls, each leaving a note
        constexpr StringView kAllHooks = R"(
function S:start() self:note("start"); self:on("ActionEvent", function(self) self:note("ActionEvent") end) end
function S:update() self:note("update") end
function S:fixedUpdate() self:note("fixedUpdate") end
function S:stop() self:note("stop") end
function S:save() self:note("save"); return {} end
function S:restore() self:note("restore") end)";

        class ScriptProfileHookTest : public ScriptSceneTest {
        protected:
            ScriptProfileHookTest() : ScriptSceneTest("script_profile") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                ScriptProfiler::GetInstance().Reset();
                ScriptProfiler::GetInstance().SetEnabled(true);
            }

            void TearDown() override {
                ScriptProfiler::GetInstance().SetEnabled(false);
                ScriptProfiler::GetInstance().Reset();
                ScriptSceneTest::TearDown();
            }

            uint64_t Calls(const char* script, StringView hook) {
                const String path = VirtualPath(script);
                uint64_t calls = 0;
                for (const auto& row : ScriptProfiler::GetInstance().GetHooks()) {
                    if (row->path.ToStringView() == StringView(path) && row->hook.ToStringView() == hook) {
                        calls += row->calls;
                        EXPECT_LE(row->maxTicks, row->totalTicks);
                    }
                }
                return calls;
            }

            size_t Rows(const char* script) {
                const String path = VirtualPath(script);
                size_t rows = 0;
                for (const auto& row : ScriptProfiler::GetInstance().GetHooks()) {
                    rows += row->path.ToStringView() == StringView(path) ? 1 : 0;
                }
                return rows;
            }

            /// How often the script noted @p hook since the notes were last taken
            uint64_t Noted(StringView hook) {
                uint64_t count = 0;
                for (const String& note : Log().notes) {
                    count += StringView(note) == hook ? 1 : 0;
                }
                return count;
            }

            ScriptRuntime& Runtime() {
                return Require(Script("Actor").TryGetScene()).GetOrMakeSystem<ScriptSystem>().GetRuntime();
            }
        };

    }  // namespace

    TEST_F(ScriptProfileTest, AHotFunctionIsToldFromAColdOneByItsSamples) {
        {
            LuauVm vm(_host);
            const LuauRef self = Instance(vm, kHotAndCold);
            Call(vm, self, "update");
        }

        // The rows outlive the VM whose texts they were read from
        const Optional<ScriptFunctionProfile> hot = Row("hot");
        ASSERT_TRUE(hot.has_value());
        EXPECT_EQ(hot->line, 2);
        EXPECT_GE(hot->samples, kTurns);
        const Optional<ScriptFunctionProfile> cold = Row("cold");
        ASSERT_TRUE(cold.has_value());
        EXPECT_EQ(cold->line, 3);
        EXPECT_EQ(cold->samples, 1u);
        EXPECT_LT(Samples("update"), kTurns) << "what a function calls is not its own";
    }

    TEST_F(ScriptProfileTest, AMethodCalledThroughSelfIsARowOfItsOwn) {
        const LuauRef self = Instance(_vm, R"(local T = {}
            function T:step() local n = 0; for i = 1, 1000 do n += i end end
            function T:update() self:step() end
            return T)");
        Call(_vm, self, "update");

        EXPECT_GE(Samples("step"), kTurns);
        EXPECT_GT(Samples("update"), 0u);
        EXPECT_LT(Samples("update"), kTurns);
    }

    TEST_F(ScriptProfileTest, AReentrantCallAndACoroutineAreCharged) {
        const LuauRef self = Instance(_vm, R"(local T = {}
            function T:inner() local n = 0; for i = 1, 1000 do n += i end end
            function T:outer() bagi.root("shop").tool:Wrap("x"); self:after() end
            function T:after() end
            function T:spawn()
                local run = coroutine.wrap(function() local function body() local n = 0; for i = 1, 1000 do n += i end end; body() end)
                run()
            end
            return T)");
        struct Reentry {
            LuauVm* vm;
            const LuauRef* self;
        } reentry{&_vm, &self};
        _shop.tool.context = &reentry;
        _shop.tool.inner = [](void* context) {
            const Reentry& again = *static_cast<const Reentry*>(context);
            Call(*again.vm, *again.self, "inner");
        };

        Call(_vm, self, "outer");
        Call(_vm, self, "spawn");

        EXPECT_GE(Samples("inner"), kTurns);
        EXPECT_GT(Samples("outer"), 0u);
        EXPECT_GT(Samples("after"), 0u) << "the caller goes on being charged after the call back into the VM";
        EXPECT_GE(Samples("body"), kTurns);
    }

    TEST_F(ScriptProfileTest, AReloadedChunkKeepsItsRows) {
        const LuauRef first = Instance(_vm, kHotAndCold);
        Call(_vm, first, "update");
        const size_t rows = ScriptProfiler::GetInstance().GetFunctions().size();
        const uint64_t samples = Samples("hot");
        ASSERT_GT(samples, 0u);

        const LuauRef second = Instance(_vm, kHotAndCold);
        Call(_vm, second, "update");

        EXPECT_EQ(ScriptProfiler::GetInstance().GetFunctions().size(), rows);
        EXPECT_EQ(Samples("hot"), 2 * samples);
    }

    TEST_F(ScriptProfileTest, NothingIsRecordedWhileOff) {
        ScriptProfiler::GetInstance().SetEnabled(false);
        const LuauRef self = Instance(_vm, kHotAndCold);
        Call(_vm, self, "update");
        EXPECT_TRUE(ScriptProfiler::GetInstance().GetFunctions().empty());

        ScriptProfiler::GetInstance().SetEnabled(true);
        Call(_vm, self, "update");
        const uint64_t samples = Samples("hot");
        ASSERT_GT(samples, 0u);

        // The VM keeps its interrupt for the budgets, which must record nothing now
        ScriptProfiler::GetInstance().SetEnabled(false);
        Call(_vm, self, "update");
        EXPECT_EQ(Samples("hot"), samples);
    }

    TEST_F(ScriptProfileHookTest, EachHookAndHandlerIsCountedPerFile) {
        WriteScript("hooks.luau", kAllHooks);
        Load(ScriptNode("Actor", "hooks.luau"));
        Frame();
        Frame();
        InputEvents::ActionEvent::Emit("Poke"_intern);
        Script("Actor").OnPropertyWritten("script");

        ASSERT_EQ(Script("Actor")._error, "");
        for (const StringView hook : {"start", "update", "fixedUpdate", "stop", "ActionEvent"}) {
            EXPECT_GT(Noted(hook), 0u) << String(hook).c_str();
            EXPECT_EQ(Calls("hooks.luau", hook), Noted(hook)) << String(hook).c_str();
        }
    }

    TEST_F(ScriptProfileHookTest, AReloadKeepsOneRowPerFileAndHook) {
        WriteScript("swap.luau", kAllHooks);
        Load(ScriptNode("Actor", "swap.luau"));
        Frame();
        const IntrusivePtr<ScriptClass> scriptClass = Runtime().GetClass(VirtualPath("swap.luau"));
        WriteScript("swap.luau", Format("{}\n-- changed", kAllHooks));
        ASSERT_EQ(Runtime().Reload(*scriptClass), ScriptReadResult::Swapped);
        Frame();
        // Written again, the component drops the class; the next one of the path counts into the same rows
        Script("Actor").OnPropertyWritten("script");
        Frame();

        ASSERT_EQ(Script("Actor")._error, "");
        for (const StringView hook : {"start", "update", "fixedUpdate", "stop", "save", "restore"}) {
            EXPECT_EQ(Calls("swap.luau", hook), Noted(hook)) << String(hook).c_str();
        }
        EXPECT_EQ(Calls("swap.luau", "start"), 3u);
        EXPECT_EQ(Rows("swap.luau"), 6u);
    }

    TEST_F(ScriptProfileHookTest, ASteadyFrameWithProfilingOnAllocatesNothing) {
        WriteScript("steady.luau", R"(
function S:start() self:on("ActionEvent", function(self) end) end
function S:update(dt) local t = self:component("TransformComponent"); t.x = t.x + dt end)");
        Load(ScriptNode("Actor", "steady.luau"));
        const PoolString action = "Poke"_intern;
        for (int i = 0; i < 4; ++i) {
            InputEvents::ActionEvent::Emit(action);
            Frame();
        }
        ASSERT_EQ(Script("Actor")._error, "");

        ExpectNoAllocations([this, action] {
            for (int i = 0; i < 16; ++i) {
                InputEvents::ActionEvent::Emit(action);
                Frame();
            }
        });
    }

#if BE_PROFILER
    TEST_F(ScriptProfileHookTest, ATraceHoldsAZoneNamedAfterTheScriptAndHook) {
        WriteScript("zone.luau", "function S:update() end");
        Load(ScriptNode("Actor", "zone.luau"));
        // Static: a pool thread may still hold a backend that was installed
        static ChromeTraceBackend recorder;
        Profiler::SetBackend(&recorder);
        Frame();
        Profiler::SetBackend(nullptr);

        const String trace = recorder.WriteJson();
        EXPECT_TRUE(Has(trace, Format("\"{}:update\"", VirtualPath("zone.luau")))) << trace.c_str();
    }
#endif

}  // namespace BECore::Tests
