#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/Todo/TodoWorkersSource.h>

namespace BECore::Tests {

    namespace {

        // The build machine has cmake: ctest and the presets need it
        constexpr StringView kTool = "cmake";

        constexpr uint32_t kOneSecond = 1;
        constexpr size_t kSmallAnswerLimit = 64 * 1024;

        TodoWorkersLaunch RunScript(const String& script) {
            TodoWorkersLaunch launch;
            launch.arguments = {String(kTool), "-P", script};
            return launch;
        }

        TodoWorkersLaunch Sleep() {
            TodoWorkersLaunch launch;
            launch.arguments = {String(kTool), "-E", "sleep", "60"};
            return launch;
        }

        /// Polls until the source answers; nullopt when it never did
        Optional<std::expected<String, String>> ReadAnswer(ITodoWorkersSource& source) {
            Optional<std::expected<String, String>> answer;
            const bool ended = WaitUntil([&] {
                answer = source.TakeAnswer();
                return answer.has_value();
            });
            return ended ? std::move(answer) : std::nullopt;
        }

    }  // namespace

    TEST(TodoWorkersSourceTest, LaunchIsTheListCommandWithNoShell) {
        const TodoWorkersLaunch launch = BuildTodoWorkersLaunch("python3", "/a folder/with space/tools/todo/worker.py", "/a folder/with space");
        EXPECT_EQ(launch.arguments, (Vector<String>{"python3", "/a folder/with space/tools/todo/worker.py", "list", "--json", "--store", "--usage"}));
        EXPECT_EQ(launch.workingDirectory, "/a folder/with space");
        EXPECT_EQ(launch.timeoutSeconds, kTodoWorkersTimeoutSeconds);
        EXPECT_EQ(launch.maxAnswerBytes, kMaxTodoWorkersAnswerBytes);
    }

    TEST(TodoWorkersSourceTest, RootIsTheCheckoutOrTheGameThatCarriesIt) {
        const auto gameHasGit = [](StringView folder) { return folder == "/games/chess"; };
        const auto nobody = [](StringView) { return false; };
        // An engine checkout
        EXPECT_EQ(ResolveTodoWorkersRoot("/dev/BagiEngine/tools/todo/worker.py", gameHasGit), "/dev/BagiEngine");
        // A game that carries the engine as `engine/`: its own workers
        EXPECT_EQ(ResolveTodoWorkersRoot("/games/chess/engine/tools/todo/worker.py", gameHasGit), "/games/chess");
        // A folder named `engine` whose parent is no repository stays the root
        EXPECT_EQ(ResolveTodoWorkersRoot("/games/chess/engine/tools/todo/worker.py", nobody), "/games/chess/engine");
        // A parent that is a repository does not matter when the folder is not named `engine`
        EXPECT_EQ(ResolveTodoWorkersRoot("/games/chess/BagiEngine/tools/todo/worker.py", gameHasGit), "/games/chess/BagiEngine");
    }

    TEST(TodoWorkersSourceTest, PythonIsNeverPythonw) {
        EXPECT_EQ(TodoWorkersPython("", true), "python");
        EXPECT_EQ(TodoWorkersPython("", false), "python3");
        EXPECT_EQ(TodoWorkersPython("/opt/py/bin/python", true), "/opt/py/bin/python");
    }

    TEST(TodoWorkersSourceTest, DesktopSourceWithoutScriptIsUnavailableAndRefuses) {
        TestTempFolder folder("TodoWorkersSourceTest");
        FileSystem files;
        files.AddContentRoot(folder.Root());
        const auto source = MakeDesktopTodoWorkersSource(files);
        EXPECT_FALSE(source->IsAvailable());
        EXPECT_FALSE(source->Start().has_value());
        EXPECT_FALSE(source->IsRunning());
    }

    TEST(TodoWorkersSourceTest, DesktopSourceWithScriptIsAvailable) {
        TestTempFolder folder("TodoWorkersSourceTest");
        MakeDirectory(Path(folder.PathOf("tools/todo")));
        folder.Write("tools/todo/worker.py", "");
        FileSystem files;
        files.AddContentRoot(folder.Root());
        const auto source = MakeDesktopTodoWorkersSource(files);
        EXPECT_TRUE(source->IsAvailable());
        EXPECT_FALSE(source->IsRunning());
    }

    TEST(TodoWorkersSourceTest, AnswerIsTheOutputJoinedByLineEnds) {
        TestTempFolder folder("TodoWorkersSourceTest");
        const auto source = MakeTodoWorkersSource(RunScript(folder.Write("answer.cmake", "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E echo first)\n"
                                                                                         "execute_process(COMMAND \"${CMAKE_COMMAND}\" -E echo second)\n")));
        ASSERT_TRUE(source->Start().has_value());
        EXPECT_TRUE(source->IsRunning());
        const auto answer = ReadAnswer(*source);
        ASSERT_TRUE(answer.has_value());
        ASSERT_TRUE(answer->has_value()) << answer->error().c_str();
        EXPECT_EQ(**answer, "first\nsecond");
        EXPECT_FALSE(source->IsRunning());
        EXPECT_FALSE(source->TakeAnswer().has_value()) << "an answer is taken once";
    }

    TEST(TodoWorkersSourceTest, FailureNamesTheCodeAndTheEndOfStandardError) {
        TestTempFolder folder("TodoWorkersSourceTest");
        const auto source = MakeTodoWorkersSource(RunScript(folder.Write("fail.cmake", "message(FATAL_ERROR \"a story that ends with WHY\")\n")));
        ASSERT_TRUE(source->Start().has_value());
        const auto answer = ReadAnswer(*source);
        ASSERT_TRUE(answer.has_value());
        ASSERT_FALSE(answer->has_value());
        EXPECT_NE(answer->error().find("ended with"), String::npos) << answer->error().c_str();
        EXPECT_NE(answer->error().find("WHY"), String::npos) << answer->error().c_str();
        EXPECT_EQ(answer->error().find('\n'), String::npos);
    }

#if !defined(SDL_PLATFORM_WINDOWS)
    TEST(TodoWorkersSourceTest, ExitCodeIsInTheSentence) {
        TodoWorkersLaunch launch;
        launch.arguments = {"/bin/sh", "-c", "echo out; echo broke >&2; exit 3"};
        const auto source = MakeTodoWorkersSource(std::move(launch));
        ASSERT_TRUE(source->Start().has_value());
        const auto answer = ReadAnswer(*source);
        ASSERT_TRUE(answer.has_value());
        ASSERT_FALSE(answer->has_value());
        EXPECT_EQ(answer->error(), "the command ended with 3: broke");
    }
#endif

    TEST(TodoWorkersSourceTest, AnswerPastTheCapIsAnErrorAndEndsTheChild) {
        TestTempFolder folder("TodoWorkersSourceTest");
        TodoWorkersLaunch launch = RunScript(folder.Write("big.cmake", "string(REPEAT \"x\" 4096 line)\n"
                                                                       "foreach(i RANGE 100)\n"
                                                                       "  execute_process(COMMAND \"${CMAKE_COMMAND}\" -E echo \"${line}\")\n"
                                                                       "endforeach()\n"));
        launch.maxAnswerBytes = kSmallAnswerLimit;
        const auto source = MakeTodoWorkersSource(std::move(launch));
        ASSERT_TRUE(source->Start().has_value());
        const auto answer = ReadAnswer(*source);
        ASSERT_TRUE(answer.has_value());
        ASSERT_FALSE(answer->has_value());
        EXPECT_NE(answer->error().find("over"), String::npos) << answer->error().c_str();
    }

    TEST(TodoWorkersSourceTest, ChildPastTheDeadlineIsEndedWithTheTimeoutSentence) {
        TodoWorkersLaunch launch = Sleep();
        launch.timeoutSeconds = kOneSecond;
        const auto source = MakeTodoWorkersSource(std::move(launch));
        ASSERT_TRUE(source->Start().has_value());
        const auto answer = ReadAnswer(*source);
        ASSERT_TRUE(answer.has_value()) << "the child was not ended";
        ASSERT_FALSE(answer->has_value());
        EXPECT_EQ(answer->error(), "the command did not end in 1 seconds");
        EXPECT_FALSE(source->IsRunning());
    }

    TEST(TodoWorkersSourceTest, CancelEndsTheChildAndGivesNoAnswer) {
        const auto source = MakeTodoWorkersSource(Sleep());
        ASSERT_TRUE(source->Start().has_value());
        ASSERT_TRUE(source->IsRunning());
        source->Cancel();
        EXPECT_FALSE(source->IsRunning());
        EXPECT_FALSE(source->TakeAnswer().has_value());
        EXPECT_TRUE(source->Start().has_value()) << "a new read can start after a cancel";
    }

    TEST(TodoWorkersSourceTest, SecondStartWhileRunningRefuses) {
        const auto source = MakeTodoWorkersSource(Sleep());
        ASSERT_TRUE(source->Start().has_value());
        EXPECT_FALSE(source->Start().has_value());
        EXPECT_TRUE(source->IsRunning());
    }

    TEST(TodoWorkersSourceTest, ProgramThatCannotStartIsAnError) {
        TodoWorkersLaunch launch;
        launch.arguments = {"/nonexistent/program-of-the-test"};
        const auto source = MakeTodoWorkersSource(std::move(launch));
        if (source->Start().has_value()) {
            // A platform that forks first reports the failure as the end of the child
            const auto answer = ReadAnswer(*source);
            ASSERT_TRUE(answer.has_value());
            EXPECT_FALSE(answer->has_value());
        }
        EXPECT_FALSE(source->IsRunning());
    }

}  // namespace BECore::Tests
