// Script classes on the Luau binding (LuauHost): a chunk gives a class, C++ makes instances and calls their methods, errors come back with
// chunk, line and stack, and the VM may be entered again while a script of it runs.

#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/Wait.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>
#include <lua.h>

namespace BECore::Tests {

    using namespace ScriptTestData;

    namespace {

        bool Has(const String& text, StringView part) {
            return StringView(text.data(), text.size()).find(part) != StringView::npos;
        }

        bool Starts(const String& text, StringView part) {
            return StringView(text.data(), text.size()).substr(0, part.size()) == part;
        }

        class LuauScriptTest : public ::testing::Test {
        protected:
            LuauScriptTest() {
                _roots.Register("shop", ControlRoot{[this] { return TypedRef::Of(_shop); }, false});
            }

            LuauRef Class(StringView source) {
                auto loaded = _vm.LoadClass("script", source);
                if (!loaded) {
                    ADD_FAILURE() << loaded.error().c_str();
                    return {};
                }
                return std::move(*loaded);
            }

            LuauRef Instance(const LuauRef& scriptClass) {
                auto made = _vm.NewInstance(scriptClass);
                if (!made) {
                    ADD_FAILURE() << made.error().c_str();
                    return {};
                }
                return std::move(*made);
            }

            void Call(const LuauRef& object, StringView method) {
                const auto result = _vm.CallMethod(object, method);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            /// The message of a call that must fail
            String Failure(const LuauRef& object, StringView method) {
                const auto result = _vm.CallMethod(object, method);
                if (result.has_value()) {
                    ADD_FAILURE() << String(method).c_str() << " ran";
                    return {};
                }
                return result.error();
            }

            String LoadFailure(StringView source) {
                const auto loaded = _vm.LoadClass("script", source);
                if (loaded.has_value()) {
                    ADD_FAILURE() << "the chunk loaded";
                    return {};
                }
                return loaded.error();
            }

            /// Makes `shop.tool:Wrap(text)` of a script run @p inner before it returns
            void OnWrap(MoveOnlyFunction<void()> inner) {
                _inner = std::move(inner);
                _shop.tool.context = this;
                _shop.tool.inner = [](void* context) { static_cast<LuauScriptTest*>(context)->_inner(); };
            }

            ScriptWorkshop _shop;
            ControlRoots _roots;
            ScriptHost _host{_roots};
            MoveOnlyFunction<void()> _inner;
            LuauVm _vm{_host};
        };

    }  // namespace

    TEST_F(LuauScriptTest, AChunkThatGivesNoClassIsAnErrorWithItsPlace) {
        const String number = LoadFailure("return 5");
        EXPECT_TRUE(Starts(number, "script: ") && Has(number, "number")) << number.c_str();
        const String nothing = LoadFailure("local a = 1");
        EXPECT_TRUE(Starts(nothing, "script: ")) << nothing.c_str();
        const String syntax = LoadFailure("local T = {}\nfunction T:start(");
        EXPECT_TRUE(Starts(syntax, "script:2: ")) << syntax.c_str();
        const String run = LoadFailure("local T = {}\nT.x = nil + 1\nreturn T");
        EXPECT_TRUE(Starts(run, "script:2: ")) << run.c_str();
    }

    TEST_F(LuauScriptTest, ARunErrorNamesTheChunkAndTheLineAndCarriesTheStack) {
        const LuauRef scriptClass = Class(R"(local T = {}
            local function deep() error("boom") end
            function T:plain()
                deep()
            end
            function T:table() error({}) end
            function T:nothing() error() end
            function T:bare() error("bare", 0) end
            function T:refused() bagi.root("nowhere") end
            function T:yields() coroutine.yield() end
            return T)");
        const LuauRef self = Instance(scriptClass);

        const String plain = Failure(self, "plain");
        EXPECT_TRUE(Starts(plain, "script:2: boom\n")) << plain.c_str();
        EXPECT_TRUE(Has(plain, "script:4")) << "the caller is in the stack: " << plain.c_str();
        // A value that is no string, and one with no position, get the line that raised them
        const String table = Failure(self, "table");
        EXPECT_TRUE(Starts(table, "script:6: ") && Has(table, "table")) << table.c_str();
        const String nothing = Failure(self, "nothing");
        EXPECT_TRUE(Starts(nothing, "script:7: ") && Has(nothing, "nil")) << nothing.c_str();
        const String bare = Failure(self, "bare");
        EXPECT_TRUE(Starts(bare, "script:8: bare")) << bare.c_str();
        const String refused = Failure(self, "refused");
        EXPECT_TRUE(Starts(refused, "script:9: unknown_root: ")) << refused.c_str();
        const String yields = Failure(self, "yields");
        EXPECT_TRUE(Has(yields, "yield")) << yields.c_str();
    }

    TEST_F(LuauScriptTest, InstancesKeepTheirOwnStateAndLeaveTheClassAlone) {
        const LuauRef scriptClass = Class(R"(
            local T = { speed = 90 }
            function T:faster() self.speed += 1 end
            function T:expect91() assert(self.speed == 91 and T.speed == 90, self.speed) end
            function T:expect90() assert(self.speed == 90, self.speed) end
            return T)");
        const LuauRef first = Instance(scriptClass);
        const LuauRef second = Instance(scriptClass);
        Call(first, "faster");
        Call(first, "expect91");
        Call(second, "expect90");
        Call(Instance(scriptClass), "expect90");
    }

    TEST_F(LuauScriptTest, AMethodIsAskedForAndAMissingOneIsAnError) {
        const LuauRef scriptClass = Class(R"(
            local Base = {}
            function Base:stop() end
            local T = setmetatable({ speed = 1 }, { __index = Base })
            function T:start() end
            return T)");
        const LuauRef self = Instance(scriptClass);
        EXPECT_TRUE(Require(_vm.HasMethod(self, "start")));
        EXPECT_TRUE(Require(_vm.HasMethod(self, "stop"))) << "inherited";
        EXPECT_FALSE(Require(_vm.HasMethod(self, "update")));
        EXPECT_FALSE(Require(_vm.HasMethod(self, "speed"))) << "a field is no method";
        const String missing = Failure(self, "update");
        EXPECT_TRUE(Has(missing, "no method 'update'")) << missing.c_str();

        const LuauRef hostile = Instance(Class("return setmetatable({}, { __index = function() error('no members') end })"));
        EXPECT_FALSE(_vm.HasMethod(hostile, "start").has_value());
        EXPECT_FALSE(Failure(hostile, "start").empty());
        EXPECT_FALSE(_vm.HasMethod(LuauRef{}, "start").has_value());
        EXPECT_FALSE(_vm.NewInstance(LuauRef{}).has_value());
    }

    TEST_F(LuauScriptTest, AValueAMethodGivesGoesIntoAnotherAndANumberArrives) {
        const LuauRef scriptClass = Class(R"(
            local T = { count = 0 }
            function T:step(dt) self.count += dt end
            function T:save() return { count = self.count } end
            function T:restore(state) self.count = if state then state.count else -1 end
            function T:quiet() end
            function T:expect(n) assert(self.count == 0.75, self.count) end
            function T:expectNone() assert(self.count == -1, self.count) end
            return T)");
        const LuauRef first = Instance(scriptClass);
        EXPECT_TRUE(_vm.CallMethod(first, "step", 0.5).has_value());
        EXPECT_TRUE(_vm.CallMethod(first, "step", 0.25).has_value());
        const auto state = _vm.CallForValue(first, "save");
        ASSERT_TRUE(state.has_value() && static_cast<bool>(*state));

        const LuauRef second = Instance(scriptClass);
        _vm.CollectGarbage();
        EXPECT_TRUE(_vm.CallMethod(second, "restore", *state).has_value());
        Call(second, "expect");

        const auto none = _vm.CallForValue(first, "quiet");
        ASSERT_TRUE(none.has_value());
        EXPECT_FALSE(static_cast<bool>(*none));
        EXPECT_TRUE(_vm.CallMethod(second, "restore", *none).has_value());
        Call(second, "expectNone");
    }

    TEST_F(LuauScriptTest, AReleasedReferenceIsCollected) {
        const LuauRef scriptClass = Class(R"(
            local alive = setmetatable({}, { __mode = "k" })
            local T = {}
            function T:enter() alive[self] = true end
            function T:one() local n = 0; for _ in alive do n += 1 end; assert(n == 1, n) end
            return T)");
        const LuauRef kept = Instance(scriptClass);
        Call(kept, "enter");
        LuauRef dropped = Instance(scriptClass);
        Call(dropped, "enter");

        dropped.Reset();
        _vm.CollectGarbage();
        Call(kept, "one");

        LuauRef moved = Instance(scriptClass);
        Call(moved, "enter");
        moved = Instance(scriptClass);
        _vm.CollectGarbage();
        Call(kept, "one");
    }

    TEST_F(LuauScriptTest, AHeapThatShrankHasNoAllocationRate) {
        // The VM measures no rate over an interval under 1 ms
        constexpr double kMeasuredSeconds = 0.002;

        const LuauRef scriptClass = Class(R"(
            local T = {}
            function T:grow()
                local kept = {}
                for i = 1, 100000 do kept[i] = { i } end
            end
            return T)");
        const LuauRef self = Instance(scriptClass);
        const auto grow = [&] {
            const auto result = _vm.CallMethod(self, "grow", LuauAllowance::Call);
            EXPECT_TRUE(result.has_value()) << result.error().c_str();
        };

        grow();
        const size_t grown = _vm.GetMemoryStats().heapBytes;
        _vm.CollectGarbage();
        ASSERT_LT(_vm.GetMemoryStats().heapBytes, grown);

        const double collected = lua_clock();
        ASSERT_TRUE(WaitUntil([&] { return lua_clock() - collected >= kMeasuredSeconds; }));
        int64_t rate = -1;
        ASSERT_TRUE(_vm.Access(scriptClass, [&](lua_State* thread) { rate = lua_allocationrate(thread); }).has_value());
        EXPECT_EQ(rate, 0) << "nothing was allocated since the full collection";

        // A cycle of the incremental collector over the shrunk heap, for the sanitizers
        grow();
    }

    TEST_F(LuauScriptTest, ASyntaxCheckRunsNothing) {
        EXPECT_FALSE(LuauVm::CheckSyntax("assets/x.luau", "error('ran')").has_value());
        const Optional<String> broken = LuauVm::CheckSyntax("assets/x.luau", "local a = 1\nlocal = 2");
        ASSERT_TRUE(broken.has_value());
        EXPECT_TRUE(Starts(*broken, "assets/x.luau:2: ")) << broken->c_str();
    }

    TEST_F(LuauScriptTest, PrintGoesToTheEngineLog) {
        LogRecorder log;
        const auto ran = _vm.Run("script", R"(
            print("hp", 5, nil, true)
            print(setmetatable({}, { __tostring = function() return "named" end }))
            print())");
        ASSERT_TRUE(ran.has_value()) << ran.error().c_str();
        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Info, {"hp\t5\tnil\ttrue"}), nullptr);
        EXPECT_NE(log.Find(LogLevel::Info, {"named"}), nullptr);
    }

    TEST_F(LuauScriptTest, TheVmIsEnteredAgainWhileAScriptRuns) {
        const LuauRef scriptClass = Class(R"(
            local T = { handled = 0 }
            function T:handler() self.handled += bagi.root("shop").tool.calls > 0 and 1 or 0 end
            function T:failing() error("in the handler") end
            function T:direct() bagi.root("shop").tool:Wrap("x"); assert(self.handled == 1) end
            function T:coroutine()
                local tool = bagi.root("shop").tool
                local run = coroutine.wrap(function()
                    assert(tool:Wrap("y") == "y")
                    coroutine.yield(1)
                    assert(tool:Wrap("z") == "z")
                    return 2
                end)
                assert(run() == 1 and run() == 2)
                assert(self.handled == 3, self.handled)
            end
            return T)");
        const LuauRef self = Instance(scriptClass);
        Vector<String> failures;
        OnWrap([&] {
            const auto handled = _vm.CallMethod(self, "handler");
            EXPECT_TRUE(handled.has_value()) << handled.error().c_str();
            const auto failed = _vm.CallMethod(self, "failing");
            EXPECT_FALSE(failed.has_value());
            if (!failed) {
                failures.push_back(failed.error());
            }
            EXPECT_TRUE(_vm.LoadClass("other", "return {}").has_value());
        });

        Call(self, "direct");
        Call(self, "coroutine");
        ASSERT_EQ(failures.size(), 3u);
        EXPECT_TRUE(Starts(failures.back(), "script:4: in the handler")) << failures.back().c_str();
    }

    TEST_F(LuauScriptTest, EndlessReentryIsAnErrorAndNoCrash) {
        const LuauRef self = Instance(Class(R"(
            local T = {}
            function T:again() bagi.root("shop").tool:Wrap("x") end
            return T)"));
        String deepest;
        OnWrap([&] {
            if (const auto ran = _vm.CallMethod(self, "again"); !ran && deepest.empty()) {
                deepest = ran.error();
            }
        });
        Call(self, "again");
        EXPECT_TRUE(Has(deepest, "stack overflow")) << deepest.c_str();
    }

    TEST_F(LuauScriptTest, ASteadyMethodCallAllocatesNothing) {
        const LuauRef self = Instance(Class(R"(
            local T = { total = 0 }
            function T:update(dt) self.total += dt end
            return T)"));
        const auto frame = [&] { EXPECT_TRUE(_vm.CallMethod(self, "update", 0.25).has_value()); };
        frame();
        const uint64_t before = _vm.GetMemoryStats().allocations;
        frame();
        EXPECT_EQ(_vm.GetMemoryStats().allocations, before) << "the VM took from the heap";
        ExpectNoAllocations(frame);
    }

}  // namespace BECore::Tests
