// The profile of script time (LuauHost): which functions the VM's safepoints charge. Asserted by samples, never by time.

#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptProfiler.h>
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

        // The VM that had the interrupt loses it at its next entry
        ScriptProfiler::GetInstance().SetEnabled(false);
        Call(_vm, self, "update");
        EXPECT_EQ(Samples("hot"), samples);
    }

}  // namespace BECore::Tests
