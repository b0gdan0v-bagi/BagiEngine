#include <BECore/Utils/Environment.h>
#include <BECore/Utils/ToolProcess.h>
#include <Common/Printers.h>
#include <cstdlib>
#ifdef _WIN32
#include <BECore/Utils/WideText.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace BECore::Tests {

    namespace {

        constexpr const char* kName = "BAGI_ENVIRONMENT_VARIABLE_TEST";

        /// Sets the variable of this process to the UTF-8 @p value; null unsets
        void SetVariable(const char* value) {
#ifdef _WIN32
            // The wide call: the C runtime's narrow one reads ANSI, and it cannot set an empty value
            const WideText wideName(kName);
            const WideText wideValue(value != nullptr ? value : "");
            const BOOL done = SetEnvironmentVariableW(wideName.Get(), value != nullptr ? wideValue.Get() : nullptr);
            EXPECT_TRUE(done != 0 || value == nullptr);
#else
            EXPECT_EQ(value != nullptr ? setenv(kName, value, 1) : unsetenv(kName), 0);
#endif
        }

    }  // namespace

    class EnvironmentVariableTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _previous = ReadEnvironmentVariable(kName);
            SetVariable(nullptr);
        }

        void TearDown() override {
            SetVariable(_previous ? _previous->c_str() : nullptr);
        }

    private:
        Optional<String> _previous;
    };

    TEST_F(EnvironmentVariableTest, UnsetAndEmptyAreNothing) {
        EXPECT_FALSE(ReadEnvironmentVariable(kName).has_value());

        SetVariable("");

        EXPECT_FALSE(ReadEnvironmentVariable(kName).has_value());
    }

    TEST_F(EnvironmentVariableTest, AChangeMadeInTheProcessIsSeen) {
        SetVariable("first");
        EXPECT_EQ(ReadEnvironmentVariable(kName), Optional<String>(String("first")));

        SetVariable("second");
        EXPECT_EQ(ReadEnvironmentVariable(kName), Optional<String>(String("second")));
    }

#ifdef _WIN32
    TEST_F(EnvironmentVariableTest, AChangeMadeThroughTheCRuntimeIsSeen) {
        ASSERT_EQ(_putenv_s(kName, "runtime"), 0);

        EXPECT_EQ(ReadEnvironmentVariable(kName), Optional<String>(String("runtime")));
    }
#endif

    TEST_F(EnvironmentVariableTest, AValueIsUtf8) {
        SetVariable("папка/語");

        EXPECT_EQ(ReadEnvironmentVariable(kName), Optional<String>(String("папка/語")));
    }

    TEST_F(EnvironmentVariableTest, ALongValueComesBackWhole) {
        const String value(5000, 'a');
        SetVariable(value.c_str());

        EXPECT_EQ(ReadEnvironmentVariable(kName), Optional<String>(value));
    }

}  // namespace BECore::Tests
