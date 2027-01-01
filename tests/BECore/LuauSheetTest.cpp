// `bagi.sheet` of a script (LuauHost/LuauBinding): the values of the project's calculation sheets

#include <BECore/GameManager/CoreManager.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <LuauHost/LuauVm.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class LuauSheetTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                WriteFile(_folder.Root() / "Press.xml", R"(<Sheet>
  <inputs><input name="force" value="2" unit="kN"/><input name="arm" value="5" unit="mm"/></inputs>
  <formulas><formula name="torque" unit="N*m" expr="force * arm" max="8"/></formulas>
</Sheet>)");
                WriteFile(_folder.Root() / "Broken.xml", R"(<Sheet><formulas><formula name="torque" expr="nothing"/></formulas></Sheet>)");
                _config = MakeUnique<ScopedShippedConfig>(_folder.Root());
                CoreManager::GetSheets().Initialize();
            }

            void TearDown() override {
                _config.reset();
                // Drops the sheets of this folder and their variables
                CoreManager::GetSheets().Initialize();
            }

            void Run(StringView source) {
                const auto result = _vm.Run("sheet", source);
                EXPECT_TRUE(result.has_value()) << result.error().c_str();
            }

            TestTempFolder _folder{"luau_sheet"};
            UniquePtr<ScopedShippedConfig> _config;
            ControlRoots _roots;
            ScriptHost _host{_roots};
            LuauVm _vm{_host};
        };

    }  // namespace

    TEST_F(LuauSheetTest, ARowIsReadAsItsNumberWithItsLimits) {
        Run(R"(
            assert(bagi.sheet.get("Press.force") == 2)
            assert(math.abs(bagi.sheet.get("Press.torque") - 10) < 1e-9)
            local check = bagi.sheet.check("Press.torque")
            assert(check.ok == false and check.min == nil)
            assert(check.max.bound == 8 and check.max.ok == false)
            assert(math.abs(check.max.margin + 2) < 1e-9 and math.abs(check.max.factor - 0.8) < 1e-9)
            assert(bagi.sheet.check("Press.force").ok == true)
        )");
    }

    TEST_F(LuauSheetTest, NoValueIsAnErrorWithItsReasonAndInternsNothing) {
        const String unknown = FreshText("unknown_row");

        Run(Format(R"(
            local function refused(code, why, call)
                local ok, message = pcall(call)
                assert(not ok, 'accepted')
                assert(string.find(message, code, 1, true) and string.find(message, why, 1, true), message)
            end
            for _, read in {{bagi.sheet.get, bagi.sheet.check}} do
                refused("not_found", "has no row", function() return read("Press.{0}") end)
                refused("not_found", "there is no sheet", function() return read("{0}.torque") end)
                refused("not_found", "has no values", function() return read("Broken.torque") end)
                refused("bad_arguments", "<Sheet>.<name>", function() return read(5) end)
            end
        )",
                   unknown));

        EXPECT_FALSE(PoolString::Find(unknown).has_value());
        EXPECT_FALSE(PoolString::Find(Format("sheet.Press.{}", unknown)).has_value());
    }

}  // namespace BECore::Tests
