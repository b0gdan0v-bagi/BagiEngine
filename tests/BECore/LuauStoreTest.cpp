// `bagi.store` as a script sees it (LuauHost/LuauBinding); the store itself is ScriptStoreTest.cpp

#include <BECore/Control/ControlRoots.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scripting/ScriptHost.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class LuauStoreTest : public ::testing::Test {
        protected:
            // The store of CoreManager is the process's, and in memory here: no resolver says where its file is
            void SetUp() override {
                CoreManager::GetScriptStore().Clear();
            }

            void TearDown() override {
                CoreManager::GetScriptStore().Clear();
            }

            static void Run(LuauVm& vm, StringView source) {
                const auto result = vm.Run("script", source);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

    }  // namespace

    TEST_F(LuauStoreTest, ValuesKeepTheirTypesAndReachTheNextVm) {
        Run(_vm, R"(
            bagi.store.set("muted", false)
            bagi.store.set("best", 12.5)
            bagi.store.set("player", "A\0n")
        )");

        // Stop and Play make a new VM
        LuauVm next(_host);
        Run(next, R"(
            assert(bagi.store.get("muted", true) == false)
            assert(bagi.store.get("best") == 12.5)
            assert(bagi.store.get("player") == "A\0n")
        )");
    }

    TEST_F(LuauStoreTest, AnUnknownNameIsTheDefaultAndNilRemoves) {
        Run(_vm, R"(
            assert(bagi.store.get("best") == nil)
            assert(bagi.store.get("best", 100) == 100)
            local fallback = {}
            assert(bagi.store.get("best", fallback) == fallback)
            bagi.store.set("best", 1)
            bagi.store.set("best", nil)
            assert(bagi.store.get("best", 100) == 100)
            bagi.store.set("first", 1)
            bagi.store.set("second", 2)
            bagi.store.clear()
            assert(bagi.store.get("first") == nil and bagi.store.get("second") == nil)
        )");
    }

    TEST_F(LuauStoreTest, ARefusalHasItsCodeAndChangesNothing) {
        const String source = Format(R"(
            local store = bagi.store
            store.set("kept", "old")
            local function refused(code, call, ...)
                local ok, message = pcall(call, ...)
                assert(not ok, "accepted")
                assert(string.find(message, code .. ":", 1, true), message)
            end
            refused("bad_arguments", store.get)
            refused("bad_arguments", store.get, "")
            refused("bad_arguments", store.get, 1)
            refused("bad_arguments", store.set, "", 1)
            refused("bad_arguments", store.set, 1, 1)
            refused("bad_arguments", store.set, "kept")
            refused("bad_arguments", store.set, "kept", {{}})
            refused("bad_arguments", store.set, "kept", vector.create(1, 2, 3))
            refused("bad_arguments", store.set, "kept", 0 / 0)
            refused("bad_arguments", store.set, "kept", math.huge)
            refused("limit_exceeded", store.set, string.rep("n", {} + 1), 1)
            refused("limit_exceeded", store.set, "kept", string.rep("t", {} + 1))
            for i = 2, {} do store.set("value" .. i, true) end
            refused("limit_exceeded", store.set, "one more", true)
            assert(store.get("kept") == "old")
        )",
                                     ScriptStoreLimits::kMaxNameBytes, ScriptStoreLimits::kMaxTextBytes, ScriptStoreLimits::kMaxValues);
        Run(_vm, source);
    }

}  // namespace BECore::Tests
