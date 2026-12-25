// `bagi.vars` of a script (LuauHost/LuauBinding): the UI variables that the texts and the controls of a screen are bound to

#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UITextEdit.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UIToggleComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/AllocCheck.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// `refused(code, call)` asserts that the call raises the error of that code
        constexpr StringView kRefused = "local function refused(code, call) local ok, message = pcall(call) assert(not ok, 'accepted') assert(string.find(message, code, 1, true), message) end\n";

        class LuauVarsTest : public ::testing::Test {
        protected:
            void SetUp() override {
                CoreManager::GetUIVars().Clear();
            }

            void TearDown() override {
                CoreManager::GetUIVars().Clear();
            }

            void Run(StringView source) {
                const auto result = _vm.Run("vars", source);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

    }  // namespace

    TEST_F(LuauVarsTest, AReadGivesTheTextOfAWriteAndElseTheDefault) {
        Run(R"(
            assert(select("#", bagi.vars.get("hp")) == 1 and bagi.vars.get("hp") == nil)
            assert(bagi.vars.get("hp", 7) == 7)
            bagi.vars.set("hp", 0.5)
            assert(bagi.vars.get("hp", 7) == "0.5")
            bagi.vars.set("sound", true)
            bagi.vars.set("music", false)
            bagi.vars.set("who", "")
            assert(bagi.vars.get("sound") == "true" and bagi.vars.get("music") == "false")
            assert(bagi.vars.get("who", "nobody") == "")
            bagi.vars.set("hp", nil)
            assert(bagi.vars.get("hp", 7) == 7)
        )");

        EXPECT_FALSE(CoreManager::GetUIVars().Has("hp"_intern));
        EXPECT_EQ(CoreManager::GetUIVars().Get("sound"_intern), StringView("true"));
    }

    TEST_F(LuauVarsTest, AScriptReadsWhatATextFieldWritesAndAControlShowsWhatAScriptWrites) {
        const auto field = New<UITextFieldComponent>();
        field->bind = "name"_intern;
        const auto toggle = New<UIToggleComponent>();
        toggle->bind = "sound"_intern;
        const auto slider = New<UISliderComponent>();
        slider->bind = "volume"_intern;
        slider->maxValue = 10.0f;

        field->Insert("Ann");
        Run(R"(
            assert(bagi.vars.get("name") == "Ann")
            bagi.vars.set("sound", true)
            bagi.vars.set("volume", 7.5)
        )");

        EXPECT_TRUE(toggle->IsOn());
        EXPECT_FLOAT_EQ(slider->GetFraction(), 0.75f);
    }

    TEST_F(LuauVarsTest, ARefusedCallWritesNothingAndNeitherItNorAReadInterns) {
        const String unknown = FreshText("script_var");
        const uint64_t version = CoreManager::GetUIVars().GetVersion();

        Run(Format(R"({0}
            local name = "{1}"
            assert(bagi.vars.get(name) == nil)
            bagi.vars.set(name, nil)
            refused("bad_arguments", function() bagi.vars.get("") end)
            refused("bad_arguments", function() bagi.vars.get(7) end)
            refused("bad_arguments", function() bagi.vars.set("", 1) end)
            refused("bad_arguments", function() bagi.vars.set(7, 1) end)
            refused("bad_arguments", function() bagi.vars.set(name) end)
            refused("bad_arguments", function() bagi.vars.set(name, {{}}) end)
            refused("limit_exceeded", function() bagi.vars.set(name, string.rep("v", {2} + 1)) end)
            refused("limit_exceeded", function() bagi.vars.set(name .. string.rep("n", {3}), 1) end)
        )",
                   kRefused, unknown, UITextEdit::kMaxBytes, ReaderLimits::kMaxPoolStringBytes));

        EXPECT_EQ(CoreManager::GetUIVars().GetVersion(), version);
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value());

        Run(Format(R"(bagi.vars.set("longest", string.rep("v", {})))", UITextEdit::kMaxBytes));
        EXPECT_EQ(CoreManager::GetUIVars().Get("longest"_intern).size(), UITextEdit::kMaxBytes);
    }

    TEST_F(LuauVarsTest, NewNamesPastTheBudgetAreRefusedAndKnownOnesStillWritten) {
        // Long names, so that few of them spend the budget
        Run(Format(R"(
            local stem = "{}" .. string.rep("n", 4000)
            local refusedAt
            for i = 1, {} // 4000 + 1 do
                local ok, message = pcall(bagi.vars.set, stem .. i, 1)
                if not ok then
                    assert(string.find(message, "limit_exceeded", 1, true), message)
                    refusedAt = i
                    break
                end
            end
            assert(refusedAt and refusedAt > 1, "the budget was not spent")
            assert(bagi.vars.get(stem .. refusedAt) == nil)
            bagi.vars.set(stem .. 1, 2)
            assert(bagi.vars.get(stem .. 1) == "2")
        )",
                   FreshText("script_var_budget"), ScriptHost::kMaxInternedBytes));
    }

    TEST_F(LuauVarsTest, ANewVariablePastTheCountIsRefusedWhileTheOldOnesAreStillWritten) {
        LuauLimits limits = _vm.GetLimits();
        limits.variables = 2;
        _vm.SetLimits(limits);
        // What the app set counts too: the bound is on what the table holds
        CoreManager::GetUIVars().Set("app"_intern, StringView("set"));

        Run(Format(R"({}
            bagi.vars.set("first", 1)
            local second = "{}"
            refused("limit_exceeded", function() bagi.vars.set(second, 1) end)
            assert(bagi.vars.get(second) == nil)
            bagi.vars.set("first", 2)
            bagi.vars.set("app", 3)
            bagi.vars.set("first", nil)
            bagi.vars.set(second, 4)
        )",
                   kRefused, FreshText("script_var_count")));

        EXPECT_EQ(CoreManager::GetUIVars().GetCount(), 2u);
    }

    TEST_F(LuauVarsTest, AWarmReadAndWriteAllocateNothing) {
        ASSERT_TRUE(_vm.Run("warm", R"(
            local turn = false
            function step()
                turn = not turn
                bagi.vars.set("hp", turn and 1 or 2.5)
                bagi.vars.set("sound", turn)
                bagi.vars.set("who", turn and "Ann" or "Bob")
                bagi.vars.set("who", turn and "Ann" or "Bob")
                assert(bagi.vars.get("who") == (turn and "Ann" or "Bob"))
                assert(bagi.vars.get("a variable nobody set", 0) == 0)
            end
        )")
                        .has_value());
        const auto step = [this] { EXPECT_TRUE(_vm.CallGlobal("step").has_value()); };
        step();
        step();
        _vm.SetGarbageCollection(false);
        const LuauMemoryStats before = _vm.GetMemoryStats();

        ExpectNoAllocations([&step] {
            for (int i = 0; i < 16; ++i) {
                step();
            }
        });

        const LuauMemoryStats after = _vm.GetMemoryStats();
        _vm.SetGarbageCollection(true);
        EXPECT_EQ(after.allocations, before.allocations);
        EXPECT_EQ(after.heapBytes, before.heapBytes);
    }

}  // namespace BECore::Tests
