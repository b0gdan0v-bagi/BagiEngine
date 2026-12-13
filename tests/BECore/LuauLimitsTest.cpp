// The budgets and the memory cap of a LuauVm (src/Modules/LuauHost/CLAUDE.md, "Limits"): a runaway or a greedy script ends in a run error it
// cannot catch for good, and the VM serves the next call.

#include <BECore/Memory/FrameArena.h>
#include <BECore/ScriptTestTypes.h>
#include <BECore/Scripting/ScriptHost.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ScriptTestData;

    namespace {

        constexpr size_t kMebibyte = size_t{1024} * 1024;

        /// Small enough for a runaway to end at once, with the time off: the verdicts are then the same everywhere
        constexpr LuauLimits kSmall{.callSteps = 10000, .callMilliseconds = 0.0, .frameSteps = 0, .frameMilliseconds = 0.0, .memoryBytes = 8 * kMebibyte};

        bool Has(const String& text, StringView part) {
            return StringView(text.data(), text.size()).find(part) != StringView::npos;
        }

        class LuauLimitsTest : public ::testing::Test {
        protected:
            LuauLimitsTest() {
                _roots.Register("shop", ControlRoot{[this] { return TypedRef::Of(_shop); }, false});
                _roots.Register("box", ControlRoot{[this] { return TypedRef::Of(_box); }, false});
            }

            LuauRef Instance(LuauVm& vm, StringView source) {
                auto loaded = vm.LoadClass("script", source);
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

            /// The message of a chunk that must fail for a limit
            static String LimitOf(LuauVm& vm, StringView source) {
                const auto result = vm.Run("script", source);
                if (result.has_value()) {
                    ADD_FAILURE() << "ran: " << String(source).c_str();
                    return {};
                }
                EXPECT_TRUE(Has(result.error(), "script:") && Has(result.error(), ": script limit: ")) << result.error().c_str();
                return result.error();
            }

            static void ExpectRuns(LuauVm& vm, StringView source) {
                const auto result = vm.Run("script", source);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            ScriptWorkshop _shop;
            ScriptBox _box;
            ControlRoots _roots;
            ScriptHost _host{_roots};
        };

    }  // namespace

    TEST_F(LuauLimitsTest, ARunawayLoopIsARunErrorWithItsLineAndTheVmServesTheNextCall) {
        LuauVm vm(_host, nullptr, kSmall);
        const String error = LimitOf(vm, "local n = 0\nwhile true do n += 1 end");
        EXPECT_TRUE(Has(error, "script:2: script limit: ")) << error.c_str();
        EXPECT_EQ(vm.GetTrippedLimit(), LuauLimit::CallSteps);

        ExpectRuns(vm, "for i = 1, 1000 do end");
        EXPECT_EQ(vm.GetTrippedLimit(), LuauLimit::None);
    }

    TEST_F(LuauLimitsTest, AScriptCannotCatchALimitForGood) {
        LuauVm vm(_host, nullptr, kSmall);
        LimitOf(vm, "while true do pcall(function() while true do end end) end");
        LimitOf(vm, "repeat local ok = pcall(function() while true do end end) until not ok");
        LimitOf(vm, "pcall(function() while true do end end)");
        LimitOf(vm, "while true do coroutine.resume(coroutine.create(function() while true do end end)) end");
        LimitOf(vm, "while true do pcall(coroutine.wrap(function() while true do end end)) end");
        LimitOf(vm, "while true do xpcall(function() while true do end end, function(e) return e end) end");
        LimitOf(vm, "while true do pcall(error, 'mine') end");
        ExpectRuns(vm, "assert(not pcall(error, 'mine'))");
    }

    TEST_F(LuauLimitsTest, EndlessRecursionEndsInAnError) {
        LuauVm vm(_host, nullptr, kSmall);
        LimitOf(vm, "local function again() return again() end\nagain()");
        EXPECT_FALSE(vm.Run("script", "local function deeper() deeper() end\ndeeper()").has_value());
        LimitOf(vm, "local function deeper() deeper() end\nwhile true do pcall(deeper) end");
        ExpectRuns(vm, "local a = 1");
    }

    TEST_F(LuauLimitsTest, ANestedHandlerSharesTheAllowanceOfTheCallThatReachedIt) {
        LuauVm vm(_host, nullptr, kSmall);
        const LuauRef self = Instance(vm, R"(local T = {}
            function T:endless() while true do end end
            function T:some() for i = 1, 6000 do end end
            function T:wraps() bagi.root("shop").tool:Wrap("x") end
            function T:wrapsAndTurns() self:wraps() for i = 1, 6000 do end end
            return T)");

        struct Reentry {
            LuauVm* vm;
            const LuauRef* self;
            const char* method;
            String error;
        } reentry{&vm, &self, "endless", {}};
        _shop.tool.context = &reentry;
        _shop.tool.inner = [](void* context) {
            auto& again = *static_cast<Reentry*>(context);
            const auto result = again.vm->CallMethod(*again.self, again.method);
            again.error = result ? String() : result.error();
        };

        const auto endless = vm.CallMethod(self, "wraps");
        ASSERT_FALSE(endless.has_value());
        EXPECT_TRUE(Has(reentry.error, "script limit: ")) << reentry.error.c_str();
        EXPECT_TRUE(Has(endless.error(), "script limit: ")) << endless.error().c_str();

        // Neither half is over the limit of a call alone
        reentry.method = "some";
        const auto both = vm.CallMethod(self, "wrapsAndTurns");
        EXPECT_FALSE(both.has_value());
        EXPECT_TRUE(reentry.error.empty()) << reentry.error.c_str();
        EXPECT_TRUE(vm.CallMethod(self, "some").has_value());
    }

    TEST_F(LuauLimitsTest, AChunkThatLoopsAtLoadGivesNoClass) {
        LuauVm vm(_host, nullptr, kSmall);
        const auto loaded = vm.LoadClass("script", "while true do end\nreturn {}");
        ASSERT_FALSE(loaded.has_value());
        EXPECT_TRUE(Has(loaded.error(), "script limit: ")) << loaded.error().c_str();
        EXPECT_TRUE(vm.LoadClass("script", "return {}").has_value());
    }

    TEST_F(LuauLimitsTest, ABacktrackingPatternIsStopped) {
        LuauVm vm(_host, nullptr, kSmall);
        LimitOf(vm, "string.find(string.rep('a', 200), '.-.-.-.-b$')");
        ExpectRuns(vm, "assert(string.find('aaab', '.-b$'))");
    }

    TEST_F(LuauLimitsTest, TheClockStopsACallWhoseStepsNeverRunOut) {
        LuauLimits limits = kSmall;
        limits.callSteps = 0;
        limits.callMilliseconds = 20.0;
        LuauVm vm(_host, nullptr, limits);
        LimitOf(vm, "while true do end");
        EXPECT_EQ(vm.GetTrippedLimit(), LuauLimit::CallTime);
        ExpectRuns(vm, "local a = 1");
    }

    TEST_F(LuauLimitsTest, AnAllocationOverTheCapIsAnErrorAndTheHeapIsFreeForTheNextCall) {
        LuauLimits limits = kSmall;
        limits.callSteps = 0;
        LuauVm vm(_host, nullptr, limits);

        for (const StringView greedy :
             {"local s = string.rep('x', 16 * 1024 * 1024)", "local t = table.create(1024 * 1024, 0)", "local b = buffer.create(16 * 1024 * 1024)", "local t = {} while true do t[#t + 1] = #t end",
              "pcall(string.rep, 'x', 16 * 1024 * 1024)", "local t = {} local i = 0 while true do i += 1 pcall(function() t[i] = buffer.create(64 * 1024) end) end"}) {
            LimitOf(vm, greedy);
            EXPECT_EQ(vm.GetTrippedLimit(), LuauLimit::Memory) << String(greedy).c_str();
            // Fits only when what the failed call held is collected
            ExpectRuns(vm, "local b = buffer.create(6 * 1024 * 1024)");
            vm.CollectGarbage();
        }
        EXPECT_LT(vm.GetMemoryStats().liveBytes, limits.memoryBytes);
    }

    TEST_F(LuauLimitsTest, AValueTheBindingGivesArrivesAtTheCap) {
        LuauVm vm(_host, nullptr, kSmall);
        _box.text.assign(64 * 1024, 'x');
        const LuauRef self = Instance(vm, R"(
            local box = bagi.root("box")
            local held
            local T = {}
            function T:fill(bytes) held = buffer.create(bytes) end
            function T:read()
                local text, tint = box.text, box.tint
                assert(#text == 64 * 1024 and tint.a ~= nil)
            end
            function T:grow() local more = buffer.create(64 * 1024) end
            return T)");

        constexpr size_t kRoom = 32 * 1024;
        const size_t free = kSmall.memoryBytes - vm.GetMemoryStats().liveBytes;
        ASSERT_TRUE(vm.CallMethod(self, "fill", static_cast<double>(free - kRoom)).has_value());

        const auto read = vm.CallMethod(self, "read");
        EXPECT_TRUE(read.has_value()) << read.error().c_str();
        const auto grown = vm.CallMethod(self, "grow");
        EXPECT_FALSE(grown.has_value()) << "the script's own allocation is still capped";
    }

    TEST_F(LuauLimitsTest, TheCallsOfAFrameShareItsBudgetAndALoadDoesNot) {
        LuauLimits limits = kSmall;
        limits.frameSteps = 1000;
        LuauVm vm(_host, nullptr, limits);
        const LuauRef self = Instance(vm, "local T = {} function T:turn() for i = 1, 400 do end end return T");
        FrameArena::Advance();

        EXPECT_TRUE(vm.CallMethod(self, "turn").has_value());
        EXPECT_TRUE(vm.CallMethod(self, "turn").has_value());
        EXPECT_FALSE(vm.IsFrameBudgetSpent());
        const auto third = vm.CallMethod(self, "turn");
        ASSERT_FALSE(third.has_value());
        EXPECT_TRUE(Has(third.error(), "script limit: ") && Has(third.error(), "frame")) << third.error().c_str();
        EXPECT_EQ(vm.GetTrippedLimit(), LuauLimit::FrameSteps);
        EXPECT_TRUE(vm.IsFrameBudgetSpent());
        EXPECT_FALSE(vm.CallMethod(self, "turn").has_value());

        ExpectRuns(vm, "for i = 1, 2000 do end");
        EXPECT_TRUE(vm.LoadClass("script", "for i = 1, 2000 do end return {}").has_value());

        FrameArena::Advance();
        EXPECT_FALSE(vm.IsFrameBudgetSpent());
        EXPECT_TRUE(vm.CallMethod(self, "turn").has_value());
    }

}  // namespace BECore::Tests
