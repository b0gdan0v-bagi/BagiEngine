#include <BECore/Utils/ProcessAnswer.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>

namespace BECore::Tests {

    namespace {

        // The build machine has cmake: ctest and the presets need it
        constexpr StringView kTool = "cmake";

        constexpr size_t kAnswerLimit = 1024;

        ChildProcessOptions RunScript(const String& script) {
            ChildProcessOptions options;
            options.arguments = {String(kTool), "-P", script};
            return options;
        }

        /// Polls until the answer is there; nullopt when it never came
        Optional<std::expected<String, ProcessAnswerError>> ReadAnswer(ProcessAnswer& source) {
            Optional<std::expected<String, ProcessAnswerError>> answer;
            const bool ended = WaitUntil([&] {
                answer = source.Take();
                return answer.has_value();
            });
            return ended ? std::move(answer) : std::nullopt;
        }

    }  // namespace

    TEST(ProcessAnswerTest, AnAnswerPastTheBoundEndsTheProgramAndTheNextOneIsClean) {
        TestTempFolder folder("ProcessAnswerTest");
        // The program sleeps past the wait after its answer, so only ending it gives one
        const String big = folder.Write("big.cmake", "string(REPEAT \"x\" 4096 line)\n"
                                                     "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E echo \"${line}\")\n"
                                                     "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E sleep 600)\n");
        const String small = folder.Write("small.cmake", "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E echo first)\n"
                                                         "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E echo second)\n");
        ProcessAnswer source;
        ASSERT_TRUE(source.Start(RunScript(big), kAnswerLimit).has_value());
        const auto tooLong = ReadAnswer(source);
        ASSERT_TRUE(tooLong.has_value()) << "the program was not ended";
        ASSERT_FALSE(tooLong->has_value());
        EXPECT_EQ(tooLong->error().fault, ProcessAnswerFault::TooLong);
        EXPECT_FALSE(source.IsRunning());
        EXPECT_FALSE(source.Take().has_value()) << "an answer is taken once";

        ASSERT_TRUE(source.Start(RunScript(small), kAnswerLimit).has_value());
        const auto answer = ReadAnswer(source);
        ASSERT_TRUE(answer.has_value());
        ASSERT_TRUE(answer->has_value());
        EXPECT_EQ(**answer, "first\nsecond");
    }

    TEST(ProcessAnswerTest, AFailingProgramGivesItsCodeAndTheEndOfStandardError) {
        TestTempFolder folder("ProcessAnswerTest");
        ProcessAnswer source;
        ASSERT_TRUE(source.Start(RunScript(folder.Write("fail.cmake", "message(FATAL_ERROR \"a story that ends with WHY\")\n")), kAnswerLimit).has_value());
        const auto answer = ReadAnswer(source);
        ASSERT_TRUE(answer.has_value());
        ASSERT_FALSE(answer->has_value());
        EXPECT_EQ(answer->error().fault, ProcessAnswerFault::ExitCode);
        EXPECT_NE(answer->error().exitCode, 0);
        const String line = ErrorTailLine(answer->error().errorTail);
        EXPECT_NE(line.find("WHY"), String::npos) << line.c_str();
        EXPECT_EQ(line.find('\n'), String::npos);
    }

    TEST(ProcessAnswerTest, TheErrorTailOfAProgramThatEndsLinesWithCrLfHoldsNoControl) {
        EXPECT_EQ(ErrorTailLine("curl: (6)\r\nno such host\r\n"), "curl: (6)  no such host");
    }

}  // namespace BECore::Tests
